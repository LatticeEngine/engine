#include "AssetTool/MaterialConverter.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "AssetTool/ImageCompression.h"
#include "AssetTool/ImagePreparation.h"
#include "Image/Image.h"

namespace lattice::assettool {
	namespace {
		using asset::kNoIndex;
		using image::ColorSpace;
		using image::Image;
		using math::Vec3;

		constexpr std::byte kFull{ 255 };

		float toFloat(std::byte value) noexcept { return static_cast<float>(std::to_integer<int>(value)) / 255.0f; }
		std::byte toByte(float value) noexcept { return static_cast<std::byte>(static_cast<int>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f)); }

		/// Makes the relief of a normal map steeper, or flatter below 1. Before its mipmaps: they average it.
		void scaleRelief(Image& image, float scale)
		{
			std::vector<std::byte>& pixels = image.levels[0];
			for (std::size_t i = 0; i < pixels.size(); i += 4) {
				const Vec3 normal((toFloat(pixels[i]) * 2.0f - 1.0f) * scale, (toFloat(pixels[i + 1]) * 2.0f - 1.0f) * scale, toFloat(pixels[i + 2]) * 2.0f - 1.0f);
				const float length = normal.length();
				if (length == 0.0f)
					continue;
				pixels[i] = toByte(normal.x / length * 0.5f + 0.5f);
				pixels[i + 1] = toByte(normal.y / length * 0.5f + 0.5f);
				pixels[i + 2] = toByte(normal.z / length * 0.5f + 0.5f);
			}
		}

		/// Turns the relief of a normal map upside down.
		void flipGreen(Image& image)
		{
			std::vector<std::byte>& pixels = image.levels[0];
			for (std::size_t i = 1; i < pixels.size(); i += 4)
				pixels[i] = kFull ^ pixels[i];	// 255 minus it
		}

		class MaterialConverter {
		public:
			MaterialConverter(const SourceModel& model, bool flipsGreen, asset::MotifData& motif, Report& report)
				: _model(model), _flipsGreen(flipsGreen), _motif(motif), _report(report) {}

			bool convert()
			{
				std::map<std::uint32_t, std::uint32_t> known;	// from the model to the motif
				for (asset::MotifMesh& mesh : _motif.meshes)
					for (asset::MotifPart& part : mesh.parts) {
						if (part.material == kNoIndex)
							continue;
						const auto [found, isNew] = known.try_emplace(part.material, static_cast<std::uint32_t>(_motif.materials.size()));
						if (isNew && !addMaterial(_model.materials[part.material]))
							return false;
						part.material = found->second;
					}
				return true;
			}

		private:
			enum class Use { Color, Normals, Orm };
			/// What a texture is made of: two materials that ask for the same share it.
			/// The last one is the alphaCutoff of PrepareOptions, kNoHoles without one.
			using Key = std::tuple<Use, std::uint32_t, std::uint32_t, float, float>;
			static constexpr float kNoHoles = 0.0f;

			/// The alpha that a pixel of the image needs to be visible: the value of the material multiplies it.
			static float cutoffOfImage(const SourceMaterial& source)
			{
				if (!source.masked || source.baseColor.w <= 0.0f)
					return kNoHoles;
				const float cutoff = source.alphaCutoff / source.baseColor.w;
				return cutoff > 0.0f && cutoff <= 1.0f ? cutoff : kNoHoles;	// otherwise all of it is visible, or nothing
			}

			bool addMaterial(const SourceMaterial& source)
			{
				for (const float value : { source.baseColor.x, source.baseColor.y, source.baseColor.z, source.baseColor.w, source.emissive.x, source.emissive.y,
						source.emissive.z, source.metallic, source.roughness, source.normalScale, source.occlusionStrength, source.alphaCutoff })
					if (!std::isfinite(value)) {
						_report.error = std::format("material \"{}\" has a value that is infinite or not a number", source.name);
						return false;
					}

				asset::MotifMaterial material;
				material.name = shorten(source.name);
				material.baseColor = source.baseColor;
				material.emissive = source.emissive;
				material.metallic = source.metallic;
				material.roughness = source.roughness;
				material.twoSided = source.twoSided;
				material.masked = source.masked;
				material.alphaCutoff = source.alphaCutoff;
				if (!addTexture({ Use::Color, source.baseColorMap, kNoIndex, 1.0f, cutoffOfImage(source) }, material.baseColorMap)
						|| !addTexture({ Use::Color, source.emissiveMap, kNoIndex, 1.0f, kNoHoles }, material.emissiveMap)
						|| !addTexture({ Use::Normals, source.normalMap, kNoIndex, source.normalScale, kNoHoles }, material.normalMap)
						|| !addTexture({ Use::Orm, source.metallicRoughnessMap, source.occlusionMap,
							source.occlusionMap != kNoIndex ? source.occlusionStrength : 1.0f, kNoHoles }, material.ormMap))
					return false;
				_motif.materials.push_back(std::move(material));
				return true;
			}

			/// Gives in index the texture of key, made the first time; kNoIndex if key has no image.
			bool addTexture(const Key& key, std::uint32_t& index)
			{
				const auto& [use, first, second, strength, cutoff] = key;
				if (first == kNoIndex && second == kNoIndex)
					return true;
				if (const auto found = _textures.find(key); found != _textures.end()) {
					index = found->second;
					return true;
				}

				const std::uint32_t named = first != kNoIndex ? first : second;
				std::optional<Image> image = use == Use::Orm ? packOrm(first, second, strength) : decode(first, use == Use::Color ? ColorSpace::Srgb : ColorSpace::Linear);
				if (!image)
					return false;
				if (use == Use::Normals && _flipsGreen)
					flipGreen(*image);
				if (use == Use::Normals && strength != 1.0f)
					scaleRelief(*image, strength);

				const std::string& name = _model.images[named].name;
				const std::uint32_t width = image->width;
				const std::uint32_t height = image->height;
				const bool isResized = needsResize(*image);
				const ImageContent content = use == Use::Normals ? ImageContent::Normals : ImageContent::Values;
				asset::MotifTexture texture = compressImage(prepareImage(std::move(*image),
					{ .content = content, .alphaCutoff = cutoff != kNoHoles ? std::optional(cutoff) : std::nullopt }), content);
				if (isResized)
					_report.warnings.push_back(std::format("image \"{}\" is resized from {} x {} to {} x {}: its sides must be multiples of 4",
						name, width, height, texture.width, texture.height));
				texture.name = shorten(name);
				index = static_cast<std::uint32_t>(_motif.textures.size());
				_motif.textures.push_back(std::move(texture));
				_textures.emplace(key, index);
				return true;
			}

			std::optional<Image> decode(std::uint32_t index, ColorSpace colorSpace)
			{
				const SourceImage& source = _model.images[index];
				std::optional<Image> image = image::decodeImage(source.file, source.name, colorSpace);
				if (!image)
					_report.error = std::format("image \"{}\" cannot be read: it is damaged, or neither a PNG nor a JPEG file", source.name);
				return image;
			}

			/// Occlusion in red, roughness in green, metal in blue. A missing image is white: it changes nothing.
			std::optional<Image> packOrm(std::uint32_t metallicRoughness, std::uint32_t occlusion, float strength)
			{
				const bool isShared = metallicRoughness == occlusion;
				std::optional<Image> result;
				if (metallicRoughness != kNoIndex) {
					result = decode(metallicRoughness, ColorSpace::Linear);
					if (!result)
						return std::nullopt;
				}
				std::optional<Image> red;
				if (occlusion != kNoIndex && !isShared) {
					red = decode(occlusion, ColorSpace::Linear);
					if (!red)
						return std::nullopt;
				}

				if (!result) {
					result = Image{ red->width, red->height, ColorSpace::Linear, {} };
					result->levels.emplace_back(red->levels[0].size(), kFull);
				} else if (red) {
					// The smaller one grows: nothing is lost.
					const std::uint32_t width = std::max(result->width, red->width);
					const std::uint32_t height = std::max(result->height, red->height);
					for (std::optional<Image>* image : { &result, &red })
						if ((*image)->width != width || (*image)->height != height)
							**image = resizeImage(**image, width, height);
				}

				std::vector<std::byte>& pixels = result->levels[0];
				for (std::size_t i = 0; i < pixels.size(); i += 4) {
					// Without an occlusion, the red of the other image means nothing.
					const std::byte value = occlusion == kNoIndex ? kFull : isShared ? pixels[i] : red->levels[0][i];
					pixels[i] = strength == 1.0f ? value : toByte(1.0f + (toFloat(value) - 1.0f) * strength);
					pixels[i + 3] = kFull;
				}
				return result;
			}

			const SourceModel& _model;
			bool _flipsGreen;
			asset::MotifData& _motif;
			Report& _report;
			std::map<Key, std::uint32_t> _textures;	///< those of the motif
		};
	}

	bool convertMaterials(const SourceModel& model, bool flipGreen, asset::MotifData& motif, Report& report)
	{
		return MaterialConverter(model, flipGreen, motif, report).convert();
	}

	std::string shorten(const std::string& name)
	{
		return name.substr(0, std::numeric_limits<std::uint16_t>::max());
	}
}

#include "AssetTool/MaterialConverter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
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
			/// The images of a texture. Color: the colour, then the opacity. Normals: the normals. Orm: the occlusion,
			/// the roughness, the metal, then the last two in one image.
			using Sources = std::array<std::uint32_t, 4>;
			/// What a texture is made of: two materials that ask for the same share it.
			/// The last one is the alphaCutoff of PrepareOptions, kNoHoles without one.
			using Key = std::tuple<Use, Sources, float, float>;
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
				// Without holes, the opacity is never read.
				const std::uint32_t opacity = source.masked && source.opacityMap != source.baseColorMap ? source.opacityMap : kNoIndex;
				const bool isPacked = source.roughnessMap == kNoIndex && source.metallicMap == kNoIndex;
				const Sources orm{ source.occlusionMap, source.roughnessMap, source.metallicMap, isPacked ? source.metallicRoughnessMap : kNoIndex };
				if (!addTexture({ Use::Color, { source.baseColorMap, opacity, kNoIndex, kNoIndex }, 1.0f, cutoffOfImage(source) }, material.baseColorMap)
						|| !addTexture({ Use::Color, { source.emissiveMap, kNoIndex, kNoIndex, kNoIndex }, 1.0f, kNoHoles }, material.emissiveMap)
						|| !addTexture({ Use::Normals, { source.normalMap, kNoIndex, kNoIndex, kNoIndex }, source.normalScale, kNoHoles }, material.normalMap)
						|| !addTexture({ Use::Orm, orm, source.occlusionMap != kNoIndex ? source.occlusionStrength : 1.0f, kNoHoles }, material.ormMap))
					return false;
				_motif.materials.push_back(std::move(material));
				return true;
			}

			/// Gives in index the texture of key, made the first time; kNoIndex if key has no image.
			bool addTexture(const Key& key, std::uint32_t& index)
			{
				const auto& [use, sources, strength, cutoff] = key;
				// The name of the texture is the one of its main image.
				std::uint32_t named = kNoIndex;
				for (const std::size_t i : use == Use::Orm ? Sources{ 3, 1, 2, 0 } : Sources{ 0, 1, 2, 3 })
					if (named == kNoIndex)
						named = sources[i];
				if (named == kNoIndex)
					return true;
				if (const auto found = _textures.find(key); found != _textures.end()) {
					index = found->second;
					return true;
				}

				std::optional<Image> image;
				if (use == Use::Orm)
					image = packOrm(sources, strength);
				else if (use == Use::Color && sources[1] != kNoIndex)
					image = packOpacity(sources[0], sources[1]);
				else
					image = decode(sources[0], use == Use::Color ? ColorSpace::Srgb : ColorSpace::Linear);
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

			/// Gives the images the size of the largest one: nothing is lost.
			static void growToSameSize(std::span<Image> images)
			{
				std::uint32_t width = 0;
				std::uint32_t height = 0;
				for (const Image& image : images) {
					width = std::max(width, image.width);
					height = std::max(height, image.height);
				}
				for (Image& image : images)
					if (image.width != width || image.height != height)
						image = resizeImage(image, width, height);
			}

			/// The colour of an image, white if there is none, with the opacity of another one in its alpha.
			std::optional<Image> packOpacity(std::uint32_t color, std::uint32_t opacity)
			{
				std::optional<Image> holes = decode(opacity, ColorSpace::Linear);
				if (!holes)
					return std::nullopt;
				std::optional<Image> result = Image{ holes->width, holes->height, ColorSpace::Srgb, { std::vector<std::byte>(holes->levels[0].size(), kFull) } };
				if (color != kNoIndex && !(result = decode(color, ColorSpace::Srgb)))
					return std::nullopt;

				// An image without an alpha is full there, and says it in grey.
				std::size_t channel = 0;
				for (std::size_t i = 3; i < holes->levels[0].size() && channel == 0; i += 4)
					if (holes->levels[0][i] != kFull)
						channel = 3;

				std::array<Image, 2> images{ std::move(*result), std::move(*holes) };
				growToSameSize(images);
				for (std::size_t i = 0; i < images[0].levels[0].size(); i += 4)
					images[0].levels[0][i + 3] = images[1].levels[0][i + channel];
				return std::move(images[0]);
			}

			/// Occlusion in red, roughness in green, metal in blue. A missing image is white: it changes nothing.
			std::optional<Image> packOrm(const Sources& sources, float strength)
			{
				const auto& [occlusion, roughness, metallic, both] = sources;
				/// Where a channel of the result comes from.
				struct Channel {
					std::uint32_t source;
					std::size_t channel;	///< in that image
					std::size_t image{ 0 };	///< in images
				};
				std::array<Channel, 3> channels{ { { occlusion, 0 }, both != kNoIndex ? Channel{ both, 1 } : Channel{ roughness, 0 },
					both != kNoIndex ? Channel{ both, 2 } : Channel{ metallic, 0 } } };

				std::vector<Image> images;	// each one once, even if two channels come from it
				std::map<std::uint32_t, std::size_t> known;
				for (Channel& channel : channels) {
					if (channel.source == kNoIndex)
						continue;
					const auto [found, isNew] = known.try_emplace(channel.source, images.size());
					channel.image = found->second;
					if (!isNew)
						continue;
					std::optional<Image> image = decode(channel.source, ColorSpace::Linear);
					if (!image)
						return std::nullopt;
					images.push_back(std::move(*image));
				}
				growToSameSize(images);

				Image result{ images[0].width, images[0].height, ColorSpace::Linear, { std::vector<std::byte>(images[0].levels[0].size(), kFull) } };
				std::vector<std::byte>& pixels = result.levels[0];
				for (std::size_t c = 0; c < channels.size(); ++c)
					if (channels[c].source != kNoIndex)
						for (std::size_t i = 0; i < pixels.size(); i += 4)
							pixels[i + c] = images[channels[c].image].levels[0][i + channels[c].channel];
				if (strength != 1.0f)
					for (std::size_t i = 0; i < pixels.size(); i += 4)
						pixels[i] = toByte(1.0f + (toFloat(pixels[i]) - 1.0f) * strength);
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

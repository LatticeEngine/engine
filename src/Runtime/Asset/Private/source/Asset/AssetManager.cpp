#include "Asset/AssetManager.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <fstream>
#include <optional>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include "Asset/ImageTexture.h"
#include "Asset/MaterialFile.h"
#include "Asset/MotifFile.h"
#include "Image/Image.h"
#include "Logging/Logger.h"
#include "RHI/Device.h"
#include "RHI/Texture.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"

namespace lattice::asset {
	namespace {
		/// A path as the log and the names show it. Not path::string(), which fails on Windows if the language
		/// of the system misses one of its letters.
		std::string toText(const std::filesystem::path& path)
		{
			const std::u8string text = path.generic_u8string();
			return { text.begin(), text.end() };
		}

		std::optional<std::vector<std::byte>> readFile(const std::filesystem::path& path)
		{
			std::error_code error;
			const std::uintmax_t size = std::filesystem::file_size(path, error);
			if (error)
				return std::nullopt;
			std::vector<std::byte> bytes(static_cast<std::size_t>(size));
			std::ifstream file(path, std::ios::binary);
			if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
				return std::nullopt;
			return bytes;
		}

		/// The other way: from the text of a file, in UTF-8.
		std::filesystem::path toPath(std::string_view text)
		{
			return std::u8string(text.begin(), text.end());
		}

		/// name, or name.2, name.3... if it is taken: a model can give the same name to several things. The number only depends on
		/// the order in the file.
		std::string uniqueName(const std::string& name, std::unordered_set<std::string>& taken)
		{
			std::string result = name;
			for (int i = 2; !taken.insert(result).second; ++i)
				result = std::format("{}.{}", name, i);
			return result;
		}

		/// Whether no number of value is infinite or not a number. False if a material cannot have such a value.
		bool isUsable(const scene::FieldValue& value)
		{
			if (const float* number = std::get_if<float>(&value))
				return std::isfinite(*number);
			if (const math::Vec2* vector = std::get_if<math::Vec2>(&value))
				return std::isfinite(vector->x) && std::isfinite(vector->y);
			if (const math::Vec3* vector = std::get_if<math::Vec3>(&value))
				return std::isfinite(vector->x) && std::isfinite(vector->y) && std::isfinite(vector->z);
			if (const math::Vec4* vector = std::get_if<math::Vec4>(&value))
				return std::isfinite(vector->x) && std::isfinite(vector->y) && std::isfinite(vector->z) && std::isfinite(vector->w);
			return false;
		}

		/// Gives one value of a file to material. If it cannot, it stays as it was, and the log says why.
		void setValue(renderer::Material& material, const FieldData& field)
		{
			if (!isUsable(field.value))
			{
				LATTICE_LOG_ERROR(Asset, "Material {}: the value {} is not a finite float, Vec2, Vec3 or Vec4", material.name(), field.name);
				return;
			}
			std::visit([&](const auto& value) {
				using Type = std::decay_t<decltype(value)>;
				if constexpr (std::is_same_v<Type, float> || std::is_same_v<Type, math::Vec2> || std::is_same_v<Type, math::Vec3> || std::is_same_v<Type, math::Vec4>)
					material.set(field.name, value);	// it says if the surface has no such value
			}, field.value);
		}

		/// The triangles of a shape, of 1 unit. Empty if there is none with this name.
		renderer::MeshData makeShape(std::string_view name)
		{
			if (name == "Cube")
				return renderer::makeCube();
			if (name == "Sphere")
				return renderer::makeSphere();
			if (name == "Plane")
				return renderer::makePlane();
			return {};
		}
	}

	AssetManager::AssetManager(rhi::Device& device, renderer::Renderer& renderer, std::filesystem::path folder)
		: _device(device)
		, _renderer(renderer)
		, _folder(std::move(folder))
	{
	}

	AssetManager::~AssetManager()
	{
		for (const auto& [path, motif] : _motifs)
			destroy(*motif);
		// Before the images they read.
		for (const auto& [path, loaded] : _materials)
			_renderer.destroy(loaded->material);
		for (const auto& [path, texture] : _images)
			_device.destroy(*texture);
		for (const auto& [name, mesh] : _shapes)
			_renderer.destroy(*mesh);
	}

	MotifRef AssetManager::loadMotif(const std::filesystem::path& path)
	{
		// "Cars/../Car.lmotif" is "Car.lmotif".
		const std::filesystem::path normal = path.lexically_normal();
		const std::string key = toText(normal);
		if (const auto found = _motifs.find(key); found != _motifs.end())
			return found->second;

		std::shared_ptr<const Motif> motif = readMotif(normal);
		if (motif != nullptr)
			_motifs.emplace(key, motif);
		return motif;
	}

	renderer::MeshAsset AssetManager::findMesh(std::string_view name)
	{
		renderer::MeshAsset missing;		// what we give if it cannot be found
		missing.name = name;
		if (name.empty())
			return missing;

		const std::size_t colon = name.find(':');
		if (colon == std::string_view::npos)	// there is no colon
		{
			LATTICE_LOG_ERROR(Asset, "\"{}\" is not the name of a mesh: it must be as Car.lmotif:Wheel or Shapes:Cube", name);
			return missing;
		}
		const std::string_view file = name.substr(0, colon);	// before the colon
		const std::string_view item = name.substr(colon + 1);	// after it

		if (file == "Shapes")	// not a file
		{
			const renderer::MeshAsset shape = findShape(item);
			if (shape.mesh.isNull())
				return missing;		// findShape says why in the log
			return shape;
		}

		const MotifRef motif = loadMotif(toPath(file));
		if (motif == nullptr)
			return missing;		// loadMotif says why in the log

		const renderer::MeshAsset found = motif->mesh(item);
		if (found.mesh.isNull())
		{
			LATTICE_LOG_ERROR(Asset, "The motif {} has no mesh {}", motif->path(), item);
			return missing;
		}
		return found;
	}

	renderer::MaterialAsset AssetManager::findMaterial(std::string_view name)
	{
		renderer::MaterialAsset missing;		// what we give if it cannot be found
		missing.name = name;
		if (name.empty())
			return missing;

		if (name.ends_with(".lmaterial"))	// a file of its own
		{
			const renderer::MaterialAsset loaded = loadMaterial(toPath(name));
			if (loaded.material.isNull())
				return missing;		// loadMaterial says why in the log
			return loaded;
		}

		const std::size_t colon = name.find(':');
		if (colon == std::string_view::npos)	// there is no colon
		{
			LATTICE_LOG_ERROR(Asset, "\"{}\" is not the name of a material: it must be as Car.lmotif:Paint or Wood.lmaterial", name);
			return missing;
		}
		const std::string_view file = name.substr(0, colon);	// before the colon
		const std::string_view item = name.substr(colon + 1);	// after it

		const MotifRef motif = loadMotif(toPath(file));
		if (motif == nullptr)
			return missing;		// loadMotif says why in the log

		const renderer::MaterialAsset found = motif->material(item);
		if (found.material.isNull())
		{
			LATTICE_LOG_ERROR(Asset, "The motif {} has no material {}", motif->path(), item);
			return missing;
		}
		return found;
	}

	std::vector<std::string> AssetManager::files() const
	{
		std::vector<std::string> names;
		std::error_code error;	// a folder that cannot be read has no file
		std::filesystem::recursive_directory_iterator file(_folder, std::filesystem::directory_options::skip_permission_denied, error);
		for (; !error && file != std::filesystem::recursive_directory_iterator(); file.increment(error))
		{
			std::error_code ignored;
			if (file->is_regular_file(ignored))
				names.push_back(toText(file->path().lexically_relative(_folder)));
		}
		std::sort(names.begin(), names.end());
		return names;
	}

	std::vector<std::string> AssetManager::meshNames()
	{
		std::vector<std::string> names{ "Shapes:Cube", "Shapes:Plane", "Shapes:Sphere" };
		for (const std::string& file : files())
			if (file.ends_with(".lmotif"))
				if (const MotifRef motif = loadMotif(toPath(file)))
					for (const std::string& mesh : motif->meshNames())
						names.push_back(std::format("{}:{}", file, mesh));
		return names;
	}

	std::vector<std::string> AssetManager::materialNames()
	{
		std::vector<std::string> names;
		for (const std::string& file : files())
		{
			if (file.ends_with(".lmaterial"))
				names.push_back(file);
			else if (file.ends_with(".lmotif"))
				if (const MotifRef motif = loadMotif(toPath(file)))
					for (const std::string& material : motif->materialNames())
						names.push_back(std::format("{}:{}", file, material));
		}
		return names;
	}

	renderer::MeshAsset AssetManager::findShape(std::string_view name)
	{
		const std::string key(name);
		const std::string wholeName = "Shapes:" + key;
		if (const auto found = _shapes.find(key); found != _shapes.end())
			return { wholeName, *found->second, found->second };

		const renderer::MeshData data = makeShape(name);
		if (data.vertices.empty())
		{
			LATTICE_LOG_ERROR(Asset, "There is no shape {}: only Cube, Sphere and Plane", name);
			return {};
		}

		const renderer::MeshHandle mesh = _renderer.createMesh(data, wholeName);
		if (mesh.isNull())
			return {};

		const auto kept = std::make_shared<const renderer::MeshHandle>(mesh);
		_shapes.emplace(key, kept);	// for the next ones
		return { wholeName, mesh, kept };
	}

	renderer::MaterialAsset AssetManager::loadMaterial(const std::filesystem::path& path)
	{
		// "Woods/../Wood.lmaterial" is "Wood.lmaterial".
		const std::filesystem::path normal = path.lexically_normal();
		const std::string key = toText(normal);

		auto found = _materials.find(key);
		if (found == _materials.end())
		{
			std::shared_ptr<LoadedMaterial> loaded = readMaterial(normal);
			if (loaded == nullptr)
				return {};
			found = _materials.emplace(key, std::move(loaded)).first;	// for the next ones
		}
		return { key, found->second->material, found->second };
	}

	std::shared_ptr<AssetManager::LoadedMaterial> AssetManager::readMaterial(const std::filesystem::path& path)
	{
		const std::optional<MaterialData> data = loadMaterialFile(_folder / path);
		if (!data)
			return nullptr;		// logged

		const std::string name = toText(path);
		const renderer::MaterialDesc desc{ .surface = data->surface, .name = name, .twoSided = data->twoSided, .masked = data->masked };

		auto loaded = std::make_shared<LoadedMaterial>();
		if (data->surface == "Standard")
			loaded->material = _renderer.createStandardMaterial(desc);	// with its usual values
		else
			loaded->material = _renderer.createMaterial(desc);

		if (_renderer.material(loaded->material) == nullptr)
			return nullptr;		// the Renderer says why in the log
		fill(*loaded, *data);
		return loaded;
	}

	void AssetManager::fill(LoadedMaterial& loaded, const MaterialData& data)
	{
		renderer::Material& material = *_renderer.material(loaded.material);
		material.setAlphaCutoff(data.alphaCutoff);
		for (const FieldData& value : data.values)
			setValue(material, value);

		std::vector<ImageRef> images;	// the ones it had stay until the end: most often they are the same
		for (const MaterialImage& image : data.images)
		{
			ImageRef texture = loadImage(toPath(image.path), image.isColor);
			if (texture == nullptr)
				continue;		// drawn without it
			material.setTexture(image.name, *texture);
			images.push_back(std::move(texture));	// keeps it loaded
		}
		// The ones that it no longer has.
		for (const std::string& name : material.textureNames())
			if (std::ranges::find(data.images, name, &MaterialImage::name) == data.images.end())
				material.setTexture(name, {});
		loaded.images = std::move(images);
	}

	bool AssetManager::updateMaterial(std::string_view name, const MaterialData& data)
	{
		const auto found = _materials.find(toText(toPath(name).lexically_normal()));
		if (found == _materials.end())
			return false;
		const renderer::Material& material = *_renderer.material(found->second->material);
		if (material.surfaceName() != data.surface || material.isTwoSided() != data.twoSided || material.isMasked() != data.masked)
			return false;
		fill(*found->second, data);
		return true;
	}

	AssetManager::ImageRef AssetManager::loadImage(const std::filesystem::path& path, bool isColor)
	{
		// The same file gives two textures if it is read in both ways.
		const std::filesystem::path normal = path.lexically_normal();
		const std::string key = toText(normal) + (isColor ? " (colour)" : " (data)");
		if (const auto found = _images.find(key); found != _images.end())
			return found->second;

		const image::ColorSpace colorSpace = isColor ? image::ColorSpace::Srgb : image::ColorSpace::Linear;
		std::optional<image::Image> image = image::loadImage(_folder / normal, colorSpace);
		if (!image)
			return nullptr;		// logged

		image::generateMips(*image);
		const rhi::TextureHandle texture = createTexture(_device, *image, key);
		if (texture.isNull())
			return nullptr;		// logged

		const ImageRef loaded = std::make_shared<const rhi::TextureHandle>(texture);
		_images.emplace(key, loaded);	// for the next ones
		return loaded;
	}

	void AssetManager::collectUnused()
	{
		std::erase_if(_motifs, [this](const auto& entry) {
			if (entry.second.use_count() > 1)
				return false;
			destroy(*entry.second);
			return true;
		});
		// Before the images: a material that goes away releases its own.
		std::erase_if(_materials, [this](const auto& entry) {
			if (entry.second.use_count() > 1)
				return false;
			_renderer.destroy(entry.second->material);
			return true;
		});
		std::erase_if(_images, [this](const auto& entry) {
			if (entry.second.use_count() > 1)
				return false;
			_device.destroy(*entry.second);
			return true;
		});
	}

	std::shared_ptr<const Motif> AssetManager::readMotif(const std::filesystem::path& path)
	{
		const auto start = std::chrono::steady_clock::now();
		const std::filesystem::path file = _folder / path;
		const std::optional<std::vector<std::byte>> bytes = readFile(file);
		if (!bytes) {
			LATTICE_LOG_ERROR(Asset, "Could not read the motif {}: is it in a lattice_add_motifs of the program?", toText(file));
			return nullptr;
		}
		std::optional<MotifData> data = decodeMotifFile(*bytes, toText(path));
		if (!data)
			return nullptr;	// logged

		// Not make_shared: only this class can call the constructor.
		const std::shared_ptr<Motif> motif(new Motif(toText(path.stem()), toText(path), std::move(data->nodes)));
		if (!createTextures(*data, *motif) || !createMaterials(*data, *motif) || !createMeshes(*data, *motif)) {
			destroy(*motif);
			return nullptr;
		}
		// The time of this thread: the GPU may still be copying.
		const std::chrono::duration<double, std::milli> time = std::chrono::steady_clock::now() - start;
		LATTICE_LOG_INFO(Asset, "Motif {} loaded in {:.1f} ms: {} KB, {} meshes, {} materials, {} textures", toText(path), time.count(),
			bytes->size() / 1024, motif->_meshes.size(), motif->_materials.size(), motif->_textures.size());
		return motif;
	}

	bool AssetManager::createTextures(const MotifData& data, Motif& motif)
	{
		motif._textures.reserve(data.textures.size());
		for (const MotifTexture& source : data.textures) {
			SharedTexture& texture = _textures[source.hash];
			++texture.uses;
			motif._textures.push_back(source.hash);
			if (!texture.handle.isNull())
				continue;	// another motif has it

			std::vector<rhi::TextureLevel> levels;
			levels.reserve(source.levels.size());
			for (const std::vector<std::byte>& blocks : source.levels)
				levels.push_back({ blocks.data() });
			const std::string name = std::format("{}/{}", motif.name(), source.name);
			rhi::TextureDesc desc;
			desc.usage = rhi::TextureUsage::Sampled;
			desc.format = source.format;
			desc.width = source.width;
			desc.height = source.height;
			desc.levels = levels;
			desc.name = name;
			texture.handle = _device.createTexture(desc);
			if (texture.handle.isNull())
				return false;
		}
		return true;
	}

	bool AssetManager::createMaterials(const MotifData& data, Motif& motif)
	{
		motif._materials.reserve(data.materials.size());
		std::unordered_set<std::string> names;
		for (const MotifMaterial& source : data.materials) {
			const std::string name = std::format("{}/{}", motif.name(), source.name);
			const renderer::MaterialHandle handle = _renderer.createStandardMaterial(renderer::MaterialDesc{ .name = name, .twoSided = source.twoSided, .masked = source.masked });
			renderer::Material* material = _renderer.material(handle);
			if (material == nullptr)
				return false;
			motif._materials.push_back({ uniqueName(source.name, names), handle });
			material->set("baseColor", source.baseColor);
			material->set("emissive", source.emissive);
			material->set("metallic", source.metallic);
			material->set("roughness", source.roughness);
			material->setAlphaCutoff(source.alphaCutoff);
			const auto setMap = [&](std::string_view map, std::uint32_t index) {
				if (index != kNoIndex)
					material->setTexture(map, _textures.at(data.textures[index].hash).handle);
			};
			setMap("baseColorMap", source.baseColorMap);
			setMap("normalMap", source.normalMap);
			setMap("ormMap", source.ormMap);
			setMap("emissiveMap", source.emissiveMap);
		}
		return true;
	}

	bool AssetManager::createMeshes(const MotifData& data, Motif& motif)
	{
		motif._meshes.reserve(data.meshes.size());
		std::unordered_set<std::string> names;
		for (const MotifMesh& mesh : data.meshes) 
		{
			std::vector<Motif::Part>& parts = motif._meshes.emplace_back();
			parts.reserve(mesh.parts.size());
			for (const MotifPart& part : mesh.parts) 
			{
				const renderer::MeshHandle handle = _renderer.createMesh(part.triangles, std::format("{}/{}", motif.name(), mesh.name));
				if (handle.isNull())
					return false;

				parts.push_back({ uniqueName(mesh.name, names), handle, part.material });
			}
		}
		return true;
	}

	void AssetManager::destroy(const Motif& motif)
	{
		for (const std::vector<Motif::Part>& parts : motif._meshes)
			for (const Motif::Part& part : parts)
				_renderer.destroy(part.mesh);
		// Before the textures they read.
		for (const Motif::NamedMaterial& material : motif._materials)
			_renderer.destroy(material.material);
		for (const std::uint64_t hash : motif._textures) {
			const auto found = _textures.find(hash);
			if (--found->second.uses > 0)
				continue;
			_device.destroy(found->second.handle);
			_textures.erase(found);
		}
	}
}

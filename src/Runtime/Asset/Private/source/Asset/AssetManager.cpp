#include "Asset/AssetManager.h"

#include <chrono>
#include <cstdint>
#include <format>
#include <fstream>
#include <optional>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Asset/MotifFile.h"
#include "Logging/Logger.h"
#include "RHI/Device.h"
#include "RHI/Texture.h"
#include "Renderer/Renderer.h"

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
			LATTICE_LOG_ERROR(Asset, "\"{}\" is not the name of a mesh: it must be as Car.lmotif:Wheel", name);
			return missing;
		}
		const std::string_view file = name.substr(0, colon);	// before the colon
		const std::string_view item = name.substr(colon + 1);	// after it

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

		const std::size_t colon = name.find(':');
		if (colon == std::string_view::npos)	// there is no colon
		{
			LATTICE_LOG_ERROR(Asset, "\"{}\" is not the name of a material: it must be as Car.lmotif:Paint", name);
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

	void AssetManager::collectUnused()
	{
		std::erase_if(_motifs, [this](const auto& entry) {
			if (entry.second.use_count() > 1)
				return false;
			destroy(*entry.second);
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

#include "Asset/AssetManager.h"

#include <cstdint>
#include <format>
#include <fstream>
#include <optional>
#include <system_error>
#include <utility>
#include <vector>

#include "Asset/MotifFile.h"
#include "Logging/Logger.h"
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
	}

	AssetManager::AssetManager(renderer::Renderer& renderer, std::filesystem::path folder)
		: _renderer(renderer)
		, _folder(std::move(folder))
	{
	}

	AssetManager::~AssetManager()
	{
		for (const auto& [path, motif] : _motifs)
			destroy(*motif);
		_renderer.destroy(_grey);
	}

	MotifRef AssetManager::loadMotif(const std::filesystem::path& path)
	{
		// "Cars/../Car.motif" is "Car.motif".
		const std::filesystem::path normal = path.lexically_normal();
		const std::string key = toText(normal);
		if (const auto found = _motifs.find(key); found != _motifs.end())
			return found->second;

		std::shared_ptr<const Motif> motif = readMotif(normal);
		if (motif != nullptr)
			_motifs.emplace(key, motif);
		return motif;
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
		const std::shared_ptr<Motif> motif(new Motif(toText(path.stem()), std::move(data->nodes)));
		motif->_meshes.reserve(data->meshes.size());
		for (const MotifMesh& mesh : data->meshes) {
			std::vector<Motif::Part>& parts = motif->_meshes.emplace_back();
			parts.reserve(mesh.parts.size());
			for (const MotifPart& part : mesh.parts) {
				const renderer::MeshHandle handle = _renderer.createMesh(part.triangles, std::format("{}/{}", motif->name(), mesh.name));
				if (handle.isNull()) {
					destroy(*motif);	// the ones made before; the renderer logged why
					return nullptr;
				}
				parts.push_back({ handle, greyMaterial() });
			}
		}
		return motif;
	}

	void AssetManager::destroy(const Motif& motif)
	{
		for (const std::vector<Motif::Part>& parts : motif._meshes)
			for (const Motif::Part& part : parts)
				_renderer.destroy(part.mesh);
	}

	renderer::MaterialHandle AssetManager::greyMaterial()
	{
		if (_grey.isNull()) {
			_grey = _renderer.createStandardMaterial("Motif");
			if (renderer::Material* material = _renderer.material(_grey))
				material->set("baseColor", math::Vec4(0.5f, 0.5f, 0.5f, 1.0f));
		}
		return _grey;
	}
}

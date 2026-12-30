#pragma once

/// @file
/// AssetManager: loads the assets of a game, once each, and destroys the ones nobody uses any more
/// (ADR-0026, section 8).

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

#include "Asset/Motif.h"
#include "RHI/Handle.h"
#include "Renderer/AssetSource.h"
#include "Renderer/Material.h"

namespace lattice::rhi {
	class Device;
}

namespace lattice::renderer {
	class Renderer;
}

namespace lattice::asset {
	/// Application owns one, given by assets().
	class AssetManager final : public renderer::AssetSource {
	public:
		/// Loads from folder, and puts the textures in device, the meshes and the materials in renderer. Both
		/// must outlive it.
		AssetManager(rhi::Device& device, renderer::Renderer& renderer, std::filesystem::path folder);
		/// Destroys what the motifs have on the GPU, used or not: the scenes that show them must go first.
		~AssetManager();

		AssetManager(const AssetManager&) = delete;
		AssetManager& operator=(const AssetManager&) = delete;

		/// The motif of a .lmotif file, whose path is relative to the folder of the assets. Asking twice for the
		/// same one gives the same motif, read once. Null if it fails: the reason is in the log.
		///
		/// It stays as long as a MotifRef or one of its instances does. Keep the MotifRef of a model that comes
		/// and goes, such as a projectile, or it is read again each time.
		///
		/// Its materials are shared by its instances: changing one, found with MeshComponent::material, changes
		/// them all.
		[[nodiscard]] MotifRef loadMotif(const std::filesystem::path& path);

		/// The mesh of a motif: the path of its file, a colon, then its name in it, as "Cars/Car.lmotif:Wheel". See Motif::mesh.
		[[nodiscard]] renderer::MeshAsset findMesh(std::string_view name) override;
		/// The material of a motif, designated in the same way.
		[[nodiscard]] renderer::MaterialAsset findMaterial(std::string_view name) override;

		/// Destroys the motifs that have neither a MotifRef nor an instance left. Application calls it at the end
		/// of each frame: a motif asked for again before that is not read twice.
		void collectUnused();

		/// How many motifs are loaded.
		[[nodiscard]] std::size_t motifCount() const noexcept { return _motifs.size(); }
		/// How many textures they have. An image that several motifs use counts once.
		[[nodiscard]] std::size_t textureCount() const noexcept { return _textures.size(); }

	private:
		/// A texture, and how many times the motifs use it.
		struct SharedTexture {
			rhi::TextureHandle handle;
			std::uint32_t uses{ 0 };
		};

		/// Reads the file and sends what it holds to the GPU. Null if it fails, after logging why.
		std::shared_ptr<const Motif> readMotif(const std::filesystem::path& path);
		/// Fill motif from data. False if the GPU refuses something, after logging why: motif then has what was
		/// made before, for destroy.
		bool createTextures(const MotifData& data, Motif& motif);
		bool createMaterials(const MotifData& data, Motif& motif);
		bool createMeshes(const MotifData& data, Motif& motif);
		void destroy(const Motif& motif);

		rhi::Device& _device;
		renderer::Renderer& _renderer;
		std::filesystem::path _folder;
		/// By MotifTexture::hash.
		std::unordered_map<std::uint64_t, SharedTexture> _textures;
		/// By path. A motif is unused when this reference is the only one.
		std::unordered_map<std::string, std::shared_ptr<const Motif>> _motifs;
	};
}

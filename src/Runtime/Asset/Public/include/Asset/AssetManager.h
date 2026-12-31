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
#include <vector>

#include "Asset/MaterialFile.h"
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
		/// Destroys what the motifs and the materials have on the GPU, used or not: the scenes that show them must go first.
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
		///
		/// Or a shape, which needs no file: "Shapes:Cube", "Shapes:Sphere" or "Shapes:Plane", of 1 unit, as renderer::makeCube,
		/// makeSphere and makePlane give them. To stretch one, scale its node.
		[[nodiscard]] renderer::MeshAsset findMesh(std::string_view name) override;
		/// The material of a motif, designated in the same way, or the one of a .lmaterial file: its path, as "Woods/Oak.lmaterial".
		/// Asking twice for the same file gives the same material, read once.
		///
		/// An image or a value that cannot be used is left out, and the log says why: the material is drawn without it.
		[[nodiscard]] renderer::MaterialAsset findMaterial(std::string_view name) override;

		/// The folder of the assets.
		[[nodiscard]] const std::filesystem::path& folder() const noexcept { return _folder; }
		/// All the files of folder(), and of the ones inside it, relative to it: "Cars/Car.lmotif". In alphabetical order.
		[[nodiscard]] std::vector<std::string> files() const;
		/// All the names that findMesh() accepts, for a list to choose in. It loads every motif: not for each frame.
		[[nodiscard]] std::vector<std::string> meshNames();
		/// The same for findMaterial().
		[[nodiscard]] std::vector<std::string> materialNames();

		/// Gives a loaded .lmaterial other values and other images, without reading its file, for an editor: every object that uses it changes.
		/// @param name the one that findMaterial() was given.
		/// @return false if nothing changed: it is not loaded, or data has another surface, twoSided or masked, which a material keeps
		/// all its life. Write the file, let it go, then ask for it again.
		bool updateMaterial(std::string_view name, const MaterialData& data);

		/// Destroys the motifs that have neither a MotifRef nor an instance left, the materials of .lmaterial files that nothing uses,
		/// then the images that no material uses. Application calls it at the end of each frame: what is asked for again before that is
		/// not read twice.
		void collectUnused();

		/// How many motifs are loaded.
		[[nodiscard]] std::size_t motifCount() const noexcept { return _motifs.size(); }
		/// How many textures they have. An image that several motifs use counts once.
		[[nodiscard]] std::size_t textureCount() const noexcept { return _textures.size(); }
		/// How many .lmaterial files are loaded.
		[[nodiscard]] std::size_t materialCount() const noexcept { return _materials.size(); }
		/// How many images these files have. One that several of them use counts once.
		[[nodiscard]] std::size_t imageCount() const noexcept { return _images.size(); }

	private:
		/// A texture, and how many times the motifs use it.
		struct SharedTexture {
			rhi::TextureHandle handle;
			std::uint32_t uses{ 0 };
		};

		/// The texture of an image file. It stays as long as a LoadedMaterial has one of these.
		using ImageRef = std::shared_ptr<const rhi::TextureHandle>;

		/// The material of a .lmaterial file.
		struct LoadedMaterial {
			renderer::MaterialHandle material;
			std::vector<ImageRef> images;	///< the ones it reads
		};

		/// The shape with this name, "Cube", made the first time it is asked for. Its handle is null if there is none, after logging why.
		renderer::MeshAsset findShape(std::string_view name);

		/// The material of a .lmaterial file, from _materials or else from the disk. Its handle is null if it fails, after logging why.
		renderer::MaterialAsset loadMaterial(const std::filesystem::path& path);
		/// Reads the file, and makes its material. Null if it fails, after logging why.
		std::shared_ptr<LoadedMaterial> readMaterial(const std::filesystem::path& path);
		/// Gives loaded what data says, except what a material keeps all its life.
		void fill(LoadedMaterial& loaded, const MaterialData& data);
		/// The texture of an image, with its mipmaps, from _images or else from the disk. Null if it fails, after logging why.
		/// @param isColor MaterialImage::isColor. The same file read in both ways gives two textures.
		ImageRef loadImage(const std::filesystem::path& path, bool isColor);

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
		/// By path. The same.
		std::unordered_map<std::string, std::shared_ptr<LoadedMaterial>> _materials;
		/// By path, with " (colour)" or " (data)" after it. The same.
		std::unordered_map<std::string, ImageRef> _images;
		/// By name, "Cube". They are small: they stay until the end.
		std::unordered_map<std::string, std::shared_ptr<const renderer::MeshHandle>> _shapes;
	};
}

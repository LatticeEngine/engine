#pragma once

/// @file
/// AssetManager: loads the assets of a game, once each, and destroys the ones nobody uses any more
/// (ADR-0026, section 8).

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>

#include "Asset/Motif.h"
#include "Renderer/Material.h"

namespace lattice::renderer {
	class Renderer;
}

namespace lattice::asset {
	/// Application owns one, given by assets().
	class AssetManager {
	public:
		/// Loads from folder, and puts the meshes and the materials in renderer, which must outlive it.
		AssetManager(renderer::Renderer& renderer, std::filesystem::path folder);
		/// Destroys what the motifs have on the GPU, used or not: the scenes that show them must go first.
		~AssetManager();

		AssetManager(const AssetManager&) = delete;
		AssetManager& operator=(const AssetManager&) = delete;

		/// The motif of a .motif file, whose path is relative to the folder of the assets. Asking twice for the
		/// same one gives the same motif, read once. Null if it fails: the reason is in the log.
		///
		/// It stays as long as a MotifRef or one of its instances does. Keep the MotifRef of a model that comes
		/// and goes, such as a projectile, or it is read again each time.
		[[nodiscard]] MotifRef loadMotif(const std::filesystem::path& path);

		/// Destroys the motifs that have neither a MotifRef nor an instance left. Application calls it at the end
		/// of each frame: a motif asked for again before that is not read twice.
		void collectUnused();

		/// How many motifs are loaded.
		[[nodiscard]] std::size_t motifCount() const noexcept { return _motifs.size(); }

	private:
		/// Reads the file and sends its meshes to the GPU. Null if it fails, after logging why.
		std::shared_ptr<const Motif> readMotif(const std::filesystem::path& path);
		void destroy(const Motif& motif);
		/// What every mesh is drawn with, until the motifs have their own materials. Made the first time.
		renderer::MaterialHandle greyMaterial();

		renderer::Renderer& _renderer;
		std::filesystem::path _folder;
		renderer::MaterialHandle _grey;
		/// By path. A motif is unused when this reference is the only one.
		std::unordered_map<std::string, std::shared_ptr<const Motif>> _motifs;
	};
}

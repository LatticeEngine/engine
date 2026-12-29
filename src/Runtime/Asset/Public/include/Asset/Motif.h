#pragma once

/// @file
/// Motif: a model that can be copied into a scene as many times as wanted (ADR-0026, section 1).

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "Asset/MotifFile.h"
#include "Renderer/Material.h"
#include "Renderer/Mesh.h"
#include "Scene/Component.h"

namespace lattice::scene {
	class Node;
	class Scene;
}

namespace lattice::asset {
	class Motif;

	/// A reference to a motif: as long as one exists, the motif stays. Null if it could not be loaded.
	using MotifRef = std::shared_ptr<const Motif>;

	/// A tree of nodes with their names, transforms, meshes and materials: what Unity calls a prefab. In
	/// crystallography, a crystal is a lattice and a motif repeated at each of its points.
	///
	/// Made by AssetManager::loadMotif. Its meshes and its materials are on the GPU once, whatever the number
	/// of instances.
	class Motif : public std::enable_shared_from_this<Motif> {
	public:
		Motif(const Motif&) = delete;
		Motif& operator=(const Motif&) = delete;

		/// The name of its file, without the extension.
		[[nodiscard]] const std::string& name() const noexcept { return _name; }
		/// Its nodes, parents before their children. An instance has one more, above them.
		[[nodiscard]] const std::vector<MotifNode>& nodes() const noexcept { return _nodes; }

		/// Copies the tree into scene, below a new node named after the motif, and returns that node. It is at
		/// the origin: move it with its Transform.
		///
		/// The nodes belong to the scene like any others: they can be moved, renamed or destroyed one by one, and
		/// changing one changes neither the motif nor the other instances. Each material of a mesh gives a
		/// MeshComponent. The instance keeps the motif alive.
		scene::Node& instantiate(scene::Scene& scene) const;
		/// The same below parent, relative to it.
		scene::Node& instantiate(scene::Scene& scene, scene::Node& parent) const;

	private:
		friend class AssetManager;	// makes it, and destroys what is on the GPU

		/// One material of a mesh.
		struct Part {
			renderer::MeshHandle mesh;
			renderer::MaterialHandle material;
		};

		Motif(std::string name, std::vector<MotifNode> nodes) noexcept : _name(std::move(name)), _nodes(std::move(nodes)) {}

		std::string _name;
		std::vector<renderer::MaterialHandle> _materials;
		std::vector<std::uint64_t> _textures;	///< their hashes: AssetManager owns them, shared with the other motifs
		std::vector<MotifNode> _nodes;
		std::vector<std::vector<Part>> _meshes;	///< the parts of each mesh; MotifNode::mesh points here
	};

	/// Keeps a motif alive while a node shows one of its meshes. Added by Motif::instantiate; a MeshComponent
	/// added by hand with a mesh of a motif needs one too.
	class MotifInstance final : public scene::Component {
	public:
		explicit MotifInstance(MotifRef motif) noexcept : _motif(std::move(motif)) {}

		/// The motif this node comes from.
		[[nodiscard]] const MotifRef& motif() const noexcept { return _motif; }

	private:
		MotifRef _motif;
	};
}

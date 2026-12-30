#pragma once

/// @file
/// AssetSource: gives the mesh or the material that a name designates (ADR-0029, section 4).

#include <memory>
#include <string>
#include <string_view>

#include "Renderer/Material.h"
#include "Renderer/Mesh.h"

namespace lattice::renderer {
	/// A mesh that has a name: a handle only lives in one run, the name is what a scene file keeps.
	struct MeshAsset {
		std::string name;		///< "Cars/Car.lmotif:Wheel"; empty for none
		MeshHandle mesh;		///< null if it could not be found
		std::shared_ptr<const void> owner;	///< the mesh stays as long as this does
	};

	/// A material that has a name.
	struct MaterialAsset {
		std::string name;		///< "Cars/Car.lmotif:Paint"; empty for none
		MaterialHandle material;	///< null if it could not be found
		std::shared_ptr<const void> owner;	///< the material stays as long as this does
	};

	/// What loads the assets. The Renderer does not know it: AssetManager, in the module Asset, is one. A component finds it with
	/// scene().system<AssetSource>().
	class AssetSource {
	public:
		AssetSource() = default;
		AssetSource(const AssetSource&) = delete;
		AssetSource& operator=(const AssetSource&) = delete;

		/// The mesh with this name. It is loaded if it is not there yet.
		///
		/// If it cannot be found, the result has the name that was asked, a null handle and no owner: a file that is missing today
		/// is not forgotten. One error in the log says why, unless the name is empty.
		[[nodiscard]] virtual MeshAsset findMesh(std::string_view name) = 0;
		/// The same for a material.
		[[nodiscard]] virtual MaterialAsset findMaterial(std::string_view name) = 0;

	protected:
		~AssetSource() = default;	// never destroyed through this class
	};
}

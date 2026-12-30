#pragma once

/// @file
/// MeshComponent: the component that makes a node visible (ADR-0021, section 2).

#include <cstdint>
#include <memory>
#include <string>
#include <tuple>

#include "Geometry/DynamicBVH.h"
#include "Math/Matrix.h"
#include "Renderer/AssetSource.h"
#include "Renderer/Material.h"
#include "Renderer/Mesh.h"
#include "Scene/Component.h"
#include "Scene/Transform.h"

namespace lattice::renderer {
	class Renderer;

	/// Draws a mesh with a material, where its node is. It only refers to them: a hundred crates share
	/// one mesh and one material, made by the Renderer.
	///
	/// While its node is active, it is known by the Renderer of its scene (Scene::addSystem); in a scene
	/// without one, it does nothing.
	///
	/// With a null mesh, the object is not drawn. With a null material, it is drawn with a checkerboard, meant to be
	/// noticed (ADR-0029, section 2). If one of them was destroyed, the same happens, and an error is logged, once.
	///
	/// A mesh and a material made in code are given by their handle. Those of a file are given by their name, which a scene file
	/// keeps: the AssetSource of the scene finds them (ADR-0029, section 4).
	///
	/// A negative scale draws the mesh as in a mirror: a left wheel can be made from the right one.
	class MeshComponent final : public scene::Component {
	public:
		/// Added with it if the node has none.
		using Requires = std::tuple<scene::Transform>;

		/// Nothing to draw yet.
		MeshComponent() = default;
		/// Draws mesh with material.
		MeshComponent(MeshHandle mesh, MaterialHandle material) noexcept : _mesh(mesh), _material(material) {}
		/// Draws a mesh and a material that were already found by their name. Each one stays loaded as long as this component uses it.
		MeshComponent(MeshAsset mesh, MaterialAsset material) noexcept;

		/// @name What it draws
		/// @{

		/// The mesh, null if there is none.
		[[nodiscard]] MeshHandle mesh() const noexcept { return _mesh; }
		/// Another mesh, from the next frame drawn. The name is forgotten: this one has none.
		void setMesh(MeshHandle mesh);
		/// The material, null if there is none.
		[[nodiscard]] MaterialHandle material() const noexcept { return _material; }
		/// Another material, from the next frame drawn. Only this object changes. The name is forgotten.
		void setMaterial(MaterialHandle material) noexcept;
		/// The name of its mesh, "Cars/Car.lmotif:Wheel". Empty if it has none, or if it was given by its handle.
		[[nodiscard]] const std::string& meshName() const noexcept { return _meshName; }
		/// The mesh with this name, found at once if it is enabled, or else when it will be. It stays loaded as long as this component
		/// uses it.
		///
		/// If it cannot be found, the name is kept, nothing is drawn, and the log says why. It is searched again each time the
		/// component is enabled.
		void setMeshName(std::string name);
		/// The name of its material, "Cars/Car.lmotif:Paint". Empty if it has none, or if it was given by its handle.
		[[nodiscard]] const std::string& materialName() const noexcept { return _materialName; }
		/// The same as setMeshName for the material: without it, the checkerboard is drawn.
		void setMaterialName(std::string name);
		/// Whether it stops the lights that cast shadows; true by default. False for the glass of a bulb, whose light
		/// is inside. It still receives the shadows of the others.
		[[nodiscard]] bool castsShadows() const noexcept { return _castsShadows; }
		void setCastsShadows(bool castsShadows) noexcept { _castsShadows = castsShadows; }

		/// @}

		/// @name Component
		/// @{

		/// Finds what it only knows by its name, then makes itself known by the Renderer of the scene.
		void onEnable() override;
		/// The Renderer forgets it.
		void onDisable() override;
		/// The names of its mesh and of its material, and whether it casts shadows.
		void describe(scene::Fields& fields) override;

		/// @}

	private:
		friend class Renderer;	// sets everything below _renderer

		/// Asks the AssetSource of the scene for the mesh named _meshName. Without a name or without a source, changes nothing.
		void findMesh();
		/// The same for the material.
		void findMaterial();

		MeshHandle _mesh;
		std::string _meshName;
		std::shared_ptr<const void> _meshOwner;	// keeps the file of the mesh loaded; null if it was not found by its name
		MaterialHandle _material;
		std::string _materialName;
		std::shared_ptr<const void> _materialOwner;	// the same for the material
		bool _castsShadows = true;
		Renderer* _renderer = nullptr;	// the one that knows it; null while disabled
		geometry::DynamicBVH::ProxyId _proxy = geometry::DynamicBVH::NULL_PROXY;	// its box in the tree of _renderer; none without a mesh
		std::uint32_t _draw = 0;	// its place in the draws of the last frame that drew it
		math::Mat4 _drawnWorld;				// its world matrix in that frame
		std::uint64_t _drawnFrame = 0;		// the number of that frame; 0: never drawn
		bool _missingLogged = false;	// its mesh or its material no longer exists, and the log says so
	};
}

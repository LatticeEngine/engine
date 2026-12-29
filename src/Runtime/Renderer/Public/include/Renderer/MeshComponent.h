#pragma once

/// @file
/// MeshComponent: the component that makes a node visible (ADR-0021, section 2).

#include <cstdint>
#include <tuple>

#include "Geometry/DynamicBVH.h"
#include "Math/Matrix.h"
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
	/// A negative scale draws the mesh as in a mirror: a left wheel can be made from the right one.
	class MeshComponent final : public scene::Component {
	public:
		/// Added with it if the node has none.
		using Requires = std::tuple<scene::Transform>;

		/// Nothing to draw yet.
		MeshComponent() = default;
		/// Draws mesh with material.
		MeshComponent(MeshHandle mesh, MaterialHandle material) noexcept : _mesh(mesh), _material(material) {}

		/// @name What it draws
		/// @{

		/// The mesh, null if there is none.
		[[nodiscard]] MeshHandle mesh() const noexcept { return _mesh; }
		/// Another mesh, from the next frame drawn.
		void setMesh(MeshHandle mesh);
		/// The material, null if there is none.
		[[nodiscard]] MaterialHandle material() const noexcept { return _material; }
		/// Another material, from the next frame drawn. Only this object changes.
		void setMaterial(MaterialHandle material) noexcept;
		/// Whether it stops the lights that cast shadows; true by default. False for the glass of a bulb, whose light
		/// is inside. It still receives the shadows of the others.
		[[nodiscard]] bool castsShadows() const noexcept { return _castsShadows; }
		void setCastsShadows(bool castsShadows) noexcept { _castsShadows = castsShadows; }

		/// @}

		/// @name Component
		/// @{

		/// Makes itself known by the Renderer of the scene.
		void onEnable() override;
		/// The Renderer forgets it.
		void onDisable() override;
		/// Whether it casts shadows. Not its mesh and its material yet: they need a name that a file can keep.
		void describe(scene::Fields& fields) override;

		/// @}

	private:
		friend class Renderer;	// sets everything below _renderer

		MeshHandle _mesh;
		MaterialHandle _material;
		bool _castsShadows = true;
		Renderer* _renderer = nullptr;	// the one that knows it; null while disabled
		geometry::DynamicBVH::ProxyId _proxy = geometry::DynamicBVH::NULL_PROXY;	// its box in the tree of _renderer; none without a mesh
		std::uint32_t _draw = 0;	// its place in the draws of the last frame that drew it
		math::Mat4 _drawnWorld;				// its world matrix in that frame
		std::uint64_t _drawnFrame = 0;		// the number of that frame; 0: never drawn
		bool _missingLogged = false;	// its mesh or its material no longer exists, and the log says so
	};
}

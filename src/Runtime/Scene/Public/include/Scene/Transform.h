#pragma once

/// @file
/// Transform: position, rotation and scale of a node (ADR-0012, section 7).

#include "Math/Matrix.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "Scene/Component.h"

namespace lattice::scene {
	/// Position, rotation and scale of a node (ADR-0012, section 7). At most one per node; the node
	/// keeps a pointer to it (Node::transform()).
	///
	/// Local values are relative to the parent transform: the Transform of the DIRECT parent. When
	/// the direct parent has none, world = local: the chain stops there.
	///
	/// The world matrix is lazy: a change marks this transform and the ones below it dirty, and
	/// worldMatrix() recomputes only what is dirty, parents first.
	class Transform final : public Component {
	public:
		Transform() = default;
		/// Starts with these local values. The default constructor gives the identity.
		explicit Transform(const math::Vec3& position, const math::Quat& rotation = math::Quat::IDENTITY,
			const math::Vec3& scale = math::Vec3::UNIT_SCALE) noexcept
			: _position(position), _rotation(rotation), _scale(scale)
		{
		}

		/// @name Local values
		/// @{

		/// Local position, relative to the parent transform.
		[[nodiscard]] const math::Vec3& position() const noexcept { return _position; }
		/// Local rotation.
		[[nodiscard]] const math::Quat& rotation() const noexcept { return _rotation; }
		/// Local scale.
		[[nodiscard]] const math::Vec3& scale() const noexcept { return _scale; }
		/// Sets the local position; marks this transform and the ones below it dirty.
		void setPosition(const math::Vec3& position) noexcept;
		/// rotation must be a unit quaternion.
		void setRotation(const math::Quat& rotation) noexcept;
		/// Non-uniform allowed; under a rotation it shears the children (see worldRotation()).
		void setScale(const math::Vec3& scale) noexcept;

		/// translation * rotation * scale (column vectors, ADR-0007).
		[[nodiscard]] math::Mat4 localMatrix() const noexcept;

		/// @}

		/// @name World values
		/// @{

		/// parentWorld * local, recomputed only when dirty.
		[[nodiscard]] const math::Mat4& worldMatrix() const;
		/// The position in the world: the translation of worldMatrix().
		[[nodiscard]] math::Vec3 worldPosition() const;
		/// The product of the rotations along the chain. Exact unless a non-uniform scale above
		/// shears the world matrix: then an approximation, as Unity's lossyScale.
		[[nodiscard]] math::Quat worldRotation() const;
		/// Converted to local values through the parent's world transform.
		void setWorldPosition(const math::Vec3& position);
		/// Converted to a local rotation through the parent's world rotation.
		void setWorldRotation(const math::Quat& rotation);

		/// The world matrix must be recomputed. A new Transform is dirty.
		[[nodiscard]] bool isDirty() const noexcept { return _dirty; }

		/// @}

		/// @name Component
		/// @{

		/// Registers itself as node().transform() and links the children's chain to it.
		void onAttach() override;
		/// Unregisters itself; the children's chain now stops at this node.
		void onDestroy() override;

		/// @}

	private:
		friend class Node;	// setParent marks and, with keepWorldTransform, sets the local values
		friend class Scene;	// updateTransforms reads and clears _changed

		// The Transform of the direct parent, or nullptr.
		[[nodiscard]] const Transform* parentTransform() const noexcept;
		// Marks this transform and, unless it already was, every transform below it in the chain.
		void markDirty() noexcept;
		// Marks the transforms of the direct children (the next links of the chain).
		void markChildrenDirty() noexcept;
		// Sets the local values so that the world matrix becomes world (as close as a sheared
		// matrix allows: the position is exact).
		void setWorldMatrix(const math::Mat4& world);

		math::Vec3 _position{ 0.0f, 0.0f, 0.0f };
		math::Quat _rotation{};
		math::Vec3 _scale{ 1.0f, 1.0f, 1.0f };

		// The cache. Changed by worldMatrix(), which is const: reading does not change the value.
		mutable math::Mat4 _world{};
		mutable bool _dirty = true;
		// Moved since the last Scene::updateTransforms(). Set with _dirty, but only cleared by
		// updateTransforms: a lazy read in the middle of a frame does not hide the change.
		bool _changed = true;
	};
}

#include "Scene/Transform.h"

#include "LatticeAssert.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

namespace lattice::scene {
	using math::Mat3;
	using math::Mat4;
	using math::Quat;
	using math::Vec3;

	// ---- Local values --------------------------------------------------------------------------

	void Transform::setPosition(const Vec3& position) noexcept
	{
		_position = position;
		markDirty();
	}

	void Transform::setRotation(const Quat& rotation) noexcept
	{
		_rotation = rotation;
		markDirty();
	}

	void Transform::setScale(const Vec3& scale) noexcept
	{
		_scale = scale;
		markDirty();
	}

	Mat4 Transform::localMatrix() const noexcept
	{
		return Mat4::translation(_position) * Mat4(_rotation.toRotationMatrix()) * Mat4::scaling(_scale);
	}

	// ---- World values --------------------------------------------------------------------------

	const Mat4& Transform::worldMatrix() const
	{
		if (_dirty) {
			// The parent first (recursively): it cleans the dirty part of the chain above.
			const Transform* parent = parentTransform();
			_world = parent != nullptr ? parent->worldMatrix() * localMatrix() : localMatrix();
			_dirty = false;
		}
		return _world;
	}

	Vec3 Transform::worldPosition() const
	{
		return worldMatrix()[3].xyz();
	}

	Quat Transform::worldRotation() const
	{
		const Transform* parent = parentTransform();
		return parent != nullptr ? parent->worldRotation() * _rotation : _rotation;
	}

	void Transform::setWorldPosition(const Vec3& position)
	{
		const Transform* parent = parentTransform();
		setPosition(parent != nullptr ? parent->worldMatrix().inverse().transformPoint(position) : position);
	}

	void Transform::setWorldRotation(const Quat& rotation)
	{
		const Transform* parent = parentTransform();
		setRotation(parent != nullptr ? (parent->worldRotation().inverse() * rotation).normalisedCopy() : rotation);
	}

	void Transform::setWorldMatrix(const Mat4& world)
	{
		const Transform* parent = parentTransform();
		const Mat4 local = parent != nullptr ? parent->worldMatrix().inverse() * world : world;

		// local = T * R * S: the translation is the last column, the scale the length of the
		// other three, the rotation what is left once they are divided by it.
		Vec3 x = local[0].xyz();
		const Vec3 y = local[1].xyz();
		const Vec3 z = local[2].xyz();
		Vec3 scale(x.length(), y.length(), z.length());
		// A mirror (negative determinant) is not a rotation: it goes into the scale.
		if (x.crossProduct(y).dotProduct(z) < 0.0f) {
			scale.x = -scale.x;
			x = -x;
		}
		// Sheared (non-uniform scale under a rotation, above): the three axes are no longer
		// perpendicular. Gram-Schmidt gives the closest rotation that keeps the x axis: an
		// approximation, the documented limit of ADR-0012, section 7.
		const Vec3 axisX = x.safeNormalisedCopy(Vec3::UNIT_X);
		const Vec3 axisY = (y - axisX * axisX.dotProduct(y)).safeNormalisedCopy(Vec3::UNIT_Y);
		const Vec3 axisZ = axisX.crossProduct(axisY);
		const Mat3 rotation = Mat3::fromColumns(axisX, axisY, axisZ);

		_position = local[3].xyz();
		_rotation = Quat::fromRotationMatrix(rotation).normalisedCopy();
		_scale = scale;
		markDirty();
	}

	// ---- Interpolation -------------------------------------------------------------------------

	void Transform::setInterpolated(bool interpolated) noexcept
	{
		if (interpolated == _interpolated)
			return;
		_interpolated = interpolated;
		_hasPrevious = false;
	}

	bool Transform::isInterpolatedInHierarchy() const noexcept
	{
		for (const Transform* transform = this; transform != nullptr; transform = transform->parentTransform())
			if (transform->_interpolated)
				return true;
		return false;
	}

	void Transform::savePrevious() noexcept
	{
		_previousPosition = _position;
		_previousRotation = _rotation;
		_previousScale = _scale;
		_hasPrevious = true;
	}

	Mat4 Transform::renderMatrix(float alpha) const
	{
		if (!isInterpolatedInHierarchy())
			return worldMatrix();

		// The values are blended, not the matrices: an object that turns keeps its size.
		Mat4 local;
		if (isBetweenSteps())
			local = Mat4::translation(_previousPosition + (_position - _previousPosition) * alpha)
				* Mat4(Quat::slerp(_previousRotation, _rotation, alpha).toRotationMatrix())
				* Mat4::scaling(_previousScale + (_scale - _previousScale) * alpha);
		else
			local = localMatrix();
		const Transform* parent = parentTransform();
		return parent != nullptr ? parent->renderMatrix(alpha) * local : local;
	}

	Quat Transform::renderRotation(float alpha) const
	{
		const Quat local = isBetweenSteps() ? Quat::slerp(_previousRotation, _rotation, alpha) : _rotation;
		const Transform* parent = parentTransform();
		return parent != nullptr ? parent->renderRotation(alpha) * local : local;
	}

	// ---- Chain and dirty flags -----------------------------------------------------------------

	const Transform* Transform::parentTransform() const noexcept
	{
		const Node* parent = node().parent();
		return parent != nullptr ? parent->transform() : nullptr;
	}

	void Transform::markDirty() noexcept
	{
		// Already dirty: everything below is too (a read cleans the parents first).
		if (_dirty)
			return;
		_dirty = true;
		_changed = true;
		markChildrenDirty();
	}

	void Transform::markChildrenDirty() noexcept
	{
		Node& self = node();
		for (const NodeHandle handle : self.children()) {
			// nullptr while a destroyed subtree is flushed: the children go first.
			Node* child = self.scene().get(handle);
			if (child != nullptr && child->_transform != nullptr)
				child->_transform->markDirty();
			// A child without Transform ends the chain: its own children do not depend on us.
		}
	}

	// ---- Component -----------------------------------------------------------------------------

	void Transform::onAttach()
	{
		Node& self = node();
		LATTICE_ASSERT(self._transform == nullptr, Core, "A node has at most one Transform");
		self._transform = this;
		// Dirty since its creation: the children are marked explicitly, their chain now goes
		// through this transform.
		markChildrenDirty();
	}

	void Transform::onDestroy()
	{
		Node& self = node();
		if (self._transform == this)
			self._transform = nullptr;
		markChildrenDirty();
	}

	void Transform::describe(Fields& fields)
	{
		fields.add("position", position(), [this](const Vec3& value) { setPosition(value); });
		fields.add("rotation", rotation(), [this](const Quat& value) { setRotation(value); });
		fields.add("scale", scale(), [this](const Vec3& value) { setScale(value); });
		fields.add("interpolated", isInterpolated(), [this](bool value) { setInterpolated(value); });
	}
}

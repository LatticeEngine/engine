#include "Scene/Node.h"

#include <algorithm>

#include "LatticeAssert.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

namespace lattice::scene {
	Node::Node(Scene& scene, NodeHandle handle, std::string name, NodeHandle parent)
		: _scene(&scene), _handle(handle), _name(std::move(name)), _parent(parent)
	{
	}

	// Only the root has no parent.
	bool Node::isRoot() const noexcept
	{
		return _parent == NodeHandle{};
	}

	// ---- Hierarchy ---------------------------------------------------------------------------

	Node* Node::parent() noexcept
	{
		return _scene->get(_parent);	// nullptr for the null handle of the root
	}

	const Node* Node::parent() const noexcept
	{
		return _scene->get(_parent);
	}

	Node& Node::child(std::size_t i)
	{
		LATTICE_ASSERT(i < _children.size(), Core, "Node::child: index out of range");
		return *_scene->get(_children[i]);
	}

	const Node& Node::child(std::size_t i) const
	{
		LATTICE_ASSERT(i < _children.size(), Core, "Node::child: index out of range");
		return *_scene->get(_children[i]);
	}

	Node* Node::findChild(std::string_view name)
	{
		for (const NodeHandle handle : _children) {
			Node* node = _scene->get(handle);
			if (node->_name == name)
				return node;
		}
		return nullptr;
	}

	const Node* Node::findChild(std::string_view name) const
	{
		for (const NodeHandle handle : _children) {
			const Node* node = _scene->get(handle);
			if (node->_name == name)
				return node;
		}
		return nullptr;
	}

	bool Node::isDescendantOf(const Node& other) const noexcept
	{
		for (const Node* ancestor = parent(); ancestor != nullptr; ancestor = ancestor->parent())
			if (ancestor == &other)
				return true;
		return false;
	}

	void Node::setParent(Node& newParent, bool keepWorldTransform)
	{
		LATTICE_ASSERT(!isRoot(), Core, "The root cannot be moved");
		LATTICE_ASSERT(&newParent.scene() == _scene, Core, "setParent: the new parent belongs to another scene");
		LATTICE_ASSERT(&newParent != this && !newParent.isDescendantOf(*this), Core,
			"setParent: a node cannot become a child of itself or of its descendants");
		if (newParent._handle == _parent)
			return;

		const bool wasActive = isActiveInHierarchy();
		// Read before the move: the world matrix under the old parent.
		const bool keepWorld = keepWorldTransform && _transform != nullptr;
		const math::Mat4 world = keepWorld ? _transform->worldMatrix() : math::Mat4{};

		// Out of the old parent's children (keeping their order), at the end of the new one's.
		std::vector<NodeHandle>& siblings = parent()->_children;
		siblings.erase(std::find(siblings.begin(), siblings.end(), _handle));
		newParent._children.push_back(_handle);
		_parent = newParent._handle;

		// A new chain above: the moved transform and the ones below it are dirty. Without a
		// Transform, the chain of the children stops at this node: nothing changes for them.
		if (keepWorld)
			_transform->setWorldMatrix(world);
		else if (_transform != nullptr)
			_transform->markDirty();

		// Its previous local values were those of the old parent.
		if (_transform != nullptr)
			_transform->resetInterpolation();

		// Under a parent with another state: the subtree changes state too.
		if (isActiveInHierarchy() != wasActive)
			notifyActiveChanged(!wasActive);
	}

	std::size_t Node::siblingIndex() const noexcept
	{
		if (isRoot())
			return 0;
		const std::vector<NodeHandle>& siblings = parent()->_children;
		return static_cast<std::size_t>(std::find(siblings.begin(), siblings.end(), _handle) - siblings.begin());
	}

	void Node::setSiblingIndex(std::size_t index)
	{
		if (isRoot())
			return;
		std::vector<NodeHandle>& siblings = parent()->_children;
		siblings.erase(std::find(siblings.begin(), siblings.end(), _handle));
		index = std::min(index, siblings.size());
		siblings.insert(siblings.begin() + static_cast<std::ptrdiff_t>(index), _handle);
	}

	// ---- Active state ------------------------------------------------------------------------

	void Node::setActive(bool active)
	{
		if (active == _activeSelf)
			return;
		const bool wasActive = isActiveInHierarchy();
		_activeSelf = active;
		// Under an inactive parent, the flag changes but the state in the hierarchy does not.
		if (isActiveInHierarchy() != wasActive)
			notifyActiveChanged(!wasActive);
	}

	// Walks up the parents.
	bool Node::isActiveInHierarchy() const noexcept
	{
		for (const Node* node = this; node != nullptr; node = node->parent())
			if (!node->_activeSelf)
				return false;
		return true;
	}

	void Node::notifyActiveChanged(bool active)
	{
		// Depth first, parents before children: children pushed in reverse, so the first one is
		// visited first.
		std::vector<Node*> stack{ this };
		while (!stack.empty()) {
			Node* node = stack.back();
			stack.pop_back();

			// By index, up to the count at the start: a callback may add components, which then
			// get their own onEnable from addComponent.
			const std::size_t count = node->_components.size();
			for (std::size_t i = 0; i < count && i < node->_components.size(); ++i) {
				Component& component = *node->_components[i];
				if (active)
					component.onEnable();
				else
					component.onDisable();
			}

			for (auto it = node->_children.rbegin(); it != node->_children.rend(); ++it) {
				Node* child = _scene->get(*it);
				if (child->_activeSelf)	// otherwise inactive before and after: nothing changes
					stack.push_back(child);
			}
		}
	}

	// ---- Components --------------------------------------------------------------------------

	void Node::removeComponent(Component& component)
	{
		LATTICE_ASSERT(component._node == this, Core, "removeComponent: the component belongs to another node");
		if (component._pendingDestroy)
			return;	// already removed, alone or with its node

#ifdef LATTICE_DEBUG
		// ADR-0012, section 6: a component another one requires cannot go. It can if another
		// component of the same type stays, or if the one that requires it goes too.
		for (const std::unique_ptr<Component>& other : _components) {
			if (other.get() == &component || other->_pendingDestroy)
				continue;
			for (bool (*isRequired)(const Component&) : other->_requires) {
				if (!isRequired(component))
					continue;
				bool replaced = false;
				for (const std::unique_ptr<Component>& candidate : _components)
					if (candidate.get() != &component && !candidate->_pendingDestroy && isRequired(*candidate))
						replaced = true;
				LATTICE_ASSERT(replaced, Core, "removeComponent: another component of the node requires this one");
			}
		}
#endif

		component._pendingDestroy = true;
		_scene->_pendingComponents.push_back({ _handle, &component });
	}
}

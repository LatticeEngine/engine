#include "Scene/Scene.h"

#include <algorithm>
#include <utility>

#include "LatticeAssert.h"
#include "Logging/Logger.h"
#include "Scene/Transform.h"

namespace lattice::scene {
	Scene::Scene()
	{
		_root = allocateNode("Root", NodeHandle{}).handle();
	}

	Scene::~Scene()
	{
		// Every node but the root, through the same path as a flush. A loop: a callback may still
		// create or destroy nodes.
		Node& rootNode = root();
		flushDestroyed();
		while (!rootNode._children.empty()) {
			const std::vector<NodeHandle> children = rootNode._children;
			for (const NodeHandle child : children)
				destroy(*get(child));
			flushDestroyed();
		}
		destroyComponents(rootNode);
	}

	// ---- Root ----------------------------------------------------------------------------------

	Node& Scene::root()
	{
		return *get(_root);
	}

	const Node& Scene::root() const
	{
		return *get(_root);
	}

	// ---- Creation ------------------------------------------------------------------------------

	Node& Scene::createNode(std::string name)
	{
		return createNode(std::move(name), root());
	}

	Node& Scene::createNode(std::string name, Node& parent)
	{
		LATTICE_ASSERT(&parent.scene() == this, Core, "createNode: the parent belongs to another scene");
		LATTICE_ASSERT(!parent.isPendingDestroy(), Core, "createNode: the parent is pending destroy");
		// Nodes never move in memory, so parent stays valid while _slots grows.
		Node& node = allocateNode(std::move(name), parent.handle());
		parent._children.push_back(node.handle());
		return node;
	}

	Node& Scene::allocateNode(std::string name, NodeHandle parent)
	{
		std::uint32_t index;
		if (!_freeSlots.empty()) {
			index = _freeSlots.back();
			_freeSlots.pop_back();
		}
		else {
			index = static_cast<std::uint32_t>(_slots.size());
			_slots.emplace_back();
		}

		Slot& slot = _slots[index];
		const NodeHandle handle{ index, slot.generation };
		// new, not make_unique: the constructor is private and only Scene is a friend.
		slot.node.reset(new Node(*this, handle, std::move(name), parent));
		++_nodeCount;
		return *slot.node;
	}

	// ---- Handles -------------------------------------------------------------------------------

	bool Scene::isValid(NodeHandle handle) const noexcept
	{
		if (handle.generation == 0 || handle.index >= _slots.size())
			return false;
		const Slot& slot = _slots[handle.index];
		return slot.node != nullptr && slot.generation == handle.generation;
	}

	Node* Scene::get(NodeHandle handle) noexcept
	{
		return isValid(handle) ? _slots[handle.index].node.get() : nullptr;
	}

	Node* Scene::findById(std::uint64_t id) noexcept
	{
		if (id == 0)
			return nullptr;
		for (const Slot& slot : _slots)
			if (slot.node != nullptr && slot.node->id() == id && !slot.node->isPendingDestroy())
				return slot.node.get();
		return nullptr;
	}

	const Node* Scene::get(NodeHandle handle) const noexcept
	{
		return isValid(handle) ? _slots[handle.index].node.get() : nullptr;
	}

	// ---- Destruction ---------------------------------------------------------------------------

	void Scene::destroy(Node& node)
	{
		LATTICE_ASSERT(&node.scene() == this, Core, "destroy: the node belongs to another scene");
		LATTICE_ASSERT(!node.isRoot(), Core, "The root cannot be destroyed");
		if (node._pendingDestroy)
			return;	// already marked, alone or with an ancestor

		// Mark the whole subtree. Only its top goes in the list: the flush takes the rest.
		std::vector<Node*> stack{ &node };
		while (!stack.empty()) {
			Node* current = stack.back();
			stack.pop_back();
			current->_pendingDestroy = true;
			for (const std::unique_ptr<Component>& component : current->_components)
				component->_pendingDestroy = true;
			for (const NodeHandle child : current->_children)
				stack.push_back(get(child));
		}
		_pendingDestroy.push_back(node.handle());
	}

	void Scene::destroyComponent(Node& node, Component& component, bool active)
	{
		if (active)
			component.onDisable();
		component.onDestroy();
		// Found again after the callbacks: they may have added components.
		std::vector<std::unique_ptr<Component>>& components = node._components;
		components.erase(std::find_if(components.begin(), components.end(),
			[&](const std::unique_ptr<Component>& c) { return c.get() == &component; }));
	}

	void Scene::destroyComponents(Node& node)
	{
		const bool active = node.isActiveInHierarchy();
		while (!node._components.empty())
			destroyComponent(node, *node._components.back(), active);
	}

	void Scene::flushDestroyed()
	{
		// Taken out first: the lists are not read while they change. What the callbacks remove
		// or destroy waits for the next flush.
		std::vector<PendingComponent> removed;
		removed.swap(_pendingComponents);
		std::vector<NodeHandle> tops;
		tops.swap(_pendingDestroy);

		// Components removed alone, first: their node still exists, even when it is about to go.
		for (const PendingComponent& pending : removed) {
			Node* node = get(pending.node);
			if (node != nullptr)
				destroyComponent(*node, *pending.component, node->isActiveInHierarchy());
		}

		for (const NodeHandle top : tops) {
			// A node marked first, then an ancestor: the ancestor's subtree was flushed already
			// if it came earlier in the list; otherwise the child is detached here first.
			Node* node = get(top);
			if (node == nullptr)
				continue;

			// Out of its parent's children, keeping the order of the others.
			std::vector<NodeHandle>& siblings = node->parent()->_children;
			siblings.erase(std::find(siblings.begin(), siblings.end(), top));

			// The subtree in depth-first order (parents before children), freed in reverse.
			std::vector<NodeHandle> subtree{ top };
			for (std::size_t i = 0; i < subtree.size(); ++i)
				for (const NodeHandle child : get(subtree[i])->_children)
					subtree.push_back(child);

			for (auto it = subtree.rbegin(); it != subtree.rend(); ++it) {
				Slot& slot = _slots[it->index];
				// Still linked to its parent: isActiveInHierarchy() is the state it had.
				destroyComponents(*slot.node);
				slot.node.reset();
				// A new generation: every handle to this slot is now invalid. 0 is skipped, it
				// is the null handle.
				if (++slot.generation == 0)
					slot.generation = 1;
				_freeSlots.push_back(it->index);
				--_nodeCount;
			}
		}
	}

	// ---- The frame -----------------------------------------------------------------------------

	void Scene::update(float deltaTime)
	{
		runFrame(Pass::Update, deltaTime);
	}

	void Scene::fixedUpdate(float fixedDeltaTime)
	{
		// Where the interpolated objects are, before anything moves them (ADR-0021, section 11). Inactive
		// nodes included: they then do not slide when they come back.
		collectNodes(_passNodes, false);
		for (Node* node : _passNodes)
			if (node->_transform != nullptr && node->_transform->_interpolated)
				node->_transform->savePrevious();
		_passNodes.clear();

		runFrame(Pass::FixedUpdate, fixedDeltaTime);
	}

	void Scene::runFrame(Pass pass, float deltaTime)
	{
		// Each pass works on a list taken at its start: what callbacks add, create or activate is
		// not in it, and waits for the next pass. The state is checked again when each one's turn
		// comes: a component removed, or a node destroyed or deactivated, by an earlier one is
		// skipped.

		// 1. Start: the components that have not started yet.
		collectComponents(false);
		for (Component* component : _passComponents) {
			if (component->_pendingDestroy || !component->node().isActiveInHierarchy())
				continue;	// stays not started: it starts when it is active again
			component->_started = true;
			component->onStart();
		}

		// 2. The pass, on the started components only: those added during step 1 wait.
		collectComponents(true);
		for (Component* component : _passComponents) {
			if (component->_pendingDestroy || !component->node().isActiveInHierarchy())
				continue;
			if (pass == Pass::Update)
				component->update(deltaTime);
			else
				component->fixedUpdate(deltaTime);
		}
		_passComponents.clear();

		// 3. What moved, then 4. what was destroyed.
		updateTransforms();
		flushDestroyed();
	}

	void Scene::collectNodes(std::vector<Node*>& out, bool activeOnly)
	{
		out.clear();
		std::vector<Node*> stack{ &root() };
		while (!stack.empty()) {
			Node* node = stack.back();
			stack.pop_back();
			if (node->_pendingDestroy || (activeOnly && !node->_activeSelf))
				continue;	// its subtree with it
			out.push_back(node);
			// In reverse, so that the first child is visited first.
			for (auto it = node->_children.rbegin(); it != node->_children.rend(); ++it)
				stack.push_back(get(*it));
		}
	}

	void Scene::collectComponents(bool started)
	{
		collectNodes(_passNodes, true);
		_passComponents.clear();
		for (Node* node : _passNodes)
			for (const std::unique_ptr<Component>& component : node->_components)
				if (component->_started == started && !component->_pendingDestroy)
					_passComponents.push_back(component.get());
		_passNodes.clear();
	}

	void Scene::updateTransforms()
	{
		// Every node, inactive ones included (ADR-0012, section 8). Top down: a parent is
		// recomputed before its children, which then only multiply.
		_changedTransforms.clear();
		collectNodes(_passNodes, false);
		for (Node* node : _passNodes) {
			Transform* transform = node->_transform;
			if (transform == nullptr || !transform->_changed)
				continue;
			(void)transform->worldMatrix();
			transform->_changed = false;
			if (!transform->_pendingDestroy)	// the flush would leave the list pointing to it
				_changedTransforms.push_back(transform);
		}
		_passNodes.clear();
	}

	// ---- Systems -------------------------------------------------------------------------------

	void Scene::registerSystem(std::type_index type, void* system)
	{
		if (findSystem(type) != nullptr) {
			LATTICE_LOG_ERROR(Core, "addSystem: the scene already has a system of type {}, the first one stays", type.name());
			return;
		}
		_systems.push_back(System{ type, system });
	}

	void* Scene::findSystem(std::type_index type) const noexcept
	{
		for (const System& system : _systems)
			if (system.type == type)
				return system.pointer;
		return nullptr;
	}

	// ---- Inspection ----------------------------------------------------------------------------

	bool Scene::validate() const
	{
		// The root.
		const Node* root = get(_root);
		if (root == nullptr || !root->isRoot() || root->_pendingDestroy)
			return false;

		// Every node reachable from the root, with consistent links. Counting the visits also
		// catches a cycle.
		std::size_t reached = 0;
		std::vector<const Node*> stack{ root };
		while (!stack.empty()) {
			const Node* node = stack.back();
			stack.pop_back();
			if (++reached > _nodeCount)
				return false;
			if (get(node->_handle) != node || &node->scene() != this)
				return false;

			for (const NodeHandle childHandle : node->_children) {
				const Node* child = get(childHandle);
				if (child == nullptr || child->_parent != node->_handle)
					return false;
				// A node pending destroy takes its subtree with it.
				if (node->_pendingDestroy && !child->_pendingDestroy)
					return false;
				stack.push_back(child);
			}
		}
		if (reached != _nodeCount)
			return false;	// a live node that the root does not reach

		// Slots: occupied ones are the nodes, free ones are listed once, generations are never 0.
		std::size_t occupied = 0;
		for (const Slot& slot : _slots) {
			if (slot.generation == 0)
				return false;
			if (slot.node != nullptr)
				++occupied;
		}
		if (occupied != _nodeCount || occupied + _freeSlots.size() != _slots.size())
			return false;
		for (const std::uint32_t index : _freeSlots)
			if (index >= _slots.size() || _slots[index].node != nullptr)
				return false;

		// Every node in the destroy list is pending.
		for (const NodeHandle handle : _pendingDestroy) {
			const Node* node = get(handle);
			if (node == nullptr || !node->_pendingDestroy)
				return false;
		}

		// Every removed component is pending and still on its node.
		for (const PendingComponent& pending : _pendingComponents) {
			const Node* node = get(pending.node);
			if (node == nullptr || !pending.component->_pendingDestroy || pending.component->_node != node)
				return false;
			if (std::none_of(node->_components.begin(), node->_components.end(),
					[&](const std::unique_ptr<Component>& c) { return c.get() == pending.component; }))
				return false;
		}
		return true;
	}
}

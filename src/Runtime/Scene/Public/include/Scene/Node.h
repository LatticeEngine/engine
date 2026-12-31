#pragma once

/// @file
/// Node: a node of the scene graph (ADR-0012).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "Scene/Component.h"
#include "Scene/NodeHandle.h"

namespace lattice::scene {
	class Scene;
	class Transform;

	/// A node of the scene graph (ADR-0012): a place in the hierarchy, a name, an active flag and
	/// its components. Behaviour comes from components, the position from an optional Transform.
	///
	/// Nodes are created, owned and destroyed by their Scene only. A Node& stays valid until the
	/// node is flushed; to keep a reference across frames, keep its handle().
	class Node {
	public:
		Node(const Node&) = delete;
		Node& operator=(const Node&) = delete;

		/// @name Identity
		/// @{

		/// A safe reference to this node, valid across frames.
		[[nodiscard]] NodeHandle handle() const noexcept { return _handle; }
		/// The scene that owns this node.
		[[nodiscard]] Scene& scene() noexcept { return *_scene; }
		/// @overload
		[[nodiscard]] const Scene& scene() const noexcept { return *_scene; }
		/// The name given at creation; not unique.
		[[nodiscard]] const std::string& name() const noexcept { return _name; }
		/// Renames the node.
		void setName(std::string name) { _name = std::move(name); }
		/// Its number in the scene file, which never changes, unlike its handle (ADR-0029, section 5). 0 while it has none: a node
		/// receives one when its scene is saved. The root keeps 0.
		[[nodiscard]] std::uint64_t id() const noexcept { return _id; }
		/// For what loads and saves scenes. Two nodes of a scene must not have the same.
		void setId(std::uint64_t id) noexcept { _id = id; }
		/// The root has no parent and cannot be destroyed or moved.
		[[nodiscard]] bool isRoot() const noexcept;

		/// @}

		/// @name Hierarchy
		/// @{

		/// nullptr for the root.
		[[nodiscard]] Node* parent() noexcept;
		/// @overload
		[[nodiscard]] const Node* parent() const noexcept;
		/// Number of direct children.
		[[nodiscard]] std::size_t childCount() const noexcept { return _children.size(); }
		/// Children in order: creation order, a node moved here goes at the end.
		[[nodiscard]] Node& child(std::size_t i);
		/// @overload
		[[nodiscard]] const Node& child(std::size_t i) const;
		/// Handles of the direct children, in order.
		[[nodiscard]] const std::vector<NodeHandle>& children() const noexcept { return _children; }
		/// The first direct child with that name, or nullptr.
		[[nodiscard]] Node* findChild(std::string_view name);
		/// @overload
		[[nodiscard]] const Node* findChild(std::string_view name) const;
		/// True when other is the parent, grandparent... of this node. A node is not its own descendant.
		[[nodiscard]] bool isDescendantOf(const Node& other) const noexcept;
		/// Appended at the end of newParent's children; nothing happens when newParent is already
		/// the parent. Moving the root or creating a cycle is an assert.
		/// keepWorldTransform: the node stays where it is in the world, its local values are
		/// recomputed. Otherwise its local values are kept and it moves with its new parent.
		void setParent(Node& newParent, bool keepWorldTransform = true);
		/// Its place among the children of its parent, from 0. 0 for the root.
		[[nodiscard]] std::size_t siblingIndex() const noexcept;
		/// Moves it among them: the ones after it follow. Past the end is the last place. Nothing happens to the root.
		void setSiblingIndex(std::size_t index);

		/// @}

		/// @name Transform
		/// @{

		/// The node's Transform, or nullptr (ADR-0012, section 7). Include "Scene/Transform.h" to use it.
		[[nodiscard]] Transform* transform() noexcept { return _transform; }
		/// @overload
		[[nodiscard]] const Transform* transform() const noexcept { return _transform; }

		/// @}

		/// @name Lifetime
		/// @{

		/// Marked by Scene::destroy, removed by Scene::flushDestroyed.
		[[nodiscard]] bool isPendingDestroy() const noexcept { return _pendingDestroy; }

		/// @}

		/// @name Active state
		/// @{

		/// Components of the nodes whose state in the hierarchy changes receive onEnable / onDisable.
		void setActive(bool active);
		/// The node's own flag.
		[[nodiscard]] bool activeSelf() const noexcept { return _activeSelf; }
		/// Its own flag and every ancestor's.
		[[nodiscard]] bool isActiveInHierarchy() const noexcept;

		/// @}

		/// @name Components
		/// @{

		/// Number of components on the node.
		[[nodiscard]] std::size_t componentCount() const noexcept { return _components.size(); }

		/// Constructs a T (deriving from Component) with args, after adding the components T
		/// requires (T::Requires, a std::tuple) that the node does not have yet. Calls onAttach(),
		/// then onEnable() if the node is active in the hierarchy.
		template<typename T, typename... Args>
		T& addComponent(Args&&... args);

		/// The first component that is a T (or derives from T), or nullptr.
		template<typename T>
		[[nodiscard]] T* getComponent();
		/// @overload
		template<typename T>
		[[nodiscard]] const T* getComponent() const;

		/// Every component that is a T (or derives from T), in the order they were added.
		template<typename T>
		[[nodiscard]] std::vector<T*> getComponents();

		/// Deferred: the component stays on the node, marked, until Scene::flushDestroyed().
		void removeComponent(Component& component);

		/// @}

	private:
		friend class Scene;
		friend class Transform;	// registers itself in _transform, walks _children

		// Only the Scene creates nodes: std::unique_ptr<Node>(new Node(...)).
		Node(Scene& scene, NodeHandle handle, std::string name, NodeHandle parent);

		Scene* _scene = nullptr;
		NodeHandle _handle{};
		std::uint64_t _id = 0;
		std::string _name;
		NodeHandle _parent{};					// null for the root
		std::vector<NodeHandle> _children;		// owned by the Scene, referred to by handle
		bool _activeSelf = true;
		bool _pendingDestroy = false;
		// Owned here; each one is its own allocation, so a T& stays valid when more are added.
		std::vector<std::unique_ptr<Component>> _components;
		Transform* _transform = nullptr;	// one of _components, or nullptr

		// Adds each type of a T::Requires tuple, in order, when the node does not have one yet.
		// The pointer parameter only carries the types: called with a null pointer.
		template<typename... Required>
		void addRequired(std::tuple<Required...>*);
		template<typename R>
		void addIfMissing();
		// Fills component._requires with one test per type of the tuple.
		template<typename... Required>
		static void recordRequires(Component& component, std::tuple<Required...>*);
		template<typename R>
		static bool isA(const Component& component) noexcept;

		// This node just became active (or inactive) in the hierarchy: onEnable (or onDisable) on
		// its components and on its subtree, parents first, skipping the children inactive by
		// themselves (their state does not change).
		void notifyActiveChanged(bool active);
	};

	// ---- Component templates --------------------------------------------------------------------

	template<typename T, typename... Args>
	T& Node::addComponent(Args&&... args)
	{
		static_assert(std::is_base_of_v<Component, T>, "addComponent: T must derive from lattice::scene::Component");

		// Required components first. Recursive by construction: adding a required type goes
		// through addComponent, which adds what that type requires.
		if constexpr (requires { typename T::Requires; })
			addRequired(static_cast<typename T::Requires*>(nullptr));

		std::unique_ptr<T> component = std::make_unique<T>(std::forward<Args>(args)...);
		// Kept before the move: once moved into the vector, the unique_ptr is empty.
		T& result = *component;
		static_cast<Component&>(result)._node = this;
		if constexpr (requires { typename T::Requires; })
			recordRequires(result, static_cast<typename T::Requires*>(nullptr));
		_components.push_back(std::move(component));

		result.onAttach();
		if (isActiveInHierarchy())
			result.onEnable();
		return result;
	}

	template<typename T>
	T* Node::getComponent()
	{
		for (const std::unique_ptr<Component>& component : _components)
			if (T* found = dynamic_cast<T*>(component.get()))
				return found;
		return nullptr;
	}

	template<typename T>
	const T* Node::getComponent() const
	{
		for (const std::unique_ptr<Component>& component : _components)
			if (const T* found = dynamic_cast<const T*>(component.get()))
				return found;
		return nullptr;
	}

	template<typename T>
	std::vector<T*> Node::getComponents()
	{
		std::vector<T*> found;
		for (const std::unique_ptr<Component>& component : _components)
			if (T* match = dynamic_cast<T*>(component.get()))
				found.push_back(match);
		return found;
	}

	template<typename... Required>
	void Node::addRequired(std::tuple<Required...>*)
	{
		(addIfMissing<Required>(), ...);	// left to right: the order of the tuple
	}

	template<typename R>
	void Node::addIfMissing()
	{
		if (getComponent<R>() == nullptr)
			addComponent<R>();
	}

	template<typename... Required>
	void Node::recordRequires(Component& component, std::tuple<Required...>*)
	{
		(component._requires.push_back(&isA<Required>), ...);
	}

	template<typename R>
	bool Node::isA(const Component& component) noexcept
	{
		return dynamic_cast<const R*>(&component) != nullptr;
	}
}

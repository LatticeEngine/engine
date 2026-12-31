#pragma once

/// @file
/// Scene: owns the nodes, runs the frame (ADR-0012) and gives access to the systems (ADR-0021).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <typeindex>
#include <typeinfo>
#include <vector>

#include "Scene/Node.h"
#include "Scene/NodeHandle.h"

namespace lattice::scene {
	/// Owns a tree of nodes (ADR-0012). There is always a root, created with the scene, which
	/// cannot be destroyed; every other node has a parent.
	///
	/// Nodes live in slots: each slot owns its node through a unique_ptr, so a Node& stays valid
	/// while the scene grows. A slot freed by flushDestroyed() gets a new generation, so the old
	/// handles to it become invalid, and it is reused by the next createNode().
	class Scene {
	public:
		Scene();
		/// Destroys every node as a flush would (children first, onDisable / onDestroy on every
		/// component), pending removals and destructions first.
		~Scene();
		Scene(const Scene&) = delete;
		Scene& operator=(const Scene&) = delete;

		/// @name Root
		/// @{

		/// The root node, created with the scene.
		[[nodiscard]] Node& root();
		/// @overload
		[[nodiscard]] const Node& root() const;

		/// @}

		/// @name Creation
		/// @{

		/// A new child of the root, or of parent, added after its existing children.
		/// The parent must not be pending destroy.
		Node& createNode(std::string name);
		/// @overload
		Node& createNode(std::string name, Node& parent);

		/// @}

		/// @name Handles
		/// @{

		/// True when the handle designates a node that exists (pending destroy included).
		[[nodiscard]] bool isValid(NodeHandle handle) const noexcept;
		/// The node, or nullptr when the handle is invalid.
		[[nodiscard]] Node* get(NodeHandle handle) noexcept;
		/// @overload
		[[nodiscard]] const Node* get(NodeHandle handle) const noexcept;
		/// The node with this Node::id(), or nullptr. Looks at all of them: not for each frame. 0 gives nullptr.
		[[nodiscard]] Node* findById(std::uint64_t id) noexcept;

		/// @}

		/// @name Destruction (deferred)
		/// @{

		/// Marks the node and its whole subtree. Destroying the root is an assert; destroying a
		/// node twice before the flush does nothing more.
		void destroy(Node& node);
		/// Removes the components given to Node::removeComponent, then every marked node, children
		/// before parents, and frees their slots. Each component that goes receives onDisable (if
		/// its node is active in the hierarchy), then onDestroy, then is deleted.
		void flushDestroyed();

		/// @}

		/// @name The frame (ADR-0012, section 9)
		/// @{

		/// onStart on the components not started yet, update(deltaTime) on the started ones, then
		/// updateTransforms() and flushDestroyed(). Depth first, parents before children,
		/// components in the order they were added; only nodes active in the hierarchy. What is
		/// added, created or activated during a pass waits for the next one.
		void update(float deltaTime);
		/// The same with fixedUpdate(fixedDeltaTime), after keeping the place of the interpolated
		/// transforms (Transform::setInterpolated). The main loop decides how often to call it.
		void fixedUpdate(float fixedDeltaTime);

		/// Recomputes every dirty world matrix, top down, and lists the transforms that moved since
		/// the previous call (parents before children), pending destroy excluded.
		void updateTransforms();
		/// Valid until the next updateTransforms().
		[[nodiscard]] const std::vector<Transform*>& changedTransforms() const noexcept { return _changedTransforms; }

		/// @}

		/// @name Systems (ADR-0021, section 3)
		/// @{

		/// Gives the components access to a system (renderer, physics...) that this module does not
		/// know. The scene does not own it: it must outlive the scene, whose components may still
		/// use it in onDisable and onDestroy.
		///
		/// One system per type: a second one logs an error, in category Core, and the first stays.
		/// The type is T exactly. To register an object under its base class, write
		/// addSystem<Base>(object); system<Base>() then finds it, system<Derived>() does not.
		template<typename T>
		void addSystem(T& system)
		{
			static_assert(!std::is_const_v<T>, "addSystem: components need a system they can modify");
			registerSystem(typeid(T), &system);
		}

		/// The system added with the type T, or nullptr. From a component:
		/// node().scene().system<Renderer>(). It searches a short list: keep the pointer rather than
		/// asking again every frame.
		template<typename T>
		[[nodiscard]] T* system() const noexcept
		{
			return static_cast<T*>(findSystem(typeid(T)));
		}

		/// @}

		/// @name Inspection
		/// @{

		/// Nodes that exist: the root and nodes pending destroy included.
		[[nodiscard]] std::size_t nodeCount() const noexcept { return _nodeCount; }
		/// Checks the structure (parents and children agree, no cycle, every node reachable from
		/// the root). Returns false on the first failure, for tests.
		[[nodiscard]] bool validate() const;

		/// @}

	private:
		friend class Node;	// Node::removeComponent adds to _pendingComponents

		struct Slot {
			std::unique_ptr<Node> node;		// empty when the slot is free
			std::uint32_t generation = 1;	// 0 is the null handle (NodeHandle.h)
		};

		// Takes a free slot (or a new one), builds the node in it and returns it. Does not link it
		// to its parent: the root has none, createNode adds the child to its parent.
		Node& allocateNode(std::string name, NodeHandle parent);
		// onDisable (if active), onDestroy, delete: one component of node, or all of them, last
		// added first.
		static void destroyComponent(Node& node, Component& component, bool active);
		static void destroyComponents(Node& node);

		enum class Pass { Update, FixedUpdate };
		// Start pass, then the pass itself, then updateTransforms and the flush.
		void runFrame(Pass pass, float deltaTime);
		// Every node not pending destroy, depth first, parents before children, in out (cleared
		// first). activeOnly skips the subtrees of inactive nodes.
		void collectNodes(std::vector<Node*>& out, bool activeOnly);
		// The components of the active nodes, not pending destroy, that have (or have not)
		// started, in update order, in _passComponents.
		void collectComponents(bool started);

		// What addSystem and system do, without the type.
		void registerSystem(std::type_index type, void* system);
		[[nodiscard]] void* findSystem(std::type_index type) const noexcept;

		struct System {
			std::type_index type;
			void* pointer;		// to an object of exactly this type; not owned
		};

		struct PendingComponent {
			NodeHandle node;
			Component* component;
		};

		std::vector<System> _systems;		// in the order they were added; a few at most
		std::vector<Slot> _slots;
		std::vector<std::uint32_t> _freeSlots;		// indices of free slots, used as a stack
		NodeHandle _root{};
		std::vector<NodeHandle> _pendingDestroy;	// given to destroy(), not flushed yet
		std::vector<PendingComponent> _pendingComponents;	// given to removeComponent(), not flushed yet
		std::vector<Transform*> _changedTransforms;			// by the last updateTransforms()
		// Scratch, kept to avoid an allocation per frame. Pointers stay valid during a pass:
		// nothing is deleted before the flush.
		std::vector<Node*> _passNodes;
		std::vector<Component*> _passComponents;
		std::size_t _nodeCount = 0;
	};
}

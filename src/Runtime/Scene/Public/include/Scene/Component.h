#pragma once

/// @file
/// Component: base class of the behaviours attached to nodes (ADR-0012, section 6).

#include <vector>

namespace lattice::scene {
	class Fields;
	class Node;

	/// Base class of every component (ADR-0012, section 6). Derive from it and override only the
	/// callbacks you need: they are all empty by default.
	///
	/// node() is NOT valid in the constructor: the node sets it right after construction. Use
	/// onAttach() for anything that needs the node; use onStart() for anything that needs other
	/// components or nodes.
	class Component {
	public:
		/// Destroyed through a std::unique_ptr<Component>: virtual, so that the derived destructor runs.
		virtual ~Component() = default;

		Component(const Component&) = delete;
		Component& operator=(const Component&) = delete;

		/// @name Owner
		/// @{

		/// The node this component belongs to.
		/// @pre Not called in the constructor: see onAttach().
		[[nodiscard]] Node& node() noexcept { return *_node; }
		/// @overload
		[[nodiscard]] const Node& node() const noexcept { return *_node; }
		/// Removed, alone or with its node; still there until the scene's flush.
		[[nodiscard]] bool isPendingDestroy() const noexcept { return _pendingDestroy; }

		/// @}

		/// @name Lifecycle, in order (all empty by default)
		/// @{

		/// Just added to the node, active or not: the first moment node() is valid.
		virtual void onAttach() {}
		/// The node becomes active in the hierarchy (also right after onAttach on an active node).
		virtual void onEnable() {}
		/// Once, before the first fixedUpdate / update, when the node is active.
		virtual void onStart() {}
		/// At a constant time step: physics, anything deterministic.
		virtual void fixedUpdate([[maybe_unused]] float fixedDeltaTime) {}
		/// Once per frame, variable time step.
		virtual void update([[maybe_unused]] float deltaTime) {}
		/// The node becomes inactive in the hierarchy (also before onDestroy on an active node).
		virtual void onDisable() {}
		/// About to be deleted, alone or with its node.
		virtual void onDestroy() {}

		/// @}

		/// @name Description
		/// @{

		/// Adds to fields the values that the editor shows and that a scene file keeps (ADR-0029, section 3): include
		/// "Scene/Fields.h". A component that adds none can be neither edited nor saved.
		///
		/// If the setter of a value depends on a second value, add the second one first: a file writes them in this order.
		virtual void describe([[maybe_unused]] Fields& fields) {}

		/// @}

	protected:
		// Only derived classes construct a Component: a bare one would do nothing.
		Component() = default;

	private:
		// Node sets _node (addComponent) and _pendingDestroy (removeComponent); Scene sets
		// _pendingDestroy (destroy) and _started (update passes).
		friend class Node;
		friend class Scene;

		Node* _node = nullptr;			// set by the node right after construction
		bool _pendingDestroy = false;	// removed, alone or with its node; until the flush
		bool _started = false;			// onStart() already called
		// One test per type of T::Requires ("is this component one?"), filled by addComponent:
		// removeComponent refuses to remove the last component that another one requires.
		std::vector<bool (*)(const Component&)> _requires;
	};
}

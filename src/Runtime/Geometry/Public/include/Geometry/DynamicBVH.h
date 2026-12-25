#pragma once

/// @file
/// DynamicBVH: dynamic AABB tree for the broad phase (ADR-0011).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "Geometry/AABB.h"
#include "Geometry/Frustum.h"
#include "Geometry/Intersection.h"
#include "Geometry/Ray.h"
#include "LatticeAssert.h"

namespace lattice::geometry {
	/// A dynamic bounding volume hierarchy (ADR-0011): a binary tree of AABBs, for the broad phase.
	/// Objects are inserted, removed and moved one at a time; each leaf holds one object, each
	/// internal node has two children and a box containing both.
	///
	/// Nodes live in a vector and refer to each other by index. A ProxyId is the index of a leaf:
	/// it stays valid while the vector grows, until remove(). Freed nodes are kept in a free list
	/// and reused, so ids get reused too.
	class DynamicBVH {
	public:
		using ProxyId = std::int32_t;	///< identifies an object in the tree: the index of its leaf
		static constexpr ProxyId NULL_PROXY = -1;	///< no object

		/// An empty tree.
		/// @param margin How much each inserted box is grown on every side, in world units.
		explicit DynamicBVH(float margin = 0.1f);

		/// Adds an object. The leaf stores box grown by margin() on every side (its fat box).
		ProxyId insert(const AABB& box, std::uint64_t userData);
		/// Removes an object. Its id may be given to a later insert().
		void remove(ProxyId id);

		/// Moves an object to newBox. While newBox stays inside the fat box, nothing changes and
		/// it returns false. Otherwise the leaf is re-inserted with newBox grown by margin() and it
		/// returns true. The id and the userData are kept.
		bool move(ProxyId id, const AABB& newBox);

		/// Checks every structural invariant (ADR-0011, section 7). Returns false on the first
		/// failure instead of asserting, so that tests can report it.
		[[nodiscard]] bool validate() const;

		/// 0 when empty or a single leaf, otherwise the height of the root.
		[[nodiscard]] int height() const noexcept;
		/// Objects in the tree.
		[[nodiscard]] int proxyCount() const noexcept { return _proxyCount; }
		/// Live nodes: 2 * proxyCount() - 1, or 0 when empty.
		[[nodiscard]] int nodeCount() const noexcept { return _nodeCount; }
		/// Size of the node vector: live and free nodes together.
		[[nodiscard]] int nodeCapacity() const noexcept { return static_cast<int>(_nodes.size()); }
		/// A box around all the objects, with their margins; an empty box if there are none.
		[[nodiscard]] AABB bounds() const noexcept { return _root == NULL_PROXY ? AABB() : _nodes[static_cast<std::size_t>(_root)].box; }
		/// How much each box is grown on every side.
		[[nodiscard]] float margin() const noexcept { return _margin; }

		/// Quality of the tree: sum of the surface areas of the internal nodes (root included)
		/// divided by the root's. 0 when there is no internal node. Grows as the tree degrades.
		[[nodiscard]] float areaRatio() const;

		/// Calls callback(ProxyId) for every leaf whose fat box intersects shape (touching
		/// counts), each leaf once. The callback returns true to continue, false to stop.
		/// Shape is any shape with intersects(shape, AABB): AABB, Sphere, OBB.
		/// Conservative by margin(): run the exact test in the callback when that matters.
		template<typename Shape, typename F>
		void query(const Shape& shape, F&& callback) const;

		/// Frustum culling: same contract, conservative (a leaf is rejected only when its fat box
		/// is entirely behind one plane). Faster than the generic query: a node entirely in front
		/// of a plane does not test that plane for its children, and a node entirely inside the
		/// frustum reports its whole subtree with no more tests.
		template<typename F>
		void query(const Frustum& frustum, F&& callback) const;

		/// Calls callback(ProxyId, const Ray&, float maxT) for every leaf whose fat box the ray hits
		/// with 0 <= t <= maxT, maxT being the current value. The callback runs the exact test and
		/// returns the new maxT:
		///   - the t of an exact hit, to keep only closer objects (closest hit);
		///   - maxT unchanged, to see every object along the ray;
		///   - 0, to stop at once (any hit, e.g. line of sight).
		/// Nearer children are visited first, so that maxT shrinks early.
		template<typename F>
		void raycast(const Ray& ray, float maxT, F&& callback) const;

		/// The userData given to insert().
		[[nodiscard]] std::uint64_t userData(ProxyId id) const;
		/// The box stored for the object: its box grown by margin().
		[[nodiscard]] const AABB& fatAABB(ProxyId id) const;

	private:
		struct Node {
			AABB box;
			// The parent for a live node, the next free node for a free one.
			ProxyId parent = NULL_PROXY;
			ProxyId child1 = NULL_PROXY;
			ProxyId child2 = NULL_PROXY;
			// 0 for a leaf, -1 for a free node.
			int height = -1;
			std::uint64_t userData = 0;

			[[nodiscard]] bool isLeaf() const noexcept { return child1 == NULL_PROXY; }
		};

		[[nodiscard]] ProxyId allocateNode();
		void freeNode(ProxyId id);

		void insertLeaf(ProxyId leaf);
		void removeLeaf(ProxyId leaf);
		// The node that the new box should be paired with, by the surface area heuristic.
		[[nodiscard]] ProxyId findBestSibling(const AABB& box);
		// Rebalances, then recomputes the box and height of index and of every ancestor.
		void refitFrom(ProxyId index);
		// AVL rotations at index while its children differ in height by more than 1. Returns the
		// node now at index's place, with its box and height up to date.
		ProxyId balance(ProxyId index);
		// Box and height of index from its two children.
		void updateFromChildren(ProxyId index);

		[[nodiscard]] bool isLiveLeaf(ProxyId id) const noexcept;

		std::vector<Node> _nodes;
		ProxyId _root = NULL_PROXY;
		ProxyId _freeList = NULL_PROXY;
		int _proxyCount = 0;
		int _nodeCount = 0;
		float _margin;

		// Scratch stack of findBestSibling, kept to avoid an allocation per insert.
		struct Candidate {
			ProxyId index;
			float inheritedCost;
		};
		std::vector<Candidate> _candidates;

		// Depth of the traversal stack. The tree is balanced (height <= 2 log2 n), so 64 levels
		// hold far more objects than memory does.
		static constexpr std::size_t STACK_SIZE = 64;
	};

	// Depth-first, with an explicit stack: no recursion and no allocation. A node whose box
	// misses the shape is skipped with its whole subtree.
	template<typename Shape, typename F>
	void DynamicBVH::query(const Shape& shape, F&& callback) const
	{
		ProxyId stack[STACK_SIZE];
		std::size_t size = 0;
		if (_root != NULL_PROXY)
			stack[size++] = _root;

		while (size > 0) {
			const ProxyId index = stack[--size];
			const Node& node = _nodes[static_cast<std::size_t>(index)];
			if (!intersects(shape, node.box))
				continue;

			if (node.isLeaf()) {
				if (!callback(index))
					return;
				continue;
			}

			LATTICE_ASSERT(size + 2 <= STACK_SIZE, Math, "DynamicBVH::query: traversal stack overflow");
			stack[size++] = node.child1;
			stack[size++] = node.child2;
		}
	}

	// Plane mask: bit i set means plane i still has to be tested in this subtree. Children are
	// inside their parent's box, so a parent entirely in front of a plane makes its children
	// entirely in front of it too: that bit is cleared for them. With no bit left, the subtree is
	// visible: its nodes go through the same loop without any test, and the callback can still
	// stop the query.
	template<typename F>
	void DynamicBVH::query(const Frustum& frustum, F&& callback) const
	{
		constexpr unsigned ALL_PLANES = 0b111111u;
		struct Entry {
			ProxyId index;
			unsigned mask;
		};
		Entry stack[STACK_SIZE];
		std::size_t size = 0;
		if (_root != NULL_PROXY)
			stack[size++] = { _root, ALL_PLANES };

		while (size > 0) {
			const Entry entry = stack[--size];
			const Node& node = _nodes[static_cast<std::size_t>(entry.index)];

			unsigned mask = entry.mask;
			bool behind = false;
			for (std::size_t i = 0; i < 6 && mask != 0u && !behind; ++i) {
				const unsigned bit = 1u << i;
				if ((mask & bit) == 0u)
					continue;
				const Side side = classify(frustum.plane(i), node.box);
				if (side == Side::Back)
					behind = true;			// the whole subtree is outside
				else if (side == Side::Front)
					mask &= ~bit;			// the whole subtree is in front of this plane
			}
			if (behind)
				continue;

			if (node.isLeaf()) {
				if (!callback(entry.index))
					return;
				continue;
			}

			LATTICE_ASSERT(size + 2 <= STACK_SIZE, Math, "DynamicBVH::query: traversal stack overflow");
			stack[size++] = { node.child1, mask };
			stack[size++] = { node.child2, mask };
		}
	}

	// Each stack entry keeps the t at which the ray enters the node's box, computed when it was
	// pushed: no second test when it is popped. maxT may have shrunk in between, hence the check.
	// geometry::raycast is qualified: unqualified, the name would find this member function.
	template<typename F>
	void DynamicBVH::raycast(const Ray& ray, float maxT, F&& callback) const
	{
		if (_root == NULL_PROXY)
			return;
		const std::optional<float> rootT = geometry::raycast(ray, _nodes[static_cast<std::size_t>(_root)].box);
		if (!rootT || *rootT > maxT)
			return;

		struct Entry {
			ProxyId index;
			float t;
		};
		Entry stack[STACK_SIZE];
		std::size_t size = 0;
		stack[size++] = { _root, *rootT };

		while (size > 0) {
			const Entry entry = stack[--size];
			if (entry.t > maxT)
				continue;	// farther than a hit found since it was pushed

			const Node& node = _nodes[static_cast<std::size_t>(entry.index)];
			if (node.isLeaf()) {
				maxT = callback(entry.index, ray, maxT);
				if (maxT <= 0.0f)
					return;
				continue;
			}

			const std::optional<float> t1 = geometry::raycast(ray, _nodes[static_cast<std::size_t>(node.child1)].box);
			const std::optional<float> t2 = geometry::raycast(ray, _nodes[static_cast<std::size_t>(node.child2)].box);
			const bool hit1 = t1 && *t1 <= maxT;
			const bool hit2 = t2 && *t2 <= maxT;

			LATTICE_ASSERT(size + 2 <= STACK_SIZE, Math, "DynamicBVH::raycast: traversal stack overflow");
			if (hit1 && hit2) {
				// The farther one first, so that the nearer one is popped first.
				if (*t1 <= *t2) {
					stack[size++] = { node.child2, *t2 };
					stack[size++] = { node.child1, *t1 };
				}
				else {
					stack[size++] = { node.child1, *t1 };
					stack[size++] = { node.child2, *t2 };
				}
			}
			else if (hit1) {
				stack[size++] = { node.child1, *t1 };
			}
			else if (hit2) {
				stack[size++] = { node.child2, *t2 };
			}
		}
	}
}

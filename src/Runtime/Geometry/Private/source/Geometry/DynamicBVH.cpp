#include "Geometry/DynamicBVH.h"

#include <cstddef>

#include "LatticeAssert.h"

namespace lattice::geometry {
	namespace {
		[[nodiscard]] int maxOf(int a, int b) noexcept
		{
			return a > b ? a : b;
		}
	}

	DynamicBVH::DynamicBVH(float margin)
		: _margin(margin)
	{
		LATTICE_ASSERT(margin >= 0.0f, Math, "The margin of a DynamicBVH cannot be negative");
	}

	// ---- Public interface --------------------------------------------------------------------

	DynamicBVH::ProxyId DynamicBVH::insert(const AABB& box, std::uint64_t userData)
	{
		LATTICE_ASSERT(!box.isEmpty(), Math, "Cannot insert an empty box in a DynamicBVH");
		const ProxyId id = allocateNode();
		Node& node = _nodes[static_cast<std::size_t>(id)];
		node.box = AABB(box.min - Vec3(_margin), box.max + Vec3(_margin));
		node.userData = userData;
		node.height = 0;
		insertLeaf(id);
		++_proxyCount;
		return id;
	}

	void DynamicBVH::remove(ProxyId id)
	{
		LATTICE_ASSERT(isLiveLeaf(id), Math, "remove: not a live proxy");
		removeLeaf(id);
		freeNode(id);
		--_proxyCount;
	}

	bool DynamicBVH::move(ProxyId id, const AABB& newBox)
	{
		LATTICE_ASSERT(isLiveLeaf(id), Math, "move: not a live proxy");
		LATTICE_ASSERT(!newBox.isEmpty(), Math, "move: empty box");
		Node& node = _nodes[static_cast<std::size_t>(id)];
		if (node.box.contains(newBox))
			return false;

		// The leaf stays at the same index: only its place in the tree changes. removeLeaf frees
		// one internal node and insertLeaf takes it back, so the vector does not grow.
		removeLeaf(id);
		_nodes[static_cast<std::size_t>(id)].box = AABB(newBox.min - Vec3(_margin), newBox.max + Vec3(_margin));
		insertLeaf(id);
		return true;
	}

	float DynamicBVH::areaRatio() const
	{
		if (_root == NULL_PROXY || _nodes[static_cast<std::size_t>(_root)].isLeaf())
			return 0.0f;
		const float rootArea = _nodes[static_cast<std::size_t>(_root)].box.surfaceArea();
		if (rootArea == 0.0f)
			return 0.0f;	// every box is the same point

		float total = 0.0f;
		for (const Node& node : _nodes)
			if (node.height > 0)
				total += node.box.surfaceArea();
		return total / rootArea;
	}

	int DynamicBVH::height() const noexcept
	{
		return _root == NULL_PROXY ? 0 : _nodes[static_cast<std::size_t>(_root)].height;
	}

	std::uint64_t DynamicBVH::userData(ProxyId id) const
	{
		LATTICE_ASSERT(isLiveLeaf(id), Math, "userData: not a live proxy");
		return _nodes[static_cast<std::size_t>(id)].userData;
	}

	const AABB& DynamicBVH::fatAABB(ProxyId id) const
	{
		LATTICE_ASSERT(isLiveLeaf(id), Math, "fatAABB: not a live proxy");
		return _nodes[static_cast<std::size_t>(id)].box;
	}

	// ---- Node pool -----------------------------------------------------------------------------

	DynamicBVH::ProxyId DynamicBVH::allocateNode()
	{
		if (_freeList == NULL_PROXY) {
			// Grow the vector and chain the new nodes into the free list. Nodes are only ever
			// referred to by index, so moving them is safe.
			const std::size_t oldSize = _nodes.size();
			const std::size_t newSize = oldSize == 0 ? 16 : oldSize * 2;
			_nodes.resize(newSize);
			for (std::size_t i = oldSize; i < newSize; ++i) {
				_nodes[i].parent = i + 1 < newSize ? static_cast<ProxyId>(i + 1) : NULL_PROXY;
				_nodes[i].height = -1;
			}
			_freeList = static_cast<ProxyId>(oldSize);
		}

		const ProxyId id = _freeList;
		Node& node = _nodes[static_cast<std::size_t>(id)];
		_freeList = node.parent;
		node = Node{};
		node.height = 0;
		++_nodeCount;
		return id;
	}

	void DynamicBVH::freeNode(ProxyId id)
	{
		Node& node = _nodes[static_cast<std::size_t>(id)];
		node.parent = _freeList;
		node.child1 = NULL_PROXY;
		node.child2 = NULL_PROXY;
		node.height = -1;
		_freeList = id;
		--_nodeCount;
	}

	bool DynamicBVH::isLiveLeaf(ProxyId id) const noexcept
	{
		if (id < 0 || static_cast<std::size_t>(id) >= _nodes.size())
			return false;
		const Node& node = _nodes[static_cast<std::size_t>(id)];
		return node.height == 0 && node.isLeaf();
	}

	// ---- Tree structure ------------------------------------------------------------------------

	void DynamicBVH::insertLeaf(ProxyId leaf)
	{
		if (_root == NULL_PROXY) {
			_root = leaf;
			_nodes[static_cast<std::size_t>(leaf)].parent = NULL_PROXY;
			return;
		}

		const ProxyId sibling = findBestSibling(_nodes[static_cast<std::size_t>(leaf)].box);

		// A new parent takes the sibling's place, with the sibling and the leaf as children.
		// allocateNode may grow the vector: no reference to a node is held across it.
		const ProxyId newParent = allocateNode();
		const ProxyId oldParent = _nodes[static_cast<std::size_t>(sibling)].parent;
		{
			Node& parent = _nodes[static_cast<std::size_t>(newParent)];
			parent.parent = oldParent;
			parent.child1 = sibling;
			parent.child2 = leaf;
		}
		_nodes[static_cast<std::size_t>(sibling)].parent = newParent;
		_nodes[static_cast<std::size_t>(leaf)].parent = newParent;

		if (oldParent == NULL_PROXY) {
			_root = newParent;
		}
		else {
			Node& old = _nodes[static_cast<std::size_t>(oldParent)];
			if (old.child1 == sibling)
				old.child1 = newParent;
			else
				old.child2 = newParent;
		}

		refitFrom(newParent);
	}

	void DynamicBVH::removeLeaf(ProxyId leaf)
	{
		if (leaf == _root) {
			_root = NULL_PROXY;
			return;
		}

		// The sibling takes the parent's place, and the parent is freed.
		const ProxyId parent = _nodes[static_cast<std::size_t>(leaf)].parent;
		const Node& parentNode = _nodes[static_cast<std::size_t>(parent)];
		const ProxyId grandParent = parentNode.parent;
		const ProxyId sibling = parentNode.child1 == leaf ? parentNode.child2 : parentNode.child1;

		_nodes[static_cast<std::size_t>(sibling)].parent = grandParent;
		if (grandParent == NULL_PROXY) {
			_root = sibling;
		}
		else {
			Node& grand = _nodes[static_cast<std::size_t>(grandParent)];
			if (grand.child1 == parent)
				grand.child1 = sibling;
			else
				grand.child2 = sibling;
		}
		freeNode(parent);

		if (grandParent != NULL_PROXY)
			refitFrom(grandParent);
	}

	// Surface area heuristic (ADR-0011, section 6). Pairing the new box with a node X creates a
	// parent of area |X u box|, and grows every ancestor of X to contain the box: the cost of
	// X is |X u box| + the sum, over its ancestors A, of |A u box| - |A| (the inherited cost).
	// Branch and bound (Bittner et al. 2013): below a node, no sibling can cost less than
	// |box| + the inherited cost of its children, so the subtree is skipped when that bound
	// already exceeds the best cost found.
	DynamicBVH::ProxyId DynamicBVH::findBestSibling(const AABB& box)
	{
		const float boxArea = box.surfaceArea();
		ProxyId best = _root;
		float bestCost = _nodes[static_cast<std::size_t>(_root)].box.merged(box).surfaceArea();

		_candidates.clear();
		_candidates.push_back({ _root, 0.0f });
		while (!_candidates.empty()) {
			const Candidate candidate = _candidates.back();
			_candidates.pop_back();

			const Node& node = _nodes[static_cast<std::size_t>(candidate.index)];
			const float directCost = node.box.merged(box).surfaceArea();
			const float cost = directCost + candidate.inheritedCost;
			if (cost < bestCost) {
				best = candidate.index;
				bestCost = cost;
			}
			if (node.isLeaf())
				continue;

			const float childInheritedCost = candidate.inheritedCost + directCost - node.box.surfaceArea();
			if (boxArea + childInheritedCost < bestCost) {
				_candidates.push_back({ node.child1, childInheritedCost });
				_candidates.push_back({ node.child2, childInheritedCost });
			}
		}
		return best;
	}

	void DynamicBVH::refitFrom(ProxyId index)
	{
		// balance() leaves the node at index's place with a correct box and height.
		while (index != NULL_PROXY)
			index = _nodes[static_cast<std::size_t>(balance(index))].parent;
	}

	void DynamicBVH::updateFromChildren(ProxyId index)
	{
		Node& node = _nodes[static_cast<std::size_t>(index)];
		const Node& child1 = _nodes[static_cast<std::size_t>(node.child1)];
		const Node& child2 = _nodes[static_cast<std::size_t>(node.child2)];
		node.box = child1.box.merged(child2.box);
		node.height = 1 + maxOf(child1.height, child2.height);
	}

	// If one child of A is taller than the other by more than 1, the taller one (C) takes A's
	// place. C keeps its own taller child and gives the shorter one to A:
	//
	//         A                  C
	//       /   \              /   \    .
	//      B     C     ->      A     F      (F the taller child of C)
	//           / \           / \     .
	//          F   G         B   G
	//
	// A BVH has no order between children, so any child can move to any side.
	//
	// One rotation is enough when the imbalance is 2, as after inserting next to a leaf. But SAH
	// may pair the new leaf with an internal node, even the root: the imbalance can then be much
	// larger, and A can still be unbalanced after the rotation. So A is balanced again,
	// recursively, before C is updated. Each call goes one level down: O(height) at most.
	DynamicBVH::ProxyId DynamicBVH::balance(ProxyId a)
	{
		Node& nodeA = _nodes[static_cast<std::size_t>(a)];
		if (nodeA.isLeaf())
			return a;

		// The children's heights, not A's own: on the way up, A's height is not refreshed yet.
		const ProxyId b = nodeA.child1;
		const ProxyId c = nodeA.child2;
		const int difference = _nodes[static_cast<std::size_t>(c)].height - _nodes[static_cast<std::size_t>(b)].height;
		if (difference >= -1 && difference <= 1) {
			updateFromChildren(a);
			return a;
		}

		// The taller child goes up; the other one stays under A.
		const ProxyId up = difference > 1 ? c : b;
		const ProxyId stays = difference > 1 ? b : c;
		Node& nodeUp = _nodes[static_cast<std::size_t>(up)];
		const ProxyId f = nodeUp.child1;
		const ProxyId g = nodeUp.child2;
		const bool fTaller = _nodes[static_cast<std::size_t>(f)].height > _nodes[static_cast<std::size_t>(g)].height;
		const ProxyId keep = fTaller ? f : g;	// stays under the node going up
		const ProxyId give = fTaller ? g : f;	// moves under A

		// The node going up takes A's place under A's parent.
		nodeUp.parent = nodeA.parent;
		if (nodeUp.parent == NULL_PROXY) {
			_root = up;
		}
		else {
			Node& parent = _nodes[static_cast<std::size_t>(nodeUp.parent)];
			if (parent.child1 == a)
				parent.child1 = up;
			else
				parent.child2 = up;
		}

		// up: (A, keep), A: (stays, give)
		nodeUp.child1 = a;
		nodeUp.child2 = keep;
		nodeA.parent = up;
		nodeA.child1 = stays;
		nodeA.child2 = give;
		_nodes[static_cast<std::size_t>(give)].parent = a;

		// A may still be unbalanced; balancing it may replace it, as up's first child.
		balance(a);
		updateFromChildren(up);
		return up;
	}

	// ---- Validation ----------------------------------------------------------------------------

	bool DynamicBVH::validate() const
	{
		const std::size_t capacity = _nodes.size();
		auto inRange = [capacity](ProxyId id) {
			return id >= 0 && static_cast<std::size_t>(id) < capacity;
		};

		// Live nodes, from the root, without recursion. Counting visits also catches a cycle.
		int leaves = 0;
		int live = 0;
		if (_root != NULL_PROXY) {
			if (!inRange(_root) || _nodes[static_cast<std::size_t>(_root)].parent != NULL_PROXY)
				return false;

			std::vector<ProxyId> stack{ _root };
			while (!stack.empty()) {
				const ProxyId index = stack.back();
				stack.pop_back();
				if (++live > static_cast<int>(capacity))
					return false;	// more visits than nodes: a cycle

				const Node& node = _nodes[static_cast<std::size_t>(index)];
				if (node.isLeaf()) {
					if (node.child2 != NULL_PROXY || node.height != 0)
						return false;
					++leaves;
					continue;
				}

				if (!inRange(node.child1) || !inRange(node.child2) || node.child1 == node.child2)
					return false;
				const Node& child1 = _nodes[static_cast<std::size_t>(node.child1)];
				const Node& child2 = _nodes[static_cast<std::size_t>(node.child2)];
				if (child1.parent != index || child2.parent != index)
					return false;
				if (child1.height < 0 || child2.height < 0)
					return false;	// a free node in the tree
				if (node.height != 1 + maxOf(child1.height, child2.height))
					return false;
				if (!node.box.contains(child1.box) || !node.box.contains(child2.box))
					return false;
				stack.push_back(node.child1);
				stack.push_back(node.child2);
			}
		}

		// Free nodes.
		int free = 0;
		for (ProxyId index = _freeList; index != NULL_PROXY; index = _nodes[static_cast<std::size_t>(index)].parent) {
			if (!inRange(index) || _nodes[static_cast<std::size_t>(index)].height != -1)
				return false;
			if (++free > static_cast<int>(capacity))
				return false;
		}

		return leaves == _proxyCount
			&& live == _nodeCount
			&& _nodeCount == (_proxyCount == 0 ? 0 : 2 * _proxyCount - 1)
			&& live + free == static_cast<int>(capacity);
	}
}

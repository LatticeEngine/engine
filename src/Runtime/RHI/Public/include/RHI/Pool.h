#pragma once

/// @file
/// Pool: the objects of one kind of resource, reached through handles (ADR-0016, section 2).

#include <cassert>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "RHI/Handle.h"

namespace lattice::rhi {
	/// Stores objects of type T and gives a Handle<Tag> for each one. A freed slot gets a new
	/// generation, so the handles to the old object no longer reach anything.
	template<typename Tag, typename T>
	class Pool {
	public:
		/// Stores object in a free slot (or a new one) and returns its handle.
		Handle<Tag> add(T object);
		/// Frees the slot of handle. Its handles become stale.
		void remove(Handle<Tag> handle);
		/// The object of handle, or nullptr if the handle is null or stale.
		[[nodiscard]] T* get(Handle<Tag> handle);
		/// @overload
		[[nodiscard]] const T* get(Handle<Tag> handle) const;
		/// Calls function(object) on each object, in the order of the slots. function must not add nor
		/// remove any.
		template<typename Function>
		void forEach(Function&& function);

	private:
		struct Slot {
			std::optional<T> object;		// empty when the slot is free
			std::uint32_t generation = 1;	// 0 is the null handle (Handle.h)
		};

		std::vector<Slot> _slots;
		std::vector<std::uint32_t> _freeSlots;	// indices of the free slots
	};

	template<typename Tag, typename T>
	Handle<Tag> Pool<Tag, T>::add(T object)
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
		slot.object.emplace(std::move(object));
		return Handle<Tag>{ index, slot.generation };
	}

	template<typename Tag, typename T>
	void Pool<Tag, T>::remove(Handle<Tag> handle)
	{
		assert(get(handle) != nullptr && "Pool::remove: null or stale handle");
		if (get(handle) == nullptr) {
			return;	// release builds: ignore, never free a slot twice
		}

		Slot& slot = _slots[handle.index];
		slot.object.reset();
		++slot.generation;
		if (slot.generation == 0) {
			slot.generation = 1;	// wrapped around: skip 0, the null handle
		}
		_freeSlots.push_back(handle.index);
	}

	template<typename Tag, typename T>
	T* Pool<Tag, T>::get(Handle<Tag> handle)
	{
		if (handle.isNull() || handle.index >= _slots.size()) {
			return nullptr;
		}

		Slot& slot = _slots[handle.index];
		if (slot.generation != handle.generation || !slot.object.has_value()) {
			return nullptr;
		}
		return &*slot.object;
	}

	template<typename Tag, typename T>
	const T* Pool<Tag, T>::get(Handle<Tag> handle) const
	{
		return const_cast<Pool*>(this)->get(handle);	// get changes nothing
	}

	template<typename Tag, typename T>
	template<typename Function>
	void Pool<Tag, T>::forEach(Function&& function)
	{
		for (Slot& slot : _slots) {
			if (slot.object.has_value()) {
				function(*slot.object);
			}
		}
	}
}

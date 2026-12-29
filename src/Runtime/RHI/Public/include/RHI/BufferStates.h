#pragma once

/// @file
/// The check of the states of the buffers, for the backends in Debug builds (ADR-0027, section 1).

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Handle.h"

namespace lattice::rhi {
	/// True in Debug builds: the backends then check that the storage buffers are in the state each command
	/// needs. Neither D3D12 nor its debug layer says that the first barrier of a list is missing or wrong.
#ifdef LATTICE_DEBUG
	inline constexpr bool kChecksStates = true;
#else
	inline constexpr bool kChecksStates = false;
#endif

	/// The name of state in the code: "ShaderRead".
	[[nodiscard]] std::string_view toString(ResourceState state);

	/// Several states: those a command accepts.
	class StateSet {
	public:
		constexpr StateSet() = default;
		constexpr StateSet(std::initializer_list<ResourceState> states)
		{
			for (const ResourceState state : states)
				_bits |= 1u << static_cast<std::uint32_t>(state);
		}
		/// Every state.
		[[nodiscard]] static constexpr StateSet all() { StateSet set; set._bits = ~0u; return set; }

		[[nodiscard]] constexpr bool isEmpty() const noexcept { return _bits == 0; }
		[[nodiscard]] constexpr bool contains(ResourceState state) const noexcept { return (_bits >> static_cast<std::uint32_t>(state) & 1u) != 0; }
		/// The states that are in both.
		[[nodiscard]] constexpr StateSet operator&(StateSet other) const noexcept { other._bits &= _bits; return other; }
		[[nodiscard]] constexpr bool operator==(const StateSet&) const noexcept = default;
	private:
		std::uint32_t _bits{ 0 };	// bit N: the state of value N
	};

	/// "ShaderRead or ComputeRead".
	[[nodiscard]] std::string toString(StateSet states);

	/// Whether a command list of this queue can make a barrier between these states. Logs an error if it cannot. For the
	/// backends.
	[[nodiscard]] bool canUseStates(QueueType queue, ResourceState before, ResourceState after);

	class BufferStates;

	/// What one command list expects of the buffers and does to them. It cannot know the state a buffer
	/// starts in, since the lists may be recorded in another order than they are submitted: it notes the
	/// state it needs, and BufferStates::submit() compares.
	class ListBufferStates {
	public:
		/// Forgets everything, for a new recording.
		/// @param buffers Gives the names of the buffers for the errors; it must outlive the recording.
		void begin(const BufferStates& buffers);
		/// A barrier was recorded. Logs an error if this list knows that buffer is not in before.
		void barrier(BufferHandle buffer, ResourceState before, ResourceState after);
		/// A command that uses buffer was recorded. Logs an error if this list knows that it is in none of
		/// the states accepted.
		void use(BufferHandle buffer, StateSet accepted);
	private:
		friend class BufferStates;

		struct Entry {
			BufferHandle buffer;
			StateSet first{ StateSet::all() };	// where it can be when the list starts
			StateSet now{ StateSet::all() };	// where it can be after the last command
			ResourceState last{};				// after the last barrier, if there is one
			bool hasBarrier{ false };
			bool hasError{ false };				// one error per buffer and list is enough
		};
		Entry& entry(BufferHandle buffer);
		// Keeps the states of accepted only. False if there is none.
		static bool narrow(Entry& entry, StateSet accepted);

		const BufferStates* _buffers{ nullptr };
		std::vector<Entry> _entries;	// a few dozen at most: looking at them all is fast enough
	};

	/// The state every storage buffer of a device is in, after the lists submitted so far.
	class BufferStates {
	public:
		/// A new buffer, in the ShaderRead state.
		void add(BufferHandle buffer, std::string_view name);
		void remove(BufferHandle buffer);
		/// Compares what list expects with where the buffers are, logs an error for each difference, then
		/// notes where list leaves them. Buffers destroyed since the recording are ignored.
		void submit(const ListBufferStates& list);

		/// The name and the slot of buffer, for an error: "\"Lights\" (slot 3)".
		[[nodiscard]] std::string describe(BufferHandle buffer) const;
	private:
		struct Known {
			BufferHandle buffer;	// null: a free slot
			std::string name;
			ResourceState state{ ResourceState::ShaderRead };
		};
		const Known* find(BufferHandle buffer) const;

		std::vector<Known> _known;	// at the slot of the handle
	};
}

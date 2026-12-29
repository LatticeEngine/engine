#include "RHI/BufferStates.h"

#include <algorithm>
#include <format>

#include "Logging/Logger.h"

namespace lattice::rhi {
	std::string_view toString(ResourceState state)
	{
		switch (state)
		{
		case ResourceState::Present:			return "Present";
		case ResourceState::RenderTarget:		return "RenderTarget";
		case ResourceState::DepthWrite:			return "DepthWrite";
		case ResourceState::CopySource:			return "CopySource";
		case ResourceState::CopyDest:			return "CopyDest";
		case ResourceState::ShaderRead:			return "ShaderRead";
		case ResourceState::ComputeRead:		return "ComputeRead";
		case ResourceState::ShaderWrite:		return "ShaderWrite";
		case ResourceState::IndirectArgument:	return "IndirectArgument";
		}
		return "unknown";
	}

	std::string toString(StateSet states)
	{
		std::string result;
		for (std::uint32_t i = 0; i <= static_cast<std::uint32_t>(ResourceState::IndirectArgument); ++i)
		{
			const ResourceState state = static_cast<ResourceState>(i);
			if (!states.contains(state))
				continue;
			if (!result.empty())
				result += " or ";
			result += toString(state);
		}
		return result;
	}

	bool canUseStates(QueueType queue, ResourceState before, ResourceState after)
	{
		// What the barriers of a compute list can use: nothing of the draws, nor ShaderRead, which is also
		// for the pixel shaders.
		constexpr StateSet kComputeStates{ ResourceState::ComputeRead, ResourceState::ShaderWrite, ResourceState::IndirectArgument,
			ResourceState::CopySource, ResourceState::CopyDest };

		if (queue == QueueType::Graphics)
			return true;
		for (const ResourceState state : { before, after })
		{
			if (!kComputeStates.contains(state))
			{
				LATTICE_LOG_ERROR(Renderer, "Barrier ignored: a command list of the compute queue cannot use the {} state, only {}", toString(state), toString(kComputeStates));
				return false;
			}
		}
		return true;
	}

	void ListBufferStates::begin(const BufferStates& buffers)
	{
		_buffers = &buffers;
		_entries.clear();
	}

	void ListBufferStates::barrier(BufferHandle buffer, ResourceState before, ResourceState after)
	{
		Entry& found = entry(buffer);
		if (!narrow(found, { before }) && !found.hasError)
		{
			LATTICE_LOG_ERROR(Renderer, "Wrong barrier on buffer {}: it starts from {}, and the buffer is in {}", _buffers->describe(buffer), toString(before), toString(found.now));
			found.hasError = true;
		}
		found.now = { after };
		found.last = after;
		found.hasBarrier = true;
	}

	void ListBufferStates::use(BufferHandle buffer, StateSet accepted)
	{
		Entry& found = entry(buffer);
		if (!narrow(found, accepted) && !found.hasError)
		{
			LATTICE_LOG_ERROR(Renderer, "Missing barrier on buffer {}: a command needs it in {}, and it is in {}", _buffers->describe(buffer), toString(accepted), toString(found.now));
			found.hasError = true;
		}
	}

	ListBufferStates::Entry& ListBufferStates::entry(BufferHandle buffer)
	{
		const auto found = std::find_if(_entries.begin(), _entries.end(), [&](const Entry& entry) { return entry.buffer == buffer; });
		if (found != _entries.end())
			return *found;
		Entry& added = _entries.emplace_back();
		added.buffer = buffer;
		return added;
	}

	bool ListBufferStates::narrow(Entry& entry, StateSet accepted)
	{
		const StateSet both = entry.now & accepted;
		if (both.isEmpty())
			return false;
		entry.now = both;
		// Before any barrier, where it is now is also where it was at the start.
		if (!entry.hasBarrier)
			entry.first = both;
		return true;
	}

	void BufferStates::add(BufferHandle buffer, std::string_view name)
	{
		if (buffer.index >= _known.size())
			_known.resize(buffer.index + std::size_t{ 1 });
		_known[buffer.index] = { buffer, std::string(name) };
	}

	void BufferStates::remove(BufferHandle buffer)
	{
		if (find(buffer) != nullptr)
			_known[buffer.index] = {};
	}

	void BufferStates::submit(const ListBufferStates& list)
	{
		for (const ListBufferStates::Entry& entry : list._entries)
		{
			if (find(entry.buffer) == nullptr)
				continue;
			Known& known = _known[entry.buffer.index];
			if (!entry.first.contains(known.state) && !entry.hasError)
				LATTICE_LOG_ERROR(Renderer, "Wrong or missing barrier on buffer {}: a command list first needs it in {}, and the lists before left it in {}", describe(entry.buffer), toString(entry.first), toString(known.state));
			if (entry.hasBarrier)
				known.state = entry.last;
		}
	}

	std::string BufferStates::describe(BufferHandle buffer) const
	{
		const Known* known = find(buffer);
		return std::format("\"{}\" (slot {})", known != nullptr ? known->name : std::string(), buffer.index);
	}

	const BufferStates::Known* BufferStates::find(BufferHandle buffer) const
	{
		if (buffer.isNull() || buffer.index >= _known.size() || !(_known[buffer.index].buffer == buffer))
			return nullptr;
		return &_known[buffer.index];
	}
}

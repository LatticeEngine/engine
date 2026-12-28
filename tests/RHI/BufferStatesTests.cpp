#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/BufferStates.h"

// ADR-0027, section 1: the check of the states of the buffers. No device here, so it also runs in Release.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::BufferStates;
	using lattice::rhi::ListBufferStates;
	using lattice::rhi::ResourceState;
	using lattice::rhi::StateSet;
	using enum lattice::rhi::ResourceState;

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category, std::string_view msg, std::string_view) override
		{
			if (level >= Level::Error)
				_errors.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
	};

	class BufferStatesTest : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));
			states.add(lights, "Lights");
			states.add(counts, "Counts");
			list.begin(states);
			other.begin(states);
		}
		void TearDown() override
		{
			expectNoError();
			Logger::getInstance().clearSinks();
			Logger::getInstance().setMinLevel(_previousLevel);
		}
		void expectNoError()
		{
			Logger::getInstance().flush();
			for (const std::string& error : errors)
				ADD_FAILURE() << error;
			errors.clear();
		}
		// The one error logged since the last call.
		void expectError(std::string_view text)
		{
			Logger::getInstance().flush();
			EXPECT_EQ(errors.size(), 1u);
			EXPECT_NE((errors.empty() ? std::string() : errors.front()).find(text), std::string::npos) << (errors.empty() ? "" : errors.front());
			errors.clear();
		}

		const BufferHandle lights{ 3, 1 };
		const BufferHandle counts{ 0, 1 };
		std::vector<std::string> errors;
		BufferStates states;
		ListBufferStates list, other;
	private:
		Level _previousLevel = Level::Info;
	};
}

TEST_F(BufferStatesTest, ASetSaysItsStates)
{
	constexpr StateSet reads{ ComputeRead, ShaderRead };
	EXPECT_TRUE(reads.contains(ShaderRead));
	EXPECT_FALSE(reads.contains(ShaderWrite));
	EXPECT_EQ(toString(reads), "ShaderRead or ComputeRead");
	EXPECT_EQ(reads & StateSet({ ShaderRead, CopyDest }), StateSet{ ShaderRead });
	EXPECT_TRUE((reads & StateSet{ CopyDest }).isEmpty());
	EXPECT_EQ(toString(StateSet::all()), "Present or RenderTarget or DepthWrite or CopySource or CopyDest or ShaderRead or ComputeRead or ShaderWrite or IndirectArgument");
}

TEST_F(BufferStatesTest, ANewBufferIsInShaderRead)
{
	list.use(lights, { ShaderRead, ComputeRead });
	list.barrier(lights, ShaderRead, CopyDest);
	list.use(lights, { CopyDest });
	states.submit(list);
}

TEST_F(BufferStatesTest, TheStateGoesFromOneListToTheNext)
{
	list.barrier(lights, ShaderRead, ShaderWrite);
	states.submit(list);
	list.begin(states);
	list.use(lights, { ShaderWrite });	// no barrier: it stays there
	states.submit(list);
	list.begin(states);
	list.barrier(lights, ShaderWrite, ComputeRead);
	states.submit(list);
}

TEST_F(BufferStatesTest, OnlyTheOrderOfSubmissionCounts)
{
	other.barrier(lights, ShaderWrite, ShaderRead);	// recorded first, submitted last
	list.barrier(lights, ShaderRead, ShaderWrite);
	states.submit(list);
	states.submit(other);
	expectNoError();

	// The same lists in the wrong order.
	states.add(lights, "Lights");
	states.submit(other);
	expectError("Wrong or missing barrier on buffer \"Lights\" (slot 3): a command list first needs it in ShaderWrite, and the lists before left it in ShaderRead");
	states.submit(list);
}

TEST_F(BufferStatesTest, AMissingBarrierInsideAListIsSeenAtOnce)
{
	list.use(lights, { ShaderRead });
	list.use(lights, { ShaderWrite });
	expectError("Missing barrier on buffer \"Lights\" (slot 3): a command needs it in ShaderWrite, and it is in ShaderRead");
	list.use(lights, { ShaderWrite });	// one error is enough
	states.submit(list);
}

TEST_F(BufferStatesTest, ABarrierFromTheWrongStateIsSeenAtOnce)
{
	list.barrier(lights, ShaderRead, CopyDest);
	list.barrier(lights, ShaderWrite, CopySource);
	expectError("Wrong barrier on buffer \"Lights\" (slot 3): it starts from ShaderWrite, and the buffer is in CopyDest");
	list.use(lights, { CopySource });
	states.submit(list);
	// The last barrier is believed: the next list has no error of its own.
	other.barrier(lights, CopySource, ShaderRead);
	states.submit(other);
}

TEST_F(BufferStatesTest, SeveralUsesNarrowTheFirstState)
{
	// A dispatch reads it, then a draw: only ShaderRead suits both.
	list.barrier(counts, ShaderRead, ComputeRead);
	states.submit(list);
	other.use(counts, { ShaderRead, ComputeRead });
	other.use(counts, { ShaderRead });
	states.submit(other);
	expectError("\"Counts\" (slot 0): a command list first needs it in ShaderRead, and the lists before left it in ComputeRead");
}

TEST_F(BufferStatesTest, EachBufferHasItsState)
{
	list.barrier(lights, ShaderRead, ShaderWrite);
	list.use(counts, { ShaderRead });
	list.use(lights, { ShaderWrite });
	states.submit(list);
}

TEST_F(BufferStatesTest, ADestroyedBufferIsForgotten)
{
	list.barrier(lights, ShaderWrite, ShaderRead);	// wrong, but it is gone before the list is submitted
	states.remove(lights);
	states.submit(list);
	expectNoError();

	// Another one takes its slot, and starts in ShaderRead.
	const BufferHandle next{ lights.index, lights.generation + 1 };
	states.add(next, "Next");
	states.submit(list);	// the old handle does not reach it
	states.remove(lights);	// nor here
	other.barrier(next, ShaderRead, CopyDest);
	states.submit(other);
	EXPECT_EQ(states.describe(next), "\"Next\" (slot 3)");
	EXPECT_EQ(states.describe(lights), "\"\" (slot 3)");
}

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>

#include "RHI/Handle.h"
#include "RHI/Pool.h"

// ADR-0016, step 1: handles and their pool.
//
//   Handle<Tag>:  { index, generation }, isNull(), ==; Handle{} is the null handle
//   Pool<Tag, T>: add(object) -> handle, remove(handle), get(handle) -> T* or nullptr

namespace {
	using lattice::rhi::BufferHandle;
	using lattice::rhi::BufferTag;
	using lattice::rhi::Handle;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::Pool;
	using lattice::rhi::TextureHandle;

	using StringPool = Pool<BufferTag, std::string>;

	// Counts its live instances, to see when the pool destroys an object.
	struct Counted {
		static inline int alive = 0;

		Counted() { ++alive; }
		Counted(const Counted&) { ++alive; }
		Counted(Counted&&) noexcept { ++alive; }
		Counted& operator=(const Counted&) = default;
		Counted& operator=(Counted&&) noexcept = default;
		~Counted() { --alive; }
	};
}

// ---- Handle -------------------------------------------------------------------------------------

TEST(RHIHandle, DefaultHandleIsNull)
{
	constexpr BufferHandle handle{};
	EXPECT_TRUE(handle.isNull());
	EXPECT_EQ(handle.index, 0u);
	EXPECT_EQ(handle.generation, 0u);
}

TEST(RHIHandle, HandleWithAGenerationIsNotNull)
{
	constexpr BufferHandle handle{ 0, 1 };
	EXPECT_FALSE(handle.isNull());
}

TEST(RHIHandle, EqualityComparesIndexAndGeneration)
{
	EXPECT_EQ((BufferHandle{ 3, 7 }), (BufferHandle{ 3, 7 }));
	EXPECT_FALSE((BufferHandle{ 3, 7 }) == (BufferHandle{ 4, 7 }));
	EXPECT_FALSE((BufferHandle{ 3, 7 }) == (BufferHandle{ 3, 8 }));
}

TEST(RHIHandle, KindsOfHandleAreDistinctTypes)
{
	static_assert(!std::is_same_v<BufferHandle, TextureHandle>);
	static_assert(!std::is_convertible_v<BufferHandle, TextureHandle>);
	static_assert(!std::is_convertible_v<TextureHandle, PipelineHandle>);
	static_assert(sizeof(BufferHandle) == 8, "a handle is 8 bytes (ADR-0016)");
	static_assert(std::is_trivially_copyable_v<BufferHandle>);
}

// ---- Pool: add and get --------------------------------------------------------------------------

TEST(RHIPool, AddReturnsANonNullHandle)
{
	StringPool pool;
	const BufferHandle handle = pool.add("vertices");
	EXPECT_FALSE(handle.isNull());
}

TEST(RHIPool, GetReturnsTheAddedObject)
{
	StringPool pool;
	const BufferHandle handle = pool.add("vertices");
	ASSERT_NE(pool.get(handle), nullptr);
	EXPECT_EQ(*pool.get(handle), "vertices");
}

TEST(RHIPool, GetGivesAccessToTheStoredObjectNotACopy)
{
	StringPool pool;
	const BufferHandle handle = pool.add("vertices");
	*pool.get(handle) = "indices";
	EXPECT_EQ(*pool.get(handle), "indices");
}

TEST(RHIPool, EachAddGetsItsOwnSlot)
{
	StringPool pool;
	const BufferHandle a = pool.add("a");
	const BufferHandle b = pool.add("b");
	const BufferHandle c = pool.add("c");

	EXPECT_NE(a.index, b.index);
	EXPECT_NE(b.index, c.index);
	EXPECT_NE(a.index, c.index);
	EXPECT_EQ(*pool.get(a), "a");
	EXPECT_EQ(*pool.get(b), "b");
	EXPECT_EQ(*pool.get(c), "c");
}

TEST(RHIPool, GetOfTheNullHandleIsNull)
{
	StringPool pool;
	EXPECT_EQ(pool.get(BufferHandle{}), nullptr);

	(void)pool.add("in slot 0");
	EXPECT_EQ(pool.get(BufferHandle{}), nullptr) << "slot 0 is used, but generation 0 is null";
}

TEST(RHIPool, GetOfAnIndexOutOfRangeIsNull)
{
	StringPool pool;
	EXPECT_EQ(pool.get(BufferHandle{ 0, 1 }), nullptr) << "empty pool";

	(void)pool.add("a");
	EXPECT_EQ(pool.get(BufferHandle{ 1, 1 }), nullptr);
	EXPECT_EQ(pool.get(BufferHandle{ 1000, 1 }), nullptr);
}

TEST(RHIPool, GetOfAWrongGenerationIsNull)
{
	StringPool pool;
	const BufferHandle handle = pool.add("a");
	EXPECT_EQ(pool.get(BufferHandle{ handle.index, handle.generation + 1 }), nullptr);
}

TEST(RHIPool, StoresMoveOnlyObjects)
{
	Pool<BufferTag, std::unique_ptr<int>> pool;
	const BufferHandle handle = pool.add(std::make_unique<int>(42));
	ASSERT_NE(pool.get(handle), nullptr);
	ASSERT_NE(*pool.get(handle), nullptr);
	EXPECT_EQ(**pool.get(handle), 42);
}

// ---- Pool: remove -------------------------------------------------------------------------------

TEST(RHIPool, RemovedHandleIsStale)
{
	StringPool pool;
	const BufferHandle handle = pool.add("a");
	pool.remove(handle);
	EXPECT_EQ(pool.get(handle), nullptr);
}

TEST(RHIPool, RemoveLeavesTheOtherObjectsAlone)
{
	StringPool pool;
	const BufferHandle a = pool.add("a");
	const BufferHandle b = pool.add("b");
	const BufferHandle c = pool.add("c");

	pool.remove(b);

	ASSERT_NE(pool.get(a), nullptr);
	ASSERT_NE(pool.get(c), nullptr);
	EXPECT_EQ(*pool.get(a), "a");
	EXPECT_EQ(*pool.get(c), "c");
}

TEST(RHIPool, RemoveDestroysTheObject)
{
	Counted::alive = 0;
	{
		Pool<BufferTag, Counted> pool;
		const BufferHandle handle = pool.add(Counted{});
		EXPECT_EQ(Counted::alive, 1);

		pool.remove(handle);
		EXPECT_EQ(Counted::alive, 0);
	}
	EXPECT_EQ(Counted::alive, 0);
}

TEST(RHIPool, DestroyingThePoolDestroysItsObjects)
{
	Counted::alive = 0;
	{
		Pool<BufferTag, Counted> pool;
		(void)pool.add(Counted{});
		(void)pool.add(Counted{});
		EXPECT_EQ(Counted::alive, 2);
	}
	EXPECT_EQ(Counted::alive, 0);
}

// ---- Pool: reuse of a freed slot ----------------------------------------------------------------

TEST(RHIPool, AddReusesAFreedSlotWithANewGeneration)
{
	StringPool pool;
	const BufferHandle old = pool.add("old");
	pool.remove(old);
	const BufferHandle reused = pool.add("new");

	EXPECT_EQ(reused.index, old.index);
	EXPECT_NE(reused.generation, old.generation);
	EXPECT_FALSE(reused.isNull());
}

TEST(RHIPool, StaleHandleDoesNotReachTheObjectThatReusedItsSlot)
{
	StringPool pool;
	const BufferHandle old = pool.add("old");
	pool.remove(old);
	const BufferHandle reused = pool.add("new");

	EXPECT_EQ(pool.get(old), nullptr);
	ASSERT_NE(pool.get(reused), nullptr);
	EXPECT_EQ(*pool.get(reused), "new");
}

TEST(RHIPool, ReusingASlotManyTimesNeverGivesAnOldHandleBack)
{
	StringPool pool;
	BufferHandle previous = pool.add("0");
	for (int i = 1; i < 100; ++i) {
		pool.remove(previous);
		const BufferHandle next = pool.add(std::to_string(i));
		EXPECT_EQ(next.index, previous.index);
		EXPECT_FALSE(next == previous);
		EXPECT_EQ(pool.get(previous), nullptr);
		previous = next;
	}
}

TEST(RHIPool, FreedSlotsAreReusedBeforeTheVectorGrows)
{
	StringPool pool;
	const BufferHandle a = pool.add("a");
	const BufferHandle b = pool.add("b");
	pool.remove(a);
	pool.remove(b);

	const BufferHandle c = pool.add("c");
	const BufferHandle d = pool.add("d");
	const BufferHandle e = pool.add("e");

	// c and d take the two freed slots (in any order), e is the first new slot.
	EXPECT_TRUE((c.index == a.index && d.index == b.index) || (c.index == b.index && d.index == a.index));
	EXPECT_EQ(e.index, 2u);
}

TEST(RHIPool, AConstPoolGivesConstObjects)
{
	StringPool pool;
	const BufferHandle handle = pool.add("a");
	const StringPool& view = pool;
	static_assert(std::is_same_v<decltype(view.get(handle)), const std::string*>);
	EXPECT_EQ(view.get(handle), pool.get(handle));
	EXPECT_EQ(view.get(BufferHandle{}), nullptr);
}

TEST(RHIPool, ForEachVisitsWhatIsLeft)
{
	StringPool pool;
	pool.forEach([](std::string&) { ADD_FAILURE() << "an empty pool has nothing to visit"; });
	pool.add("a");
	const BufferHandle removed = pool.add("b");
	pool.add("c");
	pool.remove(removed);

	std::string visited;
	pool.forEach([&](std::string& object) { visited += object; });
	EXPECT_EQ(visited, "ac");
}

// ---- Pool: misuse -------------------------------------------------------------------------------

TEST(RHIPoolDeathTest, RemovingAStaleHandleAssertsInDebug)
{
	StringPool pool;
	const BufferHandle old = pool.add("old");
	pool.remove(old);
	const BufferHandle reused = pool.add("new");

	// Debug: the assert fires. Release: remove() is run and must do nothing.
	EXPECT_DEBUG_DEATH(pool.remove(old), "");

	ASSERT_NE(pool.get(reused), nullptr) << "a stale remove must not free the slot's new object";
	EXPECT_EQ(*pool.get(reused), "new");
}

TEST(RHIPoolDeathTest, RemovingTheNullHandleAssertsInDebug)
{
	StringPool pool;
	const BufferHandle handle = pool.add("a");

	EXPECT_DEBUG_DEATH(pool.remove(BufferHandle{}), "");

	ASSERT_NE(pool.get(handle), nullptr);
	EXPECT_EQ(*pool.get(handle), "a");
}

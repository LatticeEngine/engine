#include <gtest/gtest.h>

#include <sstream>
#include <type_traits>

#include "Geometry/Segment.h"
#include "GeometryTestHelpers.h"

// ADR-0010, step 1: Segment. The points between start and end.

namespace {
	using lattice::geometry::Segment;
	using lattice::geometry::test::vecNear;
	using lattice::math::Vec3;
}

static_assert(std::is_trivially_copyable_v<Segment>);
static_assert(std::is_same_v<decltype(Segment::start), Vec3>);
static_assert(std::is_same_v<decltype(Segment::end), Vec3>);

// No square root needed: constexpr.
static_assert(Segment(Vec3(1, 2, 3), Vec3(4, 6, 3)).squaredLength() == 25.0f);
static_assert(Segment(Vec3(1, 2, 3), Vec3(4, 6, 3)).direction() == Vec3(3, 4, 0));
static_assert(Segment(Vec3(0, 0, 0), Vec3(2, 4, 6)).at(0.5f) == Vec3(1, 2, 3));

TEST(GeometrySegment, DefaultIsAPointAtTheOrigin)
{
	const Segment s;
	EXPECT_EQ(s.start, Vec3(0, 0, 0));
	EXPECT_EQ(s.end, Vec3(0, 0, 0));
	EXPECT_EQ(s.length(), 0.0f);
}

TEST(GeometrySegment, ConstructorKeepsTheEndpoints)
{
	const Segment s(Vec3(1, 2, 3), Vec3(4, 5, 6));
	EXPECT_EQ(s.start, Vec3(1, 2, 3));
	EXPECT_EQ(s.end, Vec3(4, 5, 6));
}

TEST(GeometrySegment, LengthAndSquaredLength)
{
	const Segment s(Vec3(1, 2, 3), Vec3(4, 6, 3));
	EXPECT_EQ(s.squaredLength(), 25.0f);
	EXPECT_EQ(s.length(), 5.0f);
}

TEST(GeometrySegment, DirectionIsNotNormalised)
{
	// end - start: its length is the length of the segment.
	const Segment s(Vec3(1, 2, 3), Vec3(4, 6, 3));
	EXPECT_EQ(s.direction(), Vec3(3, 4, 0));
}

TEST(GeometrySegment, AtGoesFromStartToEnd)
{
	const Segment s(Vec3(1, 1, 1), Vec3(3, 5, -1));
	EXPECT_EQ(s.at(0.0f), Vec3(1, 1, 1));
	EXPECT_EQ(s.at(1.0f), Vec3(3, 5, -1));
	EXPECT_TRUE(vecNear(s.at(0.25f), Vec3(1.5f, 2, 0.5f)));
}

TEST(GeometrySegment, Prints)
{
	std::ostringstream out;
	out << Segment(Vec3(1, 2, 3), Vec3(4, 5, 6));
	EXPECT_EQ(out.str(), "Segment(start: Vec3(1, 2, 3), end: Vec3(4, 5, 6))");
}

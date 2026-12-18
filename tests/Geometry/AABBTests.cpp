#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <numbers>
#include <span>
#include <sstream>
#include <type_traits>
#include <vector>

#include "Geometry/AABB.h"
#include "GeometryTestHelpers.h"
#include "Math/Matrix.h"

// ADR-0010, step 1: AABB. Axis-aligned box stored as min and max (closed: the faces are inside).
// The default value is AABB::EMPTY, the neutral element of merge.

namespace {
	using lattice::geometry::AABB;
	using lattice::geometry::test::vecNear;
	using lattice::math::Mat4;
	using lattice::math::Vec3;

	constexpr float pi = std::numbers::pi_v<float>;

	// From (1, 2, 3) to (3, 6, 9): extents (2, 4, 6), center (2, 4, 6).
	constexpr AABB box()
	{
		return AABB(Vec3(1, 2, 3), Vec3(3, 6, 9));
	}

	bool containsCorner(const std::array<Vec3, 8>& corners, const Vec3& expected)
	{
		return std::find(corners.begin(), corners.end(), expected) != corners.end();
	}
}

static_assert(std::is_trivially_copyable_v<AABB>);
static_assert(std::is_same_v<decltype(AABB::min), Vec3>);
static_assert(std::is_same_v<decltype(AABB::max), Vec3>);

// No square root anywhere: constexpr.
static_assert(box().center() == Vec3(2, 4, 6));
static_assert(box().extents() == Vec3(2, 4, 6));
static_assert(box().contains(Vec3(1, 2, 3)));
static_assert(AABB().isEmpty());
static_assert(!box().isEmpty());
static_assert(AABB().merged(Vec3(1, 2, 3)).min == Vec3(1, 2, 3));
static_assert(AABB::fromCenterHalfExtents(Vec3(2, 4, 6), Vec3(1, 2, 3)).min == Vec3(1, 2, 3));

// ---------------------------------------------------------------------------------------------
// Construction and EMPTY
// ---------------------------------------------------------------------------------------------

TEST(GeometryAABB, ConstructorKeepsMinAndMax)
{
	const AABB b(Vec3(1, 2, 3), Vec3(4, 5, 6));
	EXPECT_EQ(b.min, Vec3(1, 2, 3));
	EXPECT_EQ(b.max, Vec3(4, 5, 6));
}

TEST(GeometryAABB, AFlatBoxIsAllowed)
{
	// min == max on one axis (or all of them) is a valid box, not an empty one.
	EXPECT_FALSE(AABB(Vec3(1, 2, 3), Vec3(4, 2, 6)).isEmpty());
	EXPECT_FALSE(AABB(Vec3(1, 2, 3), Vec3(1, 2, 3)).isEmpty());
}

TEST(GeometryAABB, DefaultIsEmpty)
{
	const AABB b;
	EXPECT_TRUE(b.isEmpty());
	EXPECT_EQ(b.min, AABB::EMPTY.min);
	EXPECT_EQ(b.max, AABB::EMPTY.max);
}

TEST(GeometryAABB, EmptyUsesFloatMaxNotInfinity)
{
	// ADR-0010, section 4: min = +FLT_MAX, max = -FLT_MAX, so that the arithmetic stays finite.
	EXPECT_EQ(AABB::EMPTY.min, Vec3(FLT_MAX, FLT_MAX, FLT_MAX));
	EXPECT_EQ(AABB::EMPTY.max, Vec3(-FLT_MAX, -FLT_MAX, -FLT_MAX));
	EXPECT_TRUE(AABB::EMPTY.isEmpty());
}

TEST(GeometryAABB, EmptyContainsNothing)
{
	EXPECT_FALSE(AABB::EMPTY.contains(Vec3(0, 0, 0)));
	EXPECT_FALSE(AABB::EMPTY.contains(Vec3(FLT_MAX, FLT_MAX, FLT_MAX)));
}

TEST(GeometryAABB, FromCenterHalfExtents)
{
	const AABB b = AABB::fromCenterHalfExtents(Vec3(2, 4, 6), Vec3(1, 2, 3));
	EXPECT_EQ(b.min, Vec3(1, 2, 3));
	EXPECT_EQ(b.max, Vec3(3, 6, 9));
}

// ---------------------------------------------------------------------------------------------
// Measures
// ---------------------------------------------------------------------------------------------

TEST(GeometryAABB, CenterExtentsHalfExtents)
{
	EXPECT_EQ(box().center(), Vec3(2, 4, 6));
	EXPECT_EQ(box().extents(), Vec3(2, 4, 6));
	EXPECT_EQ(box().halfExtents(), Vec3(1, 2, 3));
}

TEST(GeometryAABB, SurfaceAreaAndVolume)
{
	// Extents (2, 4, 6): 2 * (2*4 + 4*6 + 6*2) = 88, and 2 * 4 * 6 = 48.
	EXPECT_EQ(box().surfaceArea(), 88.0f);
	EXPECT_EQ(box().volume(), 48.0f);
}

TEST(GeometryAABB, CornersAreTheEightCombinationsOfMinAndMax)
{
	const std::array<Vec3, 8> c = box().corners();
	for (float x : { 1.0f, 3.0f })
		for (float y : { 2.0f, 6.0f })
			for (float z : { 3.0f, 9.0f })
				EXPECT_TRUE(containsCorner(c, Vec3(x, y, z))) << Vec3(x, y, z) << " is missing";
}

// ---------------------------------------------------------------------------------------------
// contains
// ---------------------------------------------------------------------------------------------

TEST(GeometryAABB, ContainsInsidePoints)
{
	EXPECT_TRUE(box().contains(Vec3(2, 4, 6)));
	EXPECT_TRUE(box().contains(Vec3(1.5f, 5, 8)));
}

TEST(GeometryAABB, FacesEdgesAndCornersAreInside)
{
	// ADR-0010, section 3: closed shapes.
	EXPECT_TRUE(box().contains(Vec3(1, 4, 6)));	// face
	EXPECT_TRUE(box().contains(Vec3(3, 6, 6)));	// edge
	EXPECT_TRUE(box().contains(Vec3(1, 2, 3)));	// corner
	EXPECT_TRUE(box().contains(Vec3(3, 6, 9)));	// opposite corner
}

TEST(GeometryAABB, OutsidePointsAreNotContained)
{
	// Out on one axis only: each axis must be checked.
	EXPECT_FALSE(box().contains(Vec3(0.9f, 4, 6)));
	EXPECT_FALSE(box().contains(Vec3(2, 6.1f, 6)));
	EXPECT_FALSE(box().contains(Vec3(2, 4, 9.1f)));
	EXPECT_FALSE(box().contains(Vec3(2, 1.9f, 6)));
}

TEST(GeometryAABB, ContainsABoxInside)
{
	EXPECT_TRUE(box().contains(AABB(Vec3(1.5f, 3, 4), Vec3(2.5f, 5, 8))));
	EXPECT_TRUE(box().contains(box()));	// touching faces count
}

TEST(GeometryAABB, DoesNotContainABoxThatSticksOut)
{
	EXPECT_FALSE(box().contains(AABB(Vec3(1.5f, 3, 4), Vec3(2.5f, 5, 10))));
	EXPECT_FALSE(box().contains(AABB(Vec3(0, 3, 4), Vec3(2.5f, 5, 8))));
	EXPECT_FALSE(box().contains(AABB(Vec3(10, 10, 10), Vec3(11, 11, 11))));
}

// ---------------------------------------------------------------------------------------------
// merge
// ---------------------------------------------------------------------------------------------

TEST(GeometryAABB, MergingAPointIntoEmptyGivesABoxOfSizeZero)
{
	// ADR-0010, Consequences: AABB box; box.merge(p) gives a box of size zero at p.
	AABB b;
	b.merge(Vec3(1, 2, 3));
	EXPECT_EQ(b.min, Vec3(1, 2, 3));
	EXPECT_EQ(b.max, Vec3(1, 2, 3));
	EXPECT_FALSE(b.isEmpty());
}

TEST(GeometryAABB, MergingPointsGrowsTheBox)
{
	AABB b;
	b.merge(Vec3(1, 5, -2));
	b.merge(Vec3(-3, 2, 4));
	b.merge(Vec3(0, 7, 0));	// grows on y only

	EXPECT_EQ(b.min, Vec3(-3, 2, -2));
	EXPECT_EQ(b.max, Vec3(1, 7, 4));
}

TEST(GeometryAABB, MergingAPointInsideChangesNothing)
{
	AABB b = box();
	b.merge(Vec3(2, 4, 6));
	EXPECT_EQ(b.min, box().min);
	EXPECT_EQ(b.max, box().max);
}

TEST(GeometryAABB, MergingABox)
{
	AABB b = box();
	b.merge(AABB(Vec3(0, 3, 4), Vec3(2, 10, 5)));
	EXPECT_EQ(b.min, Vec3(0, 2, 3));
	EXPECT_EQ(b.max, Vec3(3, 10, 9));
}

TEST(GeometryAABB, EmptyIsTheNeutralElementOfMerge)
{
	AABB a = box();
	a.merge(AABB::EMPTY);
	EXPECT_EQ(a.min, box().min);
	EXPECT_EQ(a.max, box().max);

	AABB e;
	e.merge(box());
	EXPECT_EQ(e.min, box().min);
	EXPECT_EQ(e.max, box().max);

	AABB both;
	both.merge(AABB::EMPTY);
	EXPECT_TRUE(both.isEmpty());
}

TEST(GeometryAABB, MergedReturnsACopy)
{
	const AABB b = box();
	const AABB withPoint = b.merged(Vec3(10, 0, 0));
	const AABB withBox = b.merged(AABB(Vec3(0, 0, 0), Vec3(1, 1, 1)));

	EXPECT_EQ(withPoint.min, Vec3(1, 0, 0));	// z: min(3, 0)
	EXPECT_EQ(withPoint.max, Vec3(10, 6, 9));
	EXPECT_EQ(withBox.min, Vec3(0, 0, 0));
	EXPECT_EQ(withBox.max, Vec3(3, 6, 9));
	EXPECT_EQ(b.min, box().min);	// the original is left alone
	EXPECT_EQ(b.max, box().max);
}

TEST(GeometryAABB, MergeReturnsAReferenceToItself)
{
	AABB b;
	AABB& ref = b.merge(Vec3(1, 2, 3));
	EXPECT_EQ(&ref, &b);
	AABB& ref2 = b.merge(box());
	EXPECT_EQ(&ref2, &b);
}

// ---------------------------------------------------------------------------------------------
// fromPoints
// ---------------------------------------------------------------------------------------------

TEST(GeometryAABB, FromPoints)
{
	const Vec3 points[] = { Vec3(1, 5, -2), Vec3(-3, 2, 4), Vec3(0, 7, 0) };
	const AABB b = AABB::fromPoints(points);
	EXPECT_EQ(b.min, Vec3(-3, 2, -2));
	EXPECT_EQ(b.max, Vec3(1, 7, 4));
}

TEST(GeometryAABB, FromNoPointsIsEmpty)
{
	EXPECT_TRUE(AABB::fromPoints(std::span<const Vec3>()).isEmpty());
}

// ---------------------------------------------------------------------------------------------
// transformed (Arvo)
// ---------------------------------------------------------------------------------------------

TEST(GeometryAABB, TransformedByIdentityIsUnchanged)
{
	const AABB b = box().transformed(Mat4::IDENTITY);
	EXPECT_TRUE(vecNear(b.min, box().min));
	EXPECT_TRUE(vecNear(b.max, box().max));
}

TEST(GeometryAABB, TransformedByATranslation)
{
	const AABB b = box().transformed(Mat4::translation(Vec3(10, 20, 30)));
	EXPECT_TRUE(vecNear(b.min, Vec3(11, 22, 33)));
	EXPECT_TRUE(vecNear(b.max, Vec3(13, 26, 39)));
}

TEST(GeometryAABB, TransformedByAScale)
{
	const AABB b = box().transformed(Mat4::scaling(Vec3(2, 1, -1)));
	// A negative scale swaps min and max on that axis: the result is still a valid box.
	EXPECT_TRUE(vecNear(b.min, Vec3(2, 2, -9)));
	EXPECT_TRUE(vecNear(b.max, Vec3(6, 6, -3)));
}

TEST(GeometryAABB, TransformedByARotationGrows)
{
	// The cube [-1, 1] turned by 45 degrees about Y: its corners reach sqrt(2) on X and Z.
	const AABB unit(Vec3(-1, -1, -1), Vec3(1, 1, 1));
	const AABB b = unit.transformed(Mat4::rotationY(pi / 4));
	const float r = std::sqrt(2.0f);

	EXPECT_TRUE(vecNear(b.min, Vec3(-r, -1, -r)));
	EXPECT_TRUE(vecNear(b.max, Vec3(r, 1, r)));
}

TEST(GeometryAABB, TransformedContainsEveryTransformedCorner)
{
	const Mat4 m = Mat4::translation(Vec3(5, -2, 1)) * Mat4::rotationAxis(Vec3(1, 2, 3).normalisedCopy(), 0.9f)
		* Mat4::scaling(Vec3(1, 2, 0.5f));
	const AABB b = box().transformed(m);

	for (const Vec3& corner : box().corners())
	{
		const Vec3 p = m.transformPoint(corner);
		EXPECT_TRUE(b.merged(p).min.nearlyEqual(b.min, 1e-4f) && b.merged(p).max.nearlyEqual(b.max, 1e-4f))
			<< p << " is outside " << b;
	}
}

TEST(GeometryAABB, TransformedIsTheTightestAxisAlignedBox)
{
	// Same result as the box of the eight transformed corners.
	const Mat4 m = Mat4::translation(Vec3(5, -2, 1)) * Mat4::rotationAxis(Vec3(1, 2, 3).normalisedCopy(), 0.9f)
		* Mat4::scaling(Vec3(1, 2, 0.5f));
	AABB expected;
	for (const Vec3& corner : box().corners())
		expected.merge(m.transformPoint(corner));
	const AABB b = box().transformed(m);

	EXPECT_TRUE(vecNear(b.min, expected.min, 1e-4f));
	EXPECT_TRUE(vecNear(b.max, expected.max, 1e-4f));
}

// ---------------------------------------------------------------------------------------------
// Printing
// ---------------------------------------------------------------------------------------------

TEST(GeometryAABB, Prints)
{
	std::ostringstream out;
	out << box();
	EXPECT_EQ(out.str(), "AABB(min: Vec3(1, 2, 3), max: Vec3(3, 6, 9))");
}

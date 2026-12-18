#include <gtest/gtest.h>

#include <sstream>
#include <type_traits>

#include "Geometry/Ray.h"
#include "GeometryTestHelpers.h"

// ADR-0010, step 1: Ray. A half-line origin + t * direction, t >= 0, direction unit length.

namespace {
	using lattice::geometry::Ray;
	using lattice::geometry::test::vecNear;
	using lattice::math::Vec3;
}

static_assert(std::is_trivially_copyable_v<Ray>);
static_assert(std::is_same_v<decltype(Ray::origin), Vec3>);
static_assert(std::is_same_v<decltype(Ray::direction), Vec3>);

// at() needs no square root: constexpr.
static_assert(Ray(Vec3(1, 2, 3), Vec3(0, 0, 1)).at(2.0f) == Vec3(1, 2, 5));

TEST(GeometryRay, DefaultLooksForwardFromTheOrigin)
{
	const Ray r;
	EXPECT_EQ(r.origin, Vec3(0, 0, 0));
	EXPECT_EQ(r.direction, Vec3(0, 0, 1));	// +Z is forward (ADR-0007)
}

TEST(GeometryRay, ConstructorKeepsOriginAndDirection)
{
	const Ray r(Vec3(1, 2, 3), Vec3(0, 1, 0));
	EXPECT_EQ(r.origin, Vec3(1, 2, 3));
	EXPECT_EQ(r.direction, Vec3(0, 1, 0));
}

TEST(GeometryRay, AtZeroIsTheOrigin)
{
	const Ray r(Vec3(1, 2, 3), Vec3(1, 0, 0));
	EXPECT_EQ(r.at(0.0f), Vec3(1, 2, 3));
}

TEST(GeometryRay, AtWalksAlongTheDirection)
{
	const Vec3 dir = Vec3(1, 2, 2).normalisedCopy();	// length 3 before normalising
	const Ray r(Vec3(1, 0, 0), dir);

	EXPECT_TRUE(vecNear(r.at(3.0f), Vec3(2, 2, 2)));
	// direction is unit, so t is a distance.
	EXPECT_NEAR((r.at(4.5f) - r.origin).length(), 4.5f, 1e-5f);
}

TEST(GeometryRay, Prints)
{
	std::ostringstream out;
	out << Ray(Vec3(1, 2, 3), Vec3(0, 0, 1));
	EXPECT_EQ(out.str(), "Ray(origin: Vec3(1, 2, 3), direction: Vec3(0, 0, 1))");
}

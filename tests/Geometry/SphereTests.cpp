#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <span>
#include <sstream>
#include <type_traits>
#include <vector>

#include "Geometry/Sphere.h"
#include "GeometryTestHelpers.h"
#include "Math/Matrix.h"

// ADR-0010, step 1: Sphere. A ball (closed: the surface is inside), also the bounding sphere.

namespace {
	using lattice::geometry::Sphere;
	using lattice::geometry::test::vecNear;
	using lattice::math::Mat4;
	using lattice::math::Vec3;

	constexpr float pi = std::numbers::pi_v<float>;

	// contains() with a little slack, for spheres computed in float.
	bool containsWithSlack(const Sphere& s, const Vec3& p, float slack = 1e-4f)
	{
		return (p - s.center).length() <= s.radius + slack;
	}
}

static_assert(std::is_trivially_copyable_v<Sphere>);
static_assert(std::is_same_v<decltype(Sphere::center), Vec3>);
static_assert(std::is_same_v<decltype(Sphere::radius), float>);

// contains() compares squared distances: constexpr.
static_assert(Sphere(Vec3(1, 2, 3), 2.0f).contains(Vec3(1, 2, 5)));
static_assert(!Sphere(Vec3(1, 2, 3), 2.0f).contains(Vec3(1, 2, 5.1f)));

// ---------------------------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------------------------

TEST(GeometrySphere, DefaultIsAPointAtTheOrigin)
{
	const Sphere s;
	EXPECT_EQ(s.center, Vec3(0, 0, 0));
	EXPECT_EQ(s.radius, 0.0f);
}

TEST(GeometrySphere, ConstructorKeepsCenterAndRadius)
{
	const Sphere s(Vec3(1, 2, 3), 4.0f);
	EXPECT_EQ(s.center, Vec3(1, 2, 3));
	EXPECT_EQ(s.radius, 4.0f);
}

// ---------------------------------------------------------------------------------------------
// contains
// ---------------------------------------------------------------------------------------------

TEST(GeometrySphere, ContainsTheCenterAndInsidePoints)
{
	const Sphere s(Vec3(1, 2, 3), 2.0f);
	EXPECT_TRUE(s.contains(Vec3(1, 2, 3)));
	EXPECT_TRUE(s.contains(Vec3(2, 3, 3)));
}

TEST(GeometrySphere, SurfaceIsInside)
{
	// ADR-0010, section 3: closed shapes, touching counts.
	const Sphere s(Vec3(1, 2, 3), 2.0f);
	EXPECT_TRUE(s.contains(Vec3(3, 2, 3)));
	EXPECT_TRUE(s.contains(Vec3(1, 0, 3)));
}

TEST(GeometrySphere, OutsidePointsAreNotContained)
{
	const Sphere s(Vec3(1, 2, 3), 2.0f);
	EXPECT_FALSE(s.contains(Vec3(3.01f, 2, 3)));
	EXPECT_FALSE(s.contains(Vec3(2.5f, 3.5f, 3)));	// inside the cube, outside the ball
}

TEST(GeometrySphere, ZeroRadiusContainsOnlyItsCenter)
{
	const Sphere s(Vec3(1, 2, 3), 0.0f);
	EXPECT_TRUE(s.contains(Vec3(1, 2, 3)));
	EXPECT_FALSE(s.contains(Vec3(1, 2, 3.001f)));
}

// ---------------------------------------------------------------------------------------------
// merged
// ---------------------------------------------------------------------------------------------

TEST(GeometrySphere, MergedOfTwoSeparateSpheres)
{
	// From x = -1 to x = 5: center 2, radius 3.
	const Sphere m = Sphere(Vec3(0, 0, 0), 1.0f).merged(Sphere(Vec3(4, 0, 0), 1.0f));
	EXPECT_TRUE(vecNear(m.center, Vec3(2, 0, 0)));
	EXPECT_NEAR(m.radius, 3.0f, 1e-5f);
}

TEST(GeometrySphere, MergedOfDifferentSizes)
{
	// From x = -1 to x = 7: center 3, radius 4.
	const Sphere m = Sphere(Vec3(0, 0, 0), 1.0f).merged(Sphere(Vec3(5, 0, 0), 2.0f));
	EXPECT_TRUE(vecNear(m.center, Vec3(3, 0, 0)));
	EXPECT_NEAR(m.radius, 4.0f, 1e-5f);
}

TEST(GeometrySphere, MergedWhenOneContainsTheOther)
{
	const Sphere big(Vec3(1, 1, 1), 5.0f);
	const Sphere little(Vec3(2, 1, 1), 1.0f);

	EXPECT_TRUE(vecNear(big.merged(little).center, big.center));
	EXPECT_NEAR(big.merged(little).radius, 5.0f, 1e-6f);
	EXPECT_TRUE(vecNear(little.merged(big).center, big.center));
	EXPECT_NEAR(little.merged(big).radius, 5.0f, 1e-6f);
}

TEST(GeometrySphere, MergedOfConcentricSpheres)
{
	// Same center: the direction between them is undefined, the larger one wins.
	const Sphere m = Sphere(Vec3(1, 2, 3), 2.0f).merged(Sphere(Vec3(1, 2, 3), 3.0f));
	EXPECT_EQ(m.center, Vec3(1, 2, 3));
	EXPECT_EQ(m.radius, 3.0f);
}

TEST(GeometrySphere, MergedContainsBothSpheres)
{
	const Sphere a(Vec3(-2, 1, 3), 1.5f);
	const Sphere b(Vec3(4, -1, 0), 0.5f);
	const Sphere m = a.merged(b);

	// The farthest point of each sphere from the merged center is still inside.
	for (const Sphere& s : { a, b })
	{
		const Vec3 away = (s.center - m.center).normalisedCopy();
		EXPECT_TRUE(containsWithSlack(m, s.center + away * s.radius));
	}
}

TEST(GeometrySphere, MergedLeavesTheOriginalsAlone)
{
	const Sphere a(Vec3(0, 0, 0), 1.0f);
	[[maybe_unused]] const Sphere m = a.merged(Sphere(Vec3(4, 0, 0), 1.0f));
	EXPECT_EQ(a.center, Vec3(0, 0, 0));
	EXPECT_EQ(a.radius, 1.0f);
}

// ---------------------------------------------------------------------------------------------
// transformed
// ---------------------------------------------------------------------------------------------

TEST(GeometrySphere, TransformedByIdentityIsUnchanged)
{
	const Sphere s = Sphere(Vec3(1, 2, 3), 2.0f).transformed(Mat4::IDENTITY);
	EXPECT_TRUE(vecNear(s.center, Vec3(1, 2, 3)));
	EXPECT_NEAR(s.radius, 2.0f, 1e-6f);
}

TEST(GeometrySphere, TransformedByATranslationMovesTheCenter)
{
	const Sphere s = Sphere(Vec3(1, 2, 3), 2.0f).transformed(Mat4::translation(Vec3(10, 20, 30)));
	EXPECT_TRUE(vecNear(s.center, Vec3(11, 22, 33)));
	EXPECT_NEAR(s.radius, 2.0f, 1e-6f);
}

TEST(GeometrySphere, TransformedByARotationKeepsTheRadius)
{
	const Sphere s = Sphere(Vec3(0, 0, 1), 2.0f).transformed(Mat4::rotationY(pi / 2));
	EXPECT_TRUE(vecNear(s.center, Vec3(1, 0, 0)));	// forward turned to the right
	EXPECT_NEAR(s.radius, 2.0f, 1e-5f);
}

TEST(GeometrySphere, TransformedByANonUniformScaleUsesTheLargestScale)
{
	// The ellipsoid has half axes 2, 3 and 4 times the radius: the sphere must contain it.
	const Sphere s = Sphere(Vec3(1, 1, 1), 1.5f).transformed(Mat4::scaling(Vec3(2, 3, 4)));
	EXPECT_TRUE(vecNear(s.center, Vec3(2, 3, 4)));
	EXPECT_NEAR(s.radius, 6.0f, 1e-5f);
}

TEST(GeometrySphere, TransformedByAFullTransform)
{
	// Scale first, then rotation, then translation (right to left, ADR-0007).
	const Mat4 m = Mat4::translation(Vec3(5, 0, 0)) * Mat4::rotationZ(0.7f) * Mat4::scaling(Vec3(1, 3, 2));
	const Sphere s = Sphere(Vec3(0, 0, 0), 1.0f).transformed(m);
	EXPECT_TRUE(vecNear(s.center, Vec3(5, 0, 0)));
	EXPECT_NEAR(s.radius, 3.0f, 1e-5f);
}

// ---------------------------------------------------------------------------------------------
// fromPoints (Ritter)
// ---------------------------------------------------------------------------------------------

TEST(GeometrySphere, FromASinglePointIsThatPoint)
{
	const Vec3 points[] = { Vec3(1, 2, 3) };
	const Sphere s = Sphere::fromPoints(points);
	EXPECT_TRUE(vecNear(s.center, Vec3(1, 2, 3)));
	EXPECT_NEAR(s.radius, 0.0f, 1e-6f);
}

TEST(GeometrySphere, FromTwoPointsIsTheirDiameter)
{
	const Vec3 points[] = { Vec3(-1, 0, 0), Vec3(3, 0, 0) };
	const Sphere s = Sphere::fromPoints(points);
	EXPECT_TRUE(vecNear(s.center, Vec3(1, 0, 0)));
	EXPECT_NEAR(s.radius, 2.0f, 1e-5f);
}

TEST(GeometrySphere, FromPointsContainsEveryPoint)
{
	std::vector<Vec3> points;
	for (int i = 0; i < 50; ++i)
	{
		const float f = static_cast<float>(i);
		points.emplace_back(std::sin(f * 1.3f) * 4.0f, std::cos(f * 0.7f) * 2.0f, std::sin(f * 2.9f + 1.0f) * 3.0f);
	}
	const Sphere s = Sphere::fromPoints(std::span<const Vec3>(points));

	for (const Vec3& p : points)
		EXPECT_TRUE(containsWithSlack(s, p)) << p << " is outside " << s;
}

TEST(GeometrySphere, FromPointsIsCloseToTheOptimalSphere)
{
	// Points spread over a sphere of radius 2 centred on (1, -1, 3): the optimal sphere is that one.
	std::vector<Vec3> points;
	const Vec3 center(1, -1, 3);
	for (int i = 0; i < 12; ++i)
		for (int j = 1; j < 12; ++j)
		{
			const float theta = 2 * pi * static_cast<float>(i) / 12.0f;
			const float phi = pi * static_cast<float>(j) / 12.0f;
			points.push_back(center + Vec3(std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta)) * 2.0f);
		}
	const Sphere s = Sphere::fromPoints(std::span<const Vec3>(points));

	EXPECT_GE(s.radius, 2.0f - 1e-4f);
	EXPECT_LE(s.radius, 2.0f * 1.1f);	// Ritter: at most a few percent too large
	for (const Vec3& p : points)
		EXPECT_TRUE(containsWithSlack(s, p));
}

TEST(GeometrySphere, FromTheCornersOfACube)
{
	std::vector<Vec3> points;
	for (int i = 0; i < 8; ++i)
		points.emplace_back((i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f, (i & 4) ? 1.0f : -1.0f);
	const Sphere s = Sphere::fromPoints(std::span<const Vec3>(points));

	for (const Vec3& p : points)
		EXPECT_TRUE(containsWithSlack(s, p));
	EXPECT_LE(s.radius, std::sqrt(3.0f) * 1.1f);
}

// ---------------------------------------------------------------------------------------------
// Printing
// ---------------------------------------------------------------------------------------------

TEST(GeometrySphere, Prints)
{
	std::ostringstream out;
	out << Sphere(Vec3(1, 2, 3), 4.0f);
	EXPECT_EQ(out.str(), "Sphere(center: Vec3(1, 2, 3), radius: 4)");
}

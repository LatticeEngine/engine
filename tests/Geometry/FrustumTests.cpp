#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <numbers>
#include <set>
#include <sstream>
#include <string>
#include <type_traits>

#include "Geometry/Frustum.h"
#include "Geometry/Plane.h"
#include "GeometryTestHelpers.h"
#include "Math/Matrix.h"

// ADR-0010, step 2: Frustum. Six planes extracted from a view-projection matrix (Gribb and
// Hartmann), adapted to a depth range of [0, 1] with reversed-Z (ADR-0019, section 4). The
// normals point inside: a point is inside when its signed distance to every plane is >= 0.

namespace {
	using lattice::geometry::Frustum;
	using lattice::geometry::Plane;
	using lattice::geometry::test::vecNear;
	using lattice::math::Mat4;
	using lattice::math::Vec3;

	constexpr float pi = std::numbers::pi_v<float>;

	// 90 degrees vertical field of view, square, near 1, far 10, camera at the origin
	// looking along +Z (view = identity). At distance z, the sides are at x = +-z and y = +-z.
	Frustum square90()
	{
		return Frustum::fromMatrix(Mat4::perspective(pi / 2, 1.0f, 1.0f, 10.0f));
	}

	bool insideAll(const Frustum& f, const Vec3& p)
	{
		for (std::size_t i = 0; i < 6; ++i)
			if (f.plane(i).signedDistance(p) < 0.0f)
				return false;
		return true;
	}
}

static_assert(std::is_trivially_copyable_v<Frustum>);
static_assert(std::is_same_v<decltype(Frustum::fromMatrix(Mat4())), Frustum>);
static_assert(std::is_same_v<decltype(Frustum::fromMatrix(Mat4()).plane(0)), const Plane&>);

// Built from a matrix only (ADR-0010, section 2).
static_assert(!std::is_default_constructible_v<Frustum>);

// Named indices: NEAR and FAR would clash with the Windows macros.
static_assert(Frustum::LEFT == 0 && Frustum::RIGHT == 1 && Frustum::BOTTOM == 2);
static_assert(Frustum::TOP == 3 && Frustum::NEAR_PLANE == 4 && Frustum::FAR_PLANE == 5);

// ---------------------------------------------------------------------------------------------
// Planes from a perspective projection
// ---------------------------------------------------------------------------------------------

TEST(GeometryFrustum, PlaneNormalsHaveUnitLength)
{
	const Frustum f = square90();
	for (std::size_t i = 0; i < 6; ++i)
		EXPECT_NEAR(f.plane(i).normal.length(), 1.0f, 1e-5f) << "plane " << i;
}

TEST(GeometryFrustum, NormalsPointInside)
{
	const Frustum f = square90();
	const float s = std::sqrt(0.5f);
	EXPECT_TRUE(vecNear(f.plane(Frustum::NEAR_PLANE).normal, Vec3(0, 0, 1)));
	EXPECT_TRUE(vecNear(f.plane(Frustum::FAR_PLANE).normal, Vec3(0, 0, -1)));
	EXPECT_TRUE(vecNear(f.plane(Frustum::LEFT).normal, Vec3(s, 0, s)));
	EXPECT_TRUE(vecNear(f.plane(Frustum::RIGHT).normal, Vec3(-s, 0, s)));
	EXPECT_TRUE(vecNear(f.plane(Frustum::BOTTOM).normal, Vec3(0, s, s)));
	EXPECT_TRUE(vecNear(f.plane(Frustum::TOP).normal, Vec3(0, -s, s)));
}

TEST(GeometryFrustum, PointsInsideAreInFrontOfEveryPlane)
{
	const Frustum f = square90();
	EXPECT_TRUE(insideAll(f, Vec3(0, 0, 5)));
	EXPECT_TRUE(insideAll(f, Vec3(4.9f, -4.9f, 5)));
	EXPECT_TRUE(insideAll(f, Vec3(0, 0, 1.01f)));
	EXPECT_TRUE(insideAll(f, Vec3(0, 0, 9.99f)));
}

TEST(GeometryFrustum, NearPlaneIsWhereReversedZPutsDepthOne)
{
	// ADR-0010, Consequences: keeps a point at z = near, rejects one at z = near - epsilon.
	// Near is z <= w (row 3 - row 2). Row 2 alone, the usual depth's formula, is the far plane here.
	const Plane& nearPlane = square90().plane(Frustum::NEAR_PLANE);
	EXPECT_NEAR(nearPlane.signedDistance(Vec3(0, 0, 1)), 0.0f, 1e-5f);
	EXPECT_GT(nearPlane.signedDistance(Vec3(0, 0, 1.01f)), 0.0f);
	EXPECT_LT(nearPlane.signedDistance(Vec3(0, 0, 0.99f)), 0.0f);
}

TEST(GeometryFrustum, FarPlane)
{
	const Plane& farPlane = square90().plane(Frustum::FAR_PLANE);
	EXPECT_NEAR(farPlane.signedDistance(Vec3(0, 0, 10)), 0.0f, 1e-4f);
	EXPECT_GT(farPlane.signedDistance(Vec3(0, 0, 9.99f)), 0.0f);
	EXPECT_LT(farPlane.signedDistance(Vec3(0, 0, 10.01f)), 0.0f);
}

TEST(GeometryFrustum, SidePlanes)
{
	// At z = 5, the sides are at x = +-5 and y = +-5.
	const Frustum f = square90();
	EXPECT_LT(f.plane(Frustum::RIGHT).signedDistance(Vec3(5.1f, 0, 5)), 0.0f);
	EXPECT_LT(f.plane(Frustum::LEFT).signedDistance(Vec3(-5.1f, 0, 5)), 0.0f);
	EXPECT_LT(f.plane(Frustum::TOP).signedDistance(Vec3(0, 5.1f, 5)), 0.0f);
	EXPECT_LT(f.plane(Frustum::BOTTOM).signedDistance(Vec3(0, -5.1f, 5)), 0.0f);

	// The other planes are not fooled: a point far to the right is still in front of LEFT.
	EXPECT_GT(f.plane(Frustum::LEFT).signedDistance(Vec3(5.1f, 0, 5)), 0.0f);
}

TEST(GeometryFrustum, PointsBehindTheCameraAreOutside)
{
	EXPECT_FALSE(insideAll(square90(), Vec3(0, 0, -5)));
}

TEST(GeometryFrustum, AspectRatioWidensTheSides)
{
	// aspect 2: twice as wide, so at z = 5 the sides are at x = +-10, y = +-5.
	const Frustum f = Frustum::fromMatrix(Mat4::perspective(pi / 2, 2.0f, 1.0f, 10.0f));
	EXPECT_TRUE(insideAll(f, Vec3(9.9f, 0, 5)));
	EXPECT_FALSE(insideAll(f, Vec3(10.1f, 0, 5)));
	EXPECT_FALSE(insideAll(f, Vec3(0, 5.1f, 5)));
}

// ---------------------------------------------------------------------------------------------
// With a view matrix, and with an orthographic projection
// ---------------------------------------------------------------------------------------------

TEST(GeometryFrustum, ViewProjectionPlanesAreInWorldSpace)
{
	// Camera at z = -10 looking at the origin: the planes come out in world space.
	const Mat4 view = Mat4::lookAt(Vec3(0, 0, -10), Vec3(0, 0, 0), Vec3(0, 1, 0));
	const Frustum f = Frustum::fromMatrix(Mat4::perspective(pi / 2, 1.0f, 1.0f, 20.0f) * view);

	EXPECT_TRUE(insideAll(f, Vec3(0, 0, 0)));
	EXPECT_TRUE(insideAll(f, Vec3(9.9f, 0, 0)));		// 10 units in front of the camera: sides at +-10
	EXPECT_FALSE(insideAll(f, Vec3(10.1f, 0, 0)));
	EXPECT_FALSE(insideAll(f, Vec3(0, 0, -10.5f)));	// behind the camera
	EXPECT_FALSE(insideAll(f, Vec3(0, 0, 10.5f)));	// beyond the far plane
	EXPECT_NEAR(f.plane(Frustum::NEAR_PLANE).signedDistance(Vec3(0, 0, -9)), 0.0f, 1e-4f);
}

TEST(GeometryFrustum, TurnedCamera)
{
	// Camera at the origin looking along +X: what is in front of it is now on the +X side.
	const Mat4 view = Mat4::lookAt(Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0));
	const Frustum f = Frustum::fromMatrix(Mat4::perspective(pi / 2, 1.0f, 1.0f, 10.0f) * view);

	EXPECT_TRUE(insideAll(f, Vec3(5, 0, 0)));
	EXPECT_FALSE(insideAll(f, Vec3(0, 0, 5)));
	EXPECT_FALSE(insideAll(f, Vec3(-5, 0, 0)));
}

TEST(GeometryFrustum, OrthographicFrustumIsABox)
{
	const Frustum f = Frustum::fromMatrix(Mat4::orthographic(-2, 2, -1, 1, 0, 5));

	EXPECT_TRUE(vecNear(f.plane(Frustum::LEFT).normal, Vec3(1, 0, 0)));
	EXPECT_TRUE(vecNear(f.plane(Frustum::RIGHT).normal, Vec3(-1, 0, 0)));
	EXPECT_NEAR(f.plane(Frustum::LEFT).signedDistance(Vec3(-2, 0, 1)), 0.0f, 1e-5f);
	EXPECT_NEAR(f.plane(Frustum::NEAR_PLANE).signedDistance(Vec3(0, 0, 0)), 0.0f, 1e-5f);
	EXPECT_NEAR(f.plane(Frustum::FAR_PLANE).signedDistance(Vec3(0, 0, 5)), 0.0f, 1e-5f);

	EXPECT_TRUE(insideAll(f, Vec3(1.9f, 0.9f, 4.9f)));
	EXPECT_FALSE(insideAll(f, Vec3(2.1f, 0, 1)));
	EXPECT_FALSE(insideAll(f, Vec3(0, 1.1f, 1)));
	EXPECT_FALSE(insideAll(f, Vec3(0, 0, -0.1f)));
	EXPECT_FALSE(insideAll(f, Vec3(0, 0, 5.1f)));
}

// ---------------------------------------------------------------------------------------------
// Printing
// ---------------------------------------------------------------------------------------------

TEST(GeometryFrustum, PrintsEveryPlaneByName)
{
	std::ostringstream out;
	out << Frustum::fromMatrix(Mat4::orthographic(-2, 2, -1, 1, 0, 5));
	const std::string s = out.str();

	EXPECT_EQ(s.rfind("Frustum(", 0), 0u);
	for (const char* name : { "left: Plane(", "right: Plane(", "bottom: Plane(", "top: Plane(", "near: Plane(", "far: Plane(" })
		EXPECT_NE(s.find(name), std::string::npos) << name << " is missing in " << s;
}

#pragma once

#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

#include "Geometry/AABB.h"
#include "Geometry/Capsule.h"
#include "Geometry/Frustum.h"
#include "Geometry/OBB.h"
#include "Geometry/Plane.h"
#include "Geometry/Quad.h"
#include "Geometry/Ray.h"
#include "Geometry/Segment.h"
#include "Geometry/Sphere.h"
#include "Geometry/Triangle.h"
#include "LatticeAssert.h"
#include "Math/Vector.h"

/// @file
/// Queries between two shapes (ADR-0010, section 5): free functions, so that they are symmetric
/// and no shape has to know about another. Algorithms from Real-Time Collision Detection
/// (Christer Ericson, 2005); the section numbers below refer to that book.
///
/// Step 3: closest points and distances.
///   Segments, planes and triangles are curves and surfaces: the closest point is on them.
///   Spheres, boxes and capsules are closed solids: a point inside is its own closest point.
/// Step 4: overlap tests, classify against a plane, frustum culling.
///   Closed shapes: touching counts as intersecting. Every intersects(A, B) also exists as
///   intersects(B, A), which simply calls it.
/// Step 5: raycasts. The result is t, the hit point is ray.at(t); only t >= 0 counts.
///   A ray that starts inside a volume hits it at t = 0. Surfaces are hit from both sides.
///   Parallel rays and degenerate shapes give std::nullopt, never a NaN.
namespace lattice::geometry {
	/// @cond
	using math::Vec3;
	/// @endcond

	namespace detail {
		[[nodiscard]] constexpr float absolute(float x) noexcept
		{
			return x < 0.0f ? -x : x;
		}

		[[nodiscard]] constexpr float clamp01(float t) noexcept
		{
			return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
		}

		// Parameter t in [0, 1] of the point of s closest to p.
		[[nodiscard]] constexpr float closestParameter(const Segment& s, const Vec3& p) noexcept
		{
			const Vec3 d = s.direction();
			const float squaredLength = d.squaredLength();
			if (squaredLength == 0.0f)
				return 0.0f;	// a segment reduced to a point
			return clamp01((p - s.start).dotProduct(d) / squaredLength);
		}

		// Closest point of a ball (center, radius) to p: p itself when inside, otherwise the
		// surface point toward p. Testing "inside" first also avoids normalising a zero vector
		// when p is the center.
		[[nodiscard]] inline Vec3 closestPointOnBall(const Vec3& center, float radius, const Vec3& p) noexcept
		{
			const Vec3 d = p - center;
			const float squaredDistance = d.squaredLength();
			if (squaredDistance <= radius * radius)
				return p;
			return center + d * (radius / std::sqrt(squaredDistance));
		}
	}

	/// @name closestPoint
	/// @{

	/// The point of the segment closest to p.
	[[nodiscard]] constexpr Vec3 closestPoint(const Segment& s, const Vec3& p) noexcept
	{
		return s.at(detail::closestParameter(s, p));
	}

	/// The point of the plane closest to p: its projection.
	[[nodiscard]] constexpr Vec3 closestPoint(const Plane& plane, const Vec3& p) noexcept
	{
		return plane.project(p);
	}

	/// Section 5.1.5: find the Voronoi region of the triangle (a vertex, an edge or the face)
	/// that contains p, with six dot products and no square root.
	[[nodiscard]] constexpr Vec3 closestPoint(const Triangle& t, const Vec3& p) noexcept
	{
		const Vec3 ab = t.b - t.a;
		const Vec3 ac = t.c - t.a;

		// Vertex a.
		const Vec3 ap = p - t.a;
		const float d1 = ab.dotProduct(ap);
		const float d2 = ac.dotProduct(ap);
		if (d1 <= 0.0f && d2 <= 0.0f)
			return t.a;

		// Vertex b.
		const Vec3 bp = p - t.b;
		const float d3 = ab.dotProduct(bp);
		const float d4 = ac.dotProduct(bp);
		if (d3 >= 0.0f && d4 <= d3)
			return t.b;

		// Edge ab.
		const float vc = d1 * d4 - d3 * d2;
		if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
			return t.a + ab * (d1 / (d1 - d3));

		// Vertex c.
		const Vec3 cp = p - t.c;
		const float d5 = ab.dotProduct(cp);
		const float d6 = ac.dotProduct(cp);
		if (d6 >= 0.0f && d5 <= d6)
			return t.c;

		// Edge ac.
		const float vb = d5 * d2 - d1 * d6;
		if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
			return t.a + ac * (d2 / (d2 - d6));

		// Edge bc.
		const float va = d3 * d6 - d5 * d4;
		if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
			return t.b + (t.c - t.b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));

		// Face: barycentric coordinates (u, v, w), u = 1 - v - w.
		const float denom = 1.0f / (va + vb + vc);
		return t.a + ab * (vb * denom) + ac * (vc * denom);
	}

	/// The point of the ball closest to p: p itself when inside.
	[[nodiscard]] inline Vec3 closestPoint(const Sphere& s, const Vec3& p) noexcept
	{
		return detail::closestPointOnBall(s.center, s.radius, p);
	}

	/// Each coordinate clamped between min and max: a point inside does not move.
	[[nodiscard]] constexpr Vec3 closestPoint(const AABB& box, const Vec3& p) noexcept
	{
		LATTICE_ASSERT(!box.isEmpty(), Math, "An empty box has no closest point");
		return Vec3(
			p.x < box.min.x ? box.min.x : (p.x > box.max.x ? box.max.x : p.x),
			p.y < box.min.y ? box.min.y : (p.y > box.max.y ? box.max.y : p.y),
			p.z < box.min.z ? box.min.z : (p.z > box.max.z ? box.max.z : p.z));
	}

	/// Section 5.1.4: the same clamp as the AABB, in the box's own axes.
	[[nodiscard]] inline Vec3 closestPoint(const OBB& box, const Vec3& p) noexcept
	{
		const Vec3 d = p - box.center;
		const std::array<Vec3, 3> axes = box.axes();
		Vec3 result = box.center;
		for (std::size_t i = 0; i < 3; ++i) {
			const float h = box.halfExtents[i];
			float distance = d.dotProduct(axes[i]);
			distance = distance < -h ? -h : (distance > h ? h : distance);
			result += axes[i] * distance;
		}
		return result;
	}

	/// A ball around the closest point of the axis.
	[[nodiscard]] inline Vec3 closestPoint(const Capsule& c, const Vec3& p) noexcept
	{
		return detail::closestPointOnBall(closestPoint(c.segment(), p), c.radius, p);
	}

	/// @}

	/// @name squaredDistance
	/// @{

	/// Squared distance from p to the segment.
	[[nodiscard]] constexpr float squaredDistance(const Segment& s, const Vec3& p) noexcept
	{
		return (p - closestPoint(s, p)).squaredLength();
	}

	/// No projection needed: the signed distance, squared.
	[[nodiscard]] constexpr float squaredDistance(const Plane& plane, const Vec3& p) noexcept
	{
		const float d = plane.signedDistance(p);
		return d * d;
	}

	/// Squared distance from p to the triangle.
	[[nodiscard]] constexpr float squaredDistance(const Triangle& t, const Vec3& p) noexcept
	{
		return (p - closestPoint(t, p)).squaredLength();
	}

	/// Squared distance from p to the ball: 0 inside.
	[[nodiscard]] inline float squaredDistance(const Sphere& s, const Vec3& p) noexcept
	{
		return (p - closestPoint(s, p)).squaredLength();
	}

	/// Squared distance from p to the box: 0 inside.
	[[nodiscard]] constexpr float squaredDistance(const AABB& box, const Vec3& p) noexcept
	{
		return (p - closestPoint(box, p)).squaredLength();
	}

	/// Squared distance from p to the box: 0 inside.
	[[nodiscard]] inline float squaredDistance(const OBB& box, const Vec3& p) noexcept
	{
		return (p - closestPoint(box, p)).squaredLength();
	}

	/// Squared distance from p to the capsule: 0 inside.
	[[nodiscard]] inline float squaredDistance(const Capsule& c, const Vec3& p) noexcept
	{
		return (p - closestPoint(c, p)).squaredLength();
	}

	/// @}

	/// @name closestPoints(Segment, Segment)
	/// @{

	/// Section 5.1.9: the closest points of two segments, first on s1, second on s2.
	/// The building block of every capsule test. Parallel segments have many equally close
	/// pairs: one of them is returned.
	[[nodiscard]] constexpr std::pair<Vec3, Vec3> closestPoints(const Segment& s1, const Segment& s2) noexcept
	{
		const Vec3 d1 = s1.direction();
		const Vec3 d2 = s2.direction();
		const Vec3 r = s1.start - s2.start;
		const float a = d1.squaredLength();
		const float e = d2.squaredLength();
		const float f = d2.dotProduct(r);

		float s = 0.0f;	// parameter on s1
		float t = 0.0f;	// parameter on s2

		if (a == 0.0f && e == 0.0f) {
			// Both segments are points.
		}
		else if (a == 0.0f) {
			// s1 is a point: the closest point of s2 to it.
			t = detail::clamp01(f / e);
		}
		else {
			const float c = d1.dotProduct(r);
			if (e == 0.0f) {
				// s2 is a point: the closest point of s1 to it.
				s = detail::clamp01(-c / a);
			}
			else {
				const float b = d1.dotProduct(d2);
				const float denom = a * e - b * b;	// >= 0, zero when parallel

				// Closest point of the infinite lines, clamped to s1. Parallel: any s will do,
				// take 0 rather than divide by (nearly) zero.
				s = denom > 1e-6f * a * e ? detail::clamp01((b * f - c * e) / denom) : 0.0f;

				// The point of s2's line closest to s1(s). If it falls outside s2, clamp it and
				// recompute s for that end.
				t = (b * s + f) / e;
				if (t < 0.0f) {
					t = 0.0f;
					s = detail::clamp01(-c / a);
				}
				else if (t > 1.0f) {
					t = 1.0f;
					s = detail::clamp01((b - c) / a);
				}
			}
		}
		return { s1.at(s), s2.at(t) };
	}

	/// @}

	// =============================================================================================
	// Step 4: overlap tests
	// =============================================================================================

	/// @name Sphere - Sphere
	/// @{

	/// Centers closer than the sum of the radii, compared squared.
	[[nodiscard]] constexpr bool intersects(const Sphere& a, const Sphere& b) noexcept
	{
		const float radii = a.radius + b.radius;
		return (b.center - a.center).squaredLength() <= radii * radii;
	}

	/// @}

	/// @name AABB - AABB
	/// @{

	/// Overlapping intervals on all three axes.
	[[nodiscard]] constexpr bool intersects(const AABB& a, const AABB& b) noexcept
	{
		return a.min.x <= b.max.x && b.min.x <= a.max.x
			&& a.min.y <= b.max.y && b.min.y <= a.max.y
			&& a.min.z <= b.max.z && b.min.z <= a.max.z;
	}

	/// @}

	/// @name Sphere against the shapes of step 3
	/// The closest point of the shape to the center is within the radius. A per-axis test on
	/// a box would wrongly accept a sphere near a corner.
	/// @{

	/// True when the sphere and the box overlap or touch.
	[[nodiscard]] constexpr bool intersects(const Sphere& s, const AABB& box) noexcept
	{
		return squaredDistance(box, s.center) <= s.radius * s.radius;
	}

	/// @overload
	[[nodiscard]] constexpr bool intersects(const AABB& box, const Sphere& s) noexcept { return intersects(s, box); }

	/// True when the box and the sphere overlap or touch.
	[[nodiscard]] inline bool intersects(const OBB& box, const Sphere& s) noexcept
	{
		return squaredDistance(box, s.center) <= s.radius * s.radius;
	}

	/// @overload
	[[nodiscard]] inline bool intersects(const Sphere& s, const OBB& box) noexcept { return intersects(box, s); }

	/// True when the triangle and the sphere overlap or touch.
	[[nodiscard]] constexpr bool intersects(const Triangle& t, const Sphere& s) noexcept
	{
		return squaredDistance(t, s.center) <= s.radius * s.radius;
	}

	/// @overload
	[[nodiscard]] constexpr bool intersects(const Sphere& s, const Triangle& t) noexcept { return intersects(t, s); }

	/// @}

	/// @name Capsules: distances between their axes
	/// @{

	/// True when the capsule and the sphere overlap or touch.
	[[nodiscard]] constexpr bool intersects(const Capsule& c, const Sphere& s) noexcept
	{
		const float radii = c.radius + s.radius;
		return squaredDistance(c.segment(), s.center) <= radii * radii;
	}

	/// @overload
	[[nodiscard]] constexpr bool intersects(const Sphere& s, const Capsule& c) noexcept { return intersects(c, s); }

	/// True when the two capsules overlap or touch.
	[[nodiscard]] constexpr bool intersects(const Capsule& a, const Capsule& b) noexcept
	{
		const auto [onA, onB] = closestPoints(a.segment(), b.segment());
		const float radii = a.radius + b.radius;
		return (onB - onA).squaredLength() <= radii * radii;
	}

	/// @}

	/// @name OBB - OBB: separating axis theorem
	/// @{

	/// Section 4.4.1. Two convex shapes do not intersect if and only if there is an axis on which
	/// their projections do not overlap. For two boxes, 15 candidate axes are enough: the 3 face
	/// normals of each box, and the 9 cross products of an edge of a with an edge of b.
	/// Everything is computed in a's frame, where a's axes are X, Y and Z.
	[[nodiscard]] inline bool intersects(const OBB& a, const OBB& b) noexcept
	{
		const std::array<Vec3, 3> axesA = a.axes();
		const std::array<Vec3, 3> axesB = b.axes();
		const float ea[3] = { a.halfExtents.x, a.halfExtents.y, a.halfExtents.z };
		const float eb[3] = { b.halfExtents.x, b.halfExtents.y, b.halfExtents.z };

		// R[i][j]: b's axis j seen in a's frame. absR adds an epsilon: when two edges are
		// parallel, their cross product is (nearly) zero, and without it rounding could turn
		// that null axis into a false separating axis.
		float R[3][3];
		float absR[3][3];
		for (std::size_t i = 0; i < 3; ++i)
			for (std::size_t j = 0; j < 3; ++j) {
				R[i][j] = axesA[i].dotProduct(axesB[j]);
				absR[i][j] = std::abs(R[i][j]) + 1e-6f;
			}

		// Translation between the centers, in a's frame.
		const Vec3 d = b.center - a.center;
		const float t[3] = { d.dotProduct(axesA[0]), d.dotProduct(axesA[1]), d.dotProduct(axesA[2]) };

		// On each axis: separated when the distance between the projected centers is larger
		// than the sum of the projected half sizes (strictly: touching counts).

		// a's face axes.
		for (std::size_t i = 0; i < 3; ++i) {
			const float ra = ea[i];
			const float rb = eb[0] * absR[i][0] + eb[1] * absR[i][1] + eb[2] * absR[i][2];
			if (std::abs(t[i]) > ra + rb)
				return false;
		}

		// b's face axes.
		for (std::size_t j = 0; j < 3; ++j) {
			const float ra = ea[0] * absR[0][j] + ea[1] * absR[1][j] + ea[2] * absR[2][j];
			const float rb = eb[j];
			if (std::abs(t[0] * R[0][j] + t[1] * R[1][j] + t[2] * R[2][j]) > ra + rb)
				return false;
		}

		// The 9 axes axesA[i] x axesB[j]. With i1, i2 the two other axes of a (and j1, j2 of b),
		// the projections simplify to these products of R (Ericson, section 4.4.1).
		for (std::size_t i = 0; i < 3; ++i) {
			const std::size_t i1 = (i + 1) % 3, i2 = (i + 2) % 3;
			for (std::size_t j = 0; j < 3; ++j) {
				const std::size_t j1 = (j + 1) % 3, j2 = (j + 2) % 3;
				const float ra = ea[i1] * absR[i2][j] + ea[i2] * absR[i1][j];
				const float rb = eb[j1] * absR[i][j2] + eb[j2] * absR[i][j1];
				if (std::abs(t[i2] * R[i1][j] - t[i1] * R[i2][j]) > ra + rb)
					return false;
			}
		}

		// No separating axis: they intersect.
		return true;
	}

	/// @}

	/// @name OBB - AABB: an AABB is an OBB with no rotation
	/// @{

	/// True when the two boxes overlap or touch.
	[[nodiscard]] inline bool intersects(const OBB& a, const AABB& b) noexcept
	{
		LATTICE_ASSERT(!b.isEmpty(), Math, "An empty box intersects nothing");
		return intersects(a, OBB(b.center(), b.halfExtents(), Quat::IDENTITY));
	}

	/// @overload
	[[nodiscard]] inline bool intersects(const AABB& a, const OBB& b) noexcept { return intersects(b, a); }

	/// @}

	/// @name Triangle - AABB: separating axis theorem
	/// @{

	/// Section 5.2.9 (Akenine-Moller). 13 candidate axes: the 9 cross products of a box axis with
	/// a triangle edge, the 3 box face normals, and the triangle's normal. Everything is moved so
	/// that the box is centred on the origin.
	[[nodiscard]] constexpr bool intersects(const Triangle& t, const AABB& box) noexcept
	{
		LATTICE_ASSERT(!box.isEmpty(), Math, "An empty box intersects nothing");
		const Vec3 c = box.center();
		const Vec3 e = box.halfExtents();
		const Vec3 v[3] = { t.a - c, t.b - c, t.c - c };
		const Vec3 f[3] = { v[1] - v[0], v[2] - v[1], v[0] - v[2] };
		const Vec3 boxAxes[3] = { Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1) };

		// 1. The 9 axes boxAxis x edge. A zero axis (edge parallel to the box axis) gives
		//    projections of 0 and a radius of 0: never separating, as it should be.
		for (const Vec3& u : boxAxes)
			for (const Vec3& edge : f) {
				const Vec3 axis = u.crossProduct(edge);
				const float p0 = v[0].dotProduct(axis);
				const float p1 = v[1].dotProduct(axis);
				const float p2 = v[2].dotProduct(axis);
				const float r = e.x * detail::absolute(axis.x) + e.y * detail::absolute(axis.y) + e.z * detail::absolute(axis.z);
				const float pMin = p0 < p1 ? (p0 < p2 ? p0 : p2) : (p1 < p2 ? p1 : p2);
				const float pMax = p0 > p1 ? (p0 > p2 ? p0 : p2) : (p1 > p2 ? p1 : p2);
				if (pMin > r || pMax < -r)
					return false;
			}

		// 2. The box's face normals: the AABB of the triangle against the box.
		for (std::size_t i = 0; i < 3; ++i) {
			const float a = v[0][i], b = v[1][i], d = v[2][i];
			const float pMin = a < b ? (a < d ? a : d) : (b < d ? b : d);
			const float pMax = a > b ? (a > d ? a : d) : (b > d ? b : d);
			if (pMin > e[i] || pMax < -e[i])
				return false;
		}

		// 3. The triangle's normal: does its plane cut the box?
		const Vec3 n = f[0].crossProduct(f[1]);
		const float r = e.x * detail::absolute(n.x) + e.y * detail::absolute(n.y) + e.z * detail::absolute(n.z);
		return detail::absolute(n.dotProduct(v[0])) <= r;
	}

	/// @overload
	[[nodiscard]] constexpr bool intersects(const AABB& box, const Triangle& t) noexcept { return intersects(t, box); }

	/// @}

	// =============================================================================================
	// Step 4: classify against a plane
	// =============================================================================================

	/// Where a shape lies relative to a plane: the result of classify().
	enum class Side {
		Front,			///< entirely on the side the normal points to
		Back,			///< entirely on the other side
		Intersecting,	///< crosses or touches the plane
	};

	namespace detail {
		// A shape whose points are at signed distances [center - radius, center + radius] from the plane.
		[[nodiscard]] constexpr Side classifyInterval(float centerDistance, float radius) noexcept
		{
			if (centerDistance > radius)
				return Side::Front;
			if (centerDistance < -radius)
				return Side::Back;
			return Side::Intersecting;
		}
	}

	/// Where the sphere lies relative to the plane. Touching counts as Intersecting.
	[[nodiscard]] constexpr Side classify(const Plane& plane, const Sphere& s) noexcept
	{
		return detail::classifyInterval(plane.signedDistance(s.center), s.radius);
	}

	/// The box's extent along the normal: each half extent weighted by how much its axis
	/// faces the normal.
	[[nodiscard]] constexpr Side classify(const Plane& plane, const AABB& box) noexcept
	{
		const Vec3 h = box.halfExtents();
		const Vec3& n = plane.normal;
		const float r = h.x * detail::absolute(n.x) + h.y * detail::absolute(n.y) + h.z * detail::absolute(n.z);
		return detail::classifyInterval(plane.signedDistance(box.center()), r);
	}

	/// Same as the AABB, with the box's own axes.
	[[nodiscard]] inline Side classify(const Plane& plane, const OBB& box) noexcept
	{
		const std::array<Vec3, 3> axes = box.axes();
		const float r = box.halfExtents.x * std::abs(plane.normal.dotProduct(axes[0]))
			+ box.halfExtents.y * std::abs(plane.normal.dotProduct(axes[1]))
			+ box.halfExtents.z * std::abs(plane.normal.dotProduct(axes[2]));
		return detail::classifyInterval(plane.signedDistance(box.center), r);
	}

	/// The axis spans from one end's distance to the other's; the radius widens that range.
	[[nodiscard]] constexpr Side classify(const Plane& plane, const Capsule& c) noexcept
	{
		const float d1 = plane.signedDistance(c.start);
		const float d2 = plane.signedDistance(c.end);
		const float dMin = d1 < d2 ? d1 : d2;
		const float dMax = d1 < d2 ? d2 : d1;
		if (dMin > c.radius)
			return Side::Front;
		if (dMax < -c.radius)
			return Side::Back;
		return Side::Intersecting;
	}

	// =============================================================================================
	// Step 4: frustum culling
	// =============================================================================================

	/// Conservative (ADR-0010, section 5): rejected only when entirely behind one of the planes.
	/// It may keep an object just outside a corner of the frustum, never reject a visible one.
	namespace detail {
		template<typename Shape>
		[[nodiscard]] bool notBehindAnyPlane(const Frustum& f, const Shape& shape) noexcept
		{
			for (std::size_t i = 0; i < 6; ++i)
				if (classify(f.plane(i), shape) == Side::Back)
					return false;
			return true;
		}
	}

	/// Frustum culling of a sphere: conservative.
	[[nodiscard]] inline bool intersects(const Frustum& f, const Sphere& s) noexcept { return detail::notBehindAnyPlane(f, s); }
	/// @overload
	[[nodiscard]] inline bool intersects(const Sphere& s, const Frustum& f) noexcept { return intersects(f, s); }

	/// Frustum culling of a box: conservative.
	[[nodiscard]] inline bool intersects(const Frustum& f, const AABB& box) noexcept { return detail::notBehindAnyPlane(f, box); }
	/// @overload
	[[nodiscard]] inline bool intersects(const AABB& box, const Frustum& f) noexcept { return intersects(f, box); }

	/// Frustum culling of an oriented box: conservative.
	[[nodiscard]] inline bool intersects(const Frustum& f, const OBB& box) noexcept { return detail::notBehindAnyPlane(f, box); }
	/// @overload
	[[nodiscard]] inline bool intersects(const OBB& box, const Frustum& f) noexcept { return intersects(f, box); }

	// =============================================================================================
	// Step 5: raycasts
	// =============================================================================================

	/// The t where the ray crosses the plane, from either side.
	[[nodiscard]] constexpr std::optional<float> raycast(const Ray& ray, const Plane& plane) noexcept
	{
		const float denom = plane.normal.dotProduct(ray.direction);
		if (denom == 0.0f)
			return std::nullopt;	// parallel, even when lying in the plane
		const float t = -plane.signedDistance(ray.origin) / denom;
		if (t < 0.0f)
			return std::nullopt;
		return t;
	}

	/// Section 5.3.6 (Moller-Trumbore): solves origin + t dir = a + u (b - a) + v (c - a) with
	/// Cramer's rule. det may be negative: that is the back side, and it is kept (two-sided).
	[[nodiscard]] constexpr std::optional<float> raycast(const Ray& ray, const Triangle& tri) noexcept
	{
		const Vec3 e1 = tri.b - tri.a;
		const Vec3 e2 = tri.c - tri.a;
		const Vec3 pvec = ray.direction.crossProduct(e2);
		const float det = e1.dotProduct(pvec);

		// Parallel ray or degenerate triangle. Relative test: det scales with the edge lengths.
		if (det * det <= 1e-12f * e1.squaredLength() * e2.squaredLength())
			return std::nullopt;
		const float inverseDet = 1.0f / det;

		const Vec3 tvec = ray.origin - tri.a;
		const float u = tvec.dotProduct(pvec) * inverseDet;
		if (u < 0.0f || u > 1.0f)
			return std::nullopt;

		const Vec3 qvec = tvec.crossProduct(e1);
		const float v = ray.direction.dotProduct(qvec) * inverseDet;
		if (v < 0.0f || u + v > 1.0f)
			return std::nullopt;

		const float t = e2.dotProduct(qvec) * inverseDet;
		if (t < 0.0f)
			return std::nullopt;
		return t;
	}

	/// The quad's plane, then the hit point's coordinates along halfU and halfV. The normal is
	/// left unnormalised: t does not depend on its length.
	[[nodiscard]] constexpr std::optional<float> raycast(const Ray& ray, const Quad& q) noexcept
	{
		const Vec3 n = q.halfU.crossProduct(q.halfV);
		const float denom = n.dotProduct(ray.direction);
		if (denom * denom <= 1e-12f * n.squaredLength())
			return std::nullopt;	// parallel or degenerate
		const float t = n.dotProduct(q.center - ray.origin) / denom;
		if (t < 0.0f)
			return std::nullopt;

		const Vec3 d = ray.at(t) - q.center;
		if (detail::absolute(d.dotProduct(q.halfU)) > q.halfU.squaredLength()
			|| detail::absolute(d.dotProduct(q.halfV)) > q.halfV.squaredLength())
			return std::nullopt;
		return t;
	}

	/// Section 5.3.2: |m + t dir|^2 = r^2 with m = origin - center, a quadratic with a = 1.
	[[nodiscard]] inline std::optional<float> raycast(const Ray& ray, const Sphere& s) noexcept
	{
		const Vec3 m = ray.origin - s.center;
		const float c = m.squaredLength() - s.radius * s.radius;
		if (c <= 0.0f)
			return 0.0f;	// starts inside
		const float b = m.dotProduct(ray.direction);
		if (b > 0.0f)
			return std::nullopt;	// outside and pointing away
		const float discriminant = b * b - c;
		if (discriminant < 0.0f)
			return std::nullopt;
		return -b - std::sqrt(discriminant);
	}

	namespace detail {
		// Section 5.3.3, the slab method: on each axis, the range of t between the two planes of
		// the box; the ray is in the box where the three ranges overlap. Starting at tMin = 0
		// gives t = 0 for a ray that starts inside.
		[[nodiscard]] constexpr std::optional<float> raycastSlabs(const Vec3& origin, const Vec3& direction,
			const Vec3& min, const Vec3& max) noexcept
		{
			float tMin = 0.0f;
			float tMax = FLT_MAX;
			for (std::size_t i = 0; i < 3; ++i) {
				if (direction[i] == 0.0f) {
					// Parallel to this slab: no division, just inside it or not.
					if (origin[i] < min[i] || origin[i] > max[i])
						return std::nullopt;
					continue;
				}
				const float inverse = 1.0f / direction[i];
				float t1 = (min[i] - origin[i]) * inverse;
				float t2 = (max[i] - origin[i]) * inverse;
				if (t1 > t2) {
					const float swap = t1;
					t1 = t2;
					t2 = swap;
				}
				tMin = t1 > tMin ? t1 : tMin;
				tMax = t2 < tMax ? t2 : tMax;
				if (tMin > tMax)
					return std::nullopt;
			}
			return tMin;
		}
	}

	/// The t where the ray enters the box, 0 when it starts inside.
	/// @pre The box is not EMPTY.
	[[nodiscard]] constexpr std::optional<float> raycast(const Ray& ray, const AABB& box) noexcept
	{
		LATTICE_ASSERT(!box.isEmpty(), Math, "An empty box cannot be hit");
		return detail::raycastSlabs(ray.origin, ray.direction, box.min, box.max);
	}

	/// The ray in the box's frame, then the slabs. A rotation keeps lengths, so t is unchanged.
	[[nodiscard]] inline std::optional<float> raycast(const Ray& ray, const OBB& box) noexcept
	{
		const std::array<Vec3, 3> axes = box.axes();
		const Vec3 m = ray.origin - box.center;
		const Vec3 origin(m.dotProduct(axes[0]), m.dotProduct(axes[1]), m.dotProduct(axes[2]));
		const Vec3 direction(ray.direction.dotProduct(axes[0]), ray.direction.dotProduct(axes[1]),
			ray.direction.dotProduct(axes[2]));
		return detail::raycastSlabs(origin, direction, -box.halfExtents, box.halfExtents);
	}

	/// A capsule is a cylinder plus a ball at each end. From outside, its first hit is the
	/// earliest of: the cylinder's side (where it lies between the ends), and the two balls.
	/// The flat ends of the cylinder need no test: they are inside the balls.
	[[nodiscard]] inline std::optional<float> raycast(const Ray& ray, const Capsule& c) noexcept
	{
		if (c.contains(ray.origin))
			return 0.0f;

		std::optional<float> best = raycast(ray, Sphere(c.start, c.radius));
		const std::optional<float> endHit = raycast(ray, Sphere(c.end, c.radius));
		if (endHit && (!best || *endHit < *best))
			best = endHit;

		// Infinite cylinder around the axis (section 5.3.7): the distance to the axis, squared and
		// multiplied by dd to avoid divisions, equals r^2. A quadratic a t^2 + 2 b t + c = 0.
		const Vec3 d = c.end - c.start;
		const Vec3 m = ray.origin - c.start;
		const Vec3& n = ray.direction;
		const float dd = d.squaredLength();
		const float nd = n.dotProduct(d);
		const float md = m.dotProduct(d);
		const float a = dd - nd * nd;	// zero when the ray is parallel to the axis
		if (a <= 1e-6f * dd)
			return best;	// parallel or degenerate capsule: only the balls can be hit
		const float b = dd * m.dotProduct(n) - nd * md;
		const float k = dd * (m.squaredLength() - c.radius * c.radius) - md * md;
		const float discriminant = b * b - a * k;
		if (discriminant < 0.0f)
			return best;
		const float t = (-b - std::sqrt(discriminant)) / a;
		const float along = md + t * nd;	// position along the axis, times dd
		if (t >= 0.0f && along >= 0.0f && along <= dd && (!best || t < *best))
			best = t;
		return best;
	}
}

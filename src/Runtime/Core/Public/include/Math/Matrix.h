#pragma once

/// @file
/// Mat: 3x3 and 4x4 matrices, column-major, column vectors (ADR-0008).

#include <cstddef>
#include <cmath>
#include <numbers>
#include <type_traits>
#include <array>
#include <format>
#include <ostream>

#include "Math/Vector.h"
#include "Math/MathsGeneral.h"

namespace lattice::math {
	template<std::size_t N, typename T>
	class Mat;

	/// A 3x3 or 4x4 matrix: rotations, scales, transforms, projections.
	///
	/// Column vectors and column-major storage (ADR-0008): `m[c]` is column c, `m[c][r]` the
	/// element at row r. Transforms compose from right to left: in `a * b * v`, b applies first.
	/// Left-handed, depth in [0, 1] (ADR-0007). Use the aliases: Mat3, Mat4, Mat3d, Mat4d.
	/// @tparam N 3 or 4.
	/// @tparam T `float` or `double`.
	template <std::size_t N, typename T>
	class Mat
	{
		static_assert(N == 3 || N == 4, "Matrix only exists in 3x3 and 4x4 dimensions");
		static_assert(std::is_floating_point_v<T>, "Matrix needs a signed arithmetic scalar type");
	public:
		/// Defined after the class, like the vector constants (ADR-0008, section 4).
		static const Mat IDENTITY;
		static const Mat ZERO;	///< every element 0

		/// The identity.
		constexpr Mat() noexcept
		{
			for (std::size_t i = 0; i < N; i++)
				_columns[i][i] = 1;
		}

		/// Mat4(Mat3): the 3x3 matrix in the upper-left corner, the rest from the identity.
		/// A constructor template on purpose: a non-template Mat(const Mat<3, T>&) would be
		/// a copy constructor of Mat3, and would remove its implicit one.
		template<std::size_t M> requires (N == 4 && M == 3)
		constexpr explicit Mat(const Mat<M, T>& m) noexcept
			: Mat()	// starts from the identity: [3][3] = 1
		{
			for (std::size_t c = 0; c < 3; ++c)
				for (std::size_t r = 0; r < 3; ++r)
					_columns[c][r] = m[c][r];
		}

		/// Column i.
		[[nodiscard]] constexpr Vec<N, T>& operator[](std::size_t i) noexcept
		{
			return _columns[i];
		}

		/// @overload
		[[nodiscard]] constexpr const Vec<N, T>& operator[](std::size_t i) const noexcept
		{
			return _columns[i];
		}

		/// Same as m[c].
		[[nodiscard]] constexpr Vec<N, T>& column(std::size_t c) noexcept { return (*this)[c]; }
		/// @overload
		[[nodiscard]] constexpr const Vec<N, T>& column(std::size_t c) const noexcept { return (*this)[c]; }

		/// A copy: a row is not stored contiguously, element r of each column.
		[[nodiscard]] constexpr Vec<N, T> row(std::size_t r) const noexcept
		{
			Vec<N, T> result;
			for (std::size_t c = 0; c < N; ++c)
				result[c] = _columns[c][r];
			return result;
		}

		/// The inverse of Mat4(Mat3): drops the translation and the last row.
		[[nodiscard]] constexpr Mat<3, T> upperLeft3x3() const noexcept requires (N == 4)
		{
			Mat<3, T> result;
			for (std::size_t c = 0; c < 3; ++c)
				for (std::size_t r = 0; r < 3; ++r)
					result[c][r] = _columns[c][r];
			return result;
		}

		/// A 3x3 matrix from its three columns.
		[[nodiscard]] static constexpr Mat<N, T> fromColumns(const Vec<N, T>& c1, const Vec<N, T>& c2, const Vec<N, T>& c3) noexcept requires (N == 3)
		{
			Mat<N, T> mat;

			mat[0] = c1; 
			mat[1] = c2;
			mat[2] = c3;

			return mat;
		}

		/// A 4x4 matrix from its four columns.
		[[nodiscard]] static constexpr Mat<N, T> fromColumns(const Vec<N, T>& c1, const Vec<N, T>& c2, const Vec<N, T>& c3, const Vec<N, T>& c4) noexcept requires (N == 4)
		{
			Mat<N, T> mat;

			mat[0] = c1;
			mat[1] = c2;
			mat[2] = c3;
			mat[3] = c4;

			return mat;
		}

		/// A 3x3 matrix from its three rows, in the order it is written on paper.
		[[nodiscard]] static constexpr Mat<N, T> fromRows(const Vec<N, T>& r1, const Vec<N, T>& r2, const Vec<N, T>& r3) noexcept requires (N == 3)
		{
			Mat<N, T> mat;
			Vec<N, T> c1(r1[0], r2[0], r3[0]); Vec<N, T> c2(r1[1], r2[1], r3[1]); Vec<N, T> c3(r1[2], r2[2], r3[2]);

			mat[0] = c1;
			mat[1] = c2;
			mat[2] = c3;

			return mat;
		}

		/// A 4x4 matrix from its four rows, in the order it is written on paper.
		[[nodiscard]] static constexpr Mat<N, T> fromRows(const Vec<N, T>& r1, const Vec<N, T>& r2, const Vec<N, T>& r3, const Vec<N, T>& r4) noexcept requires (N == 4)
		{
			Mat<N, T> mat;
			Vec<N, T> c1(r1[0], r2[0], r3[0], r4[0]); Vec<N, T> c2(r1[1], r2[1], r3[1], r4[1]); 
			Vec<N, T> c3(r1[2], r2[2], r3[2], r4[2]); Vec<N, T> c4(r1[3], r2[3], r3[3], r4[3]);
			mat[0] = c1;
			mat[1] = c2;
			mat[2] = c3;
			mat[3] = c4;

			return mat;
		}


		/// Exact, element by element. After a computation, use nearlyEqual() instead.
		[[nodiscard]] constexpr bool operator==(const Mat<N, T>& m) const noexcept
		{
			bool value(true);
			for (std::size_t i = 0; i < N; i++)
				value &= m[i] == _columns[i];
			return value;
		}


		/// Equal within epsilon, element by element.
		[[nodiscard]] constexpr bool nearlyEqual(const Mat& m, T epsilon) const noexcept
		{
			for (std::size_t i = 0; i < N; ++i)
				if (!_columns[i].nearlyEqual(m[i], epsilon))
					return false;
			return true;
		}

		/// Equal within defaultEpsilon, element by element.
		[[nodiscard]] constexpr bool nearlyEqual(const Mat& m) const noexcept
		{
			return nearlyEqual(m, defaultEpsilon<T>);
		}

		/// The vector transformed by the matrix: the columns weighted by its components (ADR-0008).
		[[nodiscard]] constexpr Vec<N, T> operator* (const Vec<N, T>& vec) const noexcept
		{
			Vec<N, T> sum;
			for (std::size_t i = 0; i < N; i++)
				sum += vec[i] * _columns[i];

			return sum;
		}

		/// Matrix product: applied to a vector, mat acts first, then *this.
		[[nodiscard]] constexpr Mat<N, T> operator*(const Mat<N, T>& mat) const noexcept
		{
			Mat<N, T> m;
			for (std::size_t i = 0; i < N; i++)
			{
				m[i] = (*this) * mat[i];
			}
			return m;
		}

		/// *this = *this * mat.
		constexpr Mat<N, T>& operator*=(const Mat<N, T>& mat) noexcept
		{
			*this = *this * mat;
			return *this;
		}

		/// For affine matrices (ADR-0008, section 5). A point has w = 1: the translation applies.
		[[nodiscard]] constexpr Vec<3, T> transformPoint(const Vec<3, T>& p) const noexcept requires (N == 4)
		{
			return ((*this) * Vec<4, T>(p, T(1))).xyz();
		}

		/// A direction has w = 0: the translation does not apply.
		[[nodiscard]] constexpr Vec<3, T> transformDirection(const Vec<3, T>& d) const noexcept requires (N == 4)
		{
			return ((*this) * Vec<4, T>(d, T(0))).xyz();
		}

		/// The transpose: rows become columns.
		[[nodiscard]] constexpr Mat<N, T> transposed() const noexcept
		{
			Mat<N, T> mat;
			for (std::size_t c = 0; c < N; c++)
			{
				for (std::size_t r = 0; r < N; r++)
				{
					mat[r][c] = _columns[c][r];
				}
			}
			return mat;
		}

		/// The determinant: the triple product of the columns.
		[[nodiscard]] constexpr T determinant() const noexcept requires (N == 3)
		{
			return _columns[0].dotProduct(_columns[1].crossProduct(_columns[2]));
		}

		/// The determinant, by cofactor expansion along the first row.
		[[nodiscard]] constexpr T determinant() const noexcept requires (N == 4)
		{
			// Cofactor expansion along row 0: det = sum over i of (+/-) element(row 0, column i) * det(minor i).
			T det(0);
			T factor(1);
			for (std::size_t i = 0; i < N; i++)
			{
				// Minor i: the 3x3 matrix left once row 0 and column i are removed.
				Mat<3, T> mat;
				std::size_t dest = 0;	// where to write in the minor (0 to 2), separate from j (0 to 3)
				for (std::size_t j = 0; j < N; j++)
				{
					if (i == j)
						continue;

					Vec<3, T> vec(_columns[j][1], _columns[j][2], _columns[j][3]);
					mat[dest] = vec;
					dest++;
				}

				det += factor * _columns[i][0] * mat.determinant();
				factor *= -1;
			}
			return det;
		}

		/// The inverse matrix.
		/// @pre The determinant is not zero: use safeInverse() when it may be.
		[[nodiscard]] constexpr Mat<N, T> inverse() const requires (N == 3)
		{
			const T det = determinant();
			LATTICE_ASSERT(det != 0, Math, "Cannot invert a singular matrix");
			const T invDet = 1 / det;

			return Mat<N, T>::fromRows(
				invDet * _columns[1].crossProduct(_columns[2]),
				invDet * _columns[2].crossProduct(_columns[0]),
				invDet * _columns[0].crossProduct(_columns[1])
			);
		}

		/// The inverse matrix, from the cofactors.
		/// @pre The determinant is not zero: use safeInverse() when it may be.
		[[nodiscard]] constexpr Mat<N, T> inverse() const requires (N == 4)
		{
			// M^-1 = (1 / det M) * (cofactor matrix)^T
			const T det = determinant();
			LATTICE_ASSERT(det != 0, Math, "Cannot invert a singular matrix");
			const T invDet = T(1) / det;

			Mat<N, T> result;
			for (std::size_t c = 0; c < N; ++c)
			{
				for (std::size_t r = 0; r < N; ++r)
				{
					// Checkerboard sign: + when row + column is even, - otherwise.
					const T sign = (c + r) % 2 == 0 ? T(1) : T(-1);

					// Transposed: element (row r, column c) of the inverse is the cofactor of
					// (row c, column r), so the minor removes column r and row c.
					result[c][r] = sign * minor(r, c).determinant() * invDet;
				}
			}
			return result;
		}

		/// Returns fallback when the matrix cannot be inverted (zero determinant),
		/// instead of the LATTICE_ASSERT of inverse(). For cases where a singular matrix is legitimate.
		[[nodiscard]] constexpr Mat safeInverse(const Mat& fallback) const noexcept
		{
			if (determinant() == T(0))
				return fallback;
			return inverse();
		}

		/// Translation by vec: the identity with vec in the last column.
		[[nodiscard]] static constexpr Mat<4, T> translation(Vec<3, T> vec) noexcept requires (N == 4)
		{
			return Mat<4, T>::fromRows(
				Vec<4,T>(1, 0, 0, vec[0]),
				Vec<4, T>(0, 1, 0, vec[1]),
				Vec<4, T>(0, 0, 1, vec[2]),
				Vec<4, T>(0, 0, 0, 1)

			);
		}

		/// Scale by vec along X, Y and Z.
		[[nodiscard]] static constexpr Mat<3, T> scaling(Vec<3, T> vec) noexcept requires (N == 3)
		{
			return Mat<3, T>::fromRows(
				Vec<3, T>(vec[0], 0, 0),
				Vec<3, T>(0, vec[1], 0),
				Vec<3, T>(0, 0, vec[2])
			);
		}

		/// Scale by vec along X, Y and Z, no translation.
		[[nodiscard]] static constexpr Mat<4, T> scaling(Vec<3, T> vec) noexcept requires (N == 4)
		{
			return Mat<4, T>::fromRows(
				Vec<4, T>(vec[0], 0, 0, 0),
				Vec<4, T>(0, vec[1], 0, 0),
				Vec<4, T>(0, 0, vec[2], 0),
				Vec<4, T>(0, 0, 0,      1)

			);
		}

		/// Rotation of angle radians about Z: X turns toward Y (ADR-0007, section 7).
		[[nodiscard]] static Mat rotationZ(T angle) noexcept
		{
			const T c = std::cos(angle);
			const T s = std::sin(angle);

			Mat result;
			result[0][0] = c;
			result[0][1] = s;
			result[1][0] = -s;
			result[1][1] = c;
			return result;
		}

		/// Rotation of angle radians about Y: Z turns toward X (ADR-0007, section 7).
		[[nodiscard]] static Mat rotationY(T angle) noexcept
		{
			const T c = std::cos(angle);
			const T s = std::sin(angle);

			Mat result;
			// About Y the plane turns from Z to X: Z goes to (s, 0, c), X goes to (c, 0, -s).
			result[0][0] = c;	// column 0 = where X goes
			result[0][2] = -s;
			result[2][0] = s;	// column 2 = where Z goes
			result[2][2] = c;
			return result;
		}

		/// Rotation of angle radians about X: Y turns toward Z (ADR-0007, section 7).
		[[nodiscard]] static Mat rotationX(T angle) noexcept
		{
			const T c = std::cos(angle);
			const T s = std::sin(angle);

			Mat result;
			result[1][1] = c;
			result[1][2] = s;
			result[2][1] = -s;
			result[2][2] = c;
			return result;
		}

		/// Rotation of angle radians about a unit axis (Rodrigues), same direction as rotationX/Y/Z.
		/// @pre `axis` is unit length.
		[[nodiscard]] static Mat rotationAxis(const Vec<3, T>& axis, T angle) noexcept
		{
			// Rodrigues: R = c*I + s*K + (1 - c) * k*k^T, with k the unit axis and K its cross-product matrix
			//     |  0 -z  y |
			// K = |  z  0 -x |   (K * v = k x v)
			//     | -y  x  0 |
			// Same convention as rotationX/Y/Z: about Z it gives exactly rotationZ.
			LATTICE_ASSERT(math::nearlyEqual(axis.squaredLength(), T(1)), Math, "Rotation axis must be unit length");

			const T c = std::cos(angle);
			const T s = std::sin(angle);
			const T t = T(1) - c;
			const T x = axis.x, y = axis.y, z = axis.z;

			Mat result;	// identity: in 4x4, column 3 and row 3 stay as they are
			// column 0 = where X goes
			result[0][0] = t * x * x + c;
			result[0][1] = t * x * y + s * z;
			result[0][2] = t * x * z - s * y;
			// column 1 = where Y goes
			result[1][0] = t * x * y - s * z;
			result[1][1] = t * y * y + c;
			result[1][2] = t * y * z + s * x;
			// column 2 = where Z goes
			result[2][0] = t * x * z + s * y;
			result[2][1] = t * y * z - s * x;
			result[2][2] = t * z * z + c;
			return result;
		}

		/// Perspective projection, left-handed, depth in [0, 1] with reversed-Z: greater means closer
		/// (ADR-0019, section 4). Distant depths land near 0, where a float is most precise.
		/// @param fovY Vertical field of view, in radians.
		/// @param aspect Width / height.
		/// @param nearZ Distance of the near plane, depth 1.
		/// @param farZ Distance of the far plane, depth 0.
		/// @pre `0 < fovY < pi`, `aspect > 0` and `0 < nearZ < farZ`.
		[[nodiscard]] static Mat perspective(T fovY, T aspect, T nearZ, T farZ) noexcept requires (N == 4)
		{
			// Outside these ranges the image is flipped, or depth leaves [0, 1].
			LATTICE_ASSERT(fovY > T(0) && fovY < std::numbers::pi_v<T>, Math, "Vertical field of view must be in (0, pi) radians");
			LATTICE_ASSERT(aspect > T(0), Math, "Aspect ratio must be positive");
			LATTICE_ASSERT(nearZ > T(0) && nearZ < farZ, Math, "Clip planes must satisfy 0 < near < far");

			const T ys = 1 / std::tan(fovY / 2);
			const T xs = ys / aspect;
			const T depthScale = nearZ / (nearZ - farZ);
			const T depthOffset = -depthScale * farZ;

			return Mat::fromRows(
				Vec<4, T>(xs,   0,  0,         0),
				Vec<4, T>(0,    ys, 0,         0),
				Vec<4, T>(0,    0, depthScale, depthOffset),
				Vec<4, T>(0,    0, 1,          0)
			);
		}

		/// Orthographic projection of the box [left, right] x [bottom, top] x [nearZ, farZ], depth in [0, 1]
		/// with reversed-Z: 1 at nearZ, 0 at farZ (ADR-0019, section 4).
		/// @pre `left != right`, `bottom != top` and `nearZ < farZ`.
		[[nodiscard]] static Mat orthographic(T left, T right, T bottom, T top, T nearZ, T farZ) noexcept requires (N == 4)
		{
			// No division by the distance here: nearZ may be 0 or negative. Swapping left/right or
			// bottom/top only mirrors the image (sometimes on purpose); equal values divide by zero.
			LATTICE_ASSERT(left != right, Math, "Orthographic box must have a non-zero width");
			LATTICE_ASSERT(bottom != top, Math, "Orthographic box must have a non-zero height");
			LATTICE_ASSERT(nearZ < farZ, Math, "Clip planes must satisfy near < far");

			return Mat::fromRows(
				Vec<4, T>(2 / (right - left), 0,                  0,                  -(right + left) / (right - left)),
				Vec<4, T>(0,                  2 / (top - bottom), 0,                  -(top + bottom) / (top - bottom)),
				Vec<4, T>(0,                  0,                  -1 / (farZ - nearZ), farZ / (farZ - nearZ)),
				Vec<4, T>(0,                  0,                  0,                  1)
			);
		}

		/// View matrix: the camera at eye looks along +Z of view space toward target, +X on its right,
		/// +Y up (left-handed, ADR-0007). It is the inverse of the camera's world matrix, whose columns
		/// are right, camUp, forward and eye: the transposed rotation, then the translation by -eye.
		/// up only needs to be roughly up: neither unit length nor perpendicular to the view direction.
		[[nodiscard]] static Mat lookAt(const Vec<3, T>& eye, const Vec<3, T>& target, const Vec<3, T>& up) noexcept
			requires (N == 4)
		{
			LATTICE_ASSERT(eye != target, Math, "lookAt: eye and target must be different");
			const Vec<3, T> forward = (target - eye).normalisedCopy();

			// Left-handed: Y x Z = X, so up x forward points to the right.
			const Vec<3, T> side = up.crossProduct(forward);
			// |up x forward|^2 = |up|^2 * sin^2(angle): relative test, up need not be unit length.
			LATTICE_ASSERT(side.squaredLength() > defaultEpsilon<T> * up.squaredLength(), Math,
				"lookAt: up must not be zero or parallel to the view direction");
			const Vec<3, T> right = side.normalisedCopy();

			// Z x X = Y. Both are unit length and perpendicular: camUp is already unit length.
			const Vec<3, T> camUp = forward.crossProduct(right);

			return Mat::fromRows(
				Vec<4, T>(right.x,   right.y,   right.z,   -right.dotProduct(eye)),
				Vec<4, T>(camUp.x,   camUp.y,   camUp.z,   -camUp.dotProduct(eye)),
				Vec<4, T>(forward.x, forward.y, forward.z, -forward.dotProduct(eye)),
				Vec<4, T>(0,         0,         0,         1));
		}

	private:
		// The default constructor gives the identity: ZERO has to be built explicitly.
		[[nodiscard]] static constexpr Mat makeZero() noexcept
		{
			Mat result;
			for (std::size_t c = 0; c < N; ++c)
				result[c] = Vec<N, T>();
			return result;
		}

		// The 3x3 matrix left once column skipCol and row skipRow are removed.
		[[nodiscard]] constexpr Mat<3, T> minor(std::size_t skipCol, std::size_t skipRow) const noexcept
			requires (N == 4)
		{
			Mat<3, T> result;
			std::size_t destCol = 0;	// where to write in the minor, separate from c
			for (std::size_t c = 0; c < 4; ++c)
			{
				if (c == skipCol)
					continue;

				std::size_t destRow = 0;	// same for rows, separate from r
				for (std::size_t r = 0; r < 4; ++r)
				{
					if (r == skipRow)
						continue;
					result[destCol][destRow] = _columns[c][r];
					++destRow;
				}
				++destCol;
			}
			return result;
		}

		std::array<Vec<N, T>, N> _columns;

	};

	// ---- Constants ----------------------------------------------------------------

	/// @cond
	template<std::size_t N, typename T> const Mat<N, T> Mat<N, T>::IDENTITY{};
	// makeZero is private, but the initializer of a static member belongs to the class.
	template<std::size_t N, typename T> const Mat<N, T> Mat<N, T>::ZERO = Mat<N, T>::makeZero();
	/// @endcond

	// ---- Printing -----------------------------------------------------------------

	/// Row by row, as written in mathematics, whatever the storage (ADR-0008, section 9):
	/// Mat3((1, 0, 0), (0, 1, 0), (0, 0, 1)). Also used by GoogleTest to print failures.
	template<std::size_t N, typename T>
	std::ostream& operator<<(std::ostream& os, const Mat<N, T>& m)
	{
		os << "Mat" << N << '(';
		for (std::size_t r = 0; r < N; ++r) {
			os << (r > 0 ? ", (" : "(");
			for (std::size_t c = 0; c < N; ++c)
				os << (c > 0 ? ", " : "") << m[c][r];
			os << ')';
		}
		return os << ')';
	}

	using Mat3 = Mat<3, float>;	///< the usual 3x3 matrix: rotations, normals
	using Mat3d = Mat<3, double>;	///< double precision
	using Mat4 = Mat<4, float>;	///< the usual 4x4 matrix: transforms, projections
	using Mat4d = Mat<4, double>;	///< double precision
}

/// std::format support, so matrices can be logged. The format spec applies to each element:
/// "{:.1f}" gives Mat3((1.0, 0.0, 0.0), ...).
template<std::size_t N, typename T>
struct std::formatter<lattice::math::Mat<N, T>, char> : std::formatter<T, char> {
	/// Writes the matrix row by row, each element with the format spec.
	template<typename FormatContext>
	auto format(const lattice::math::Mat<N, T>& m, FormatContext& ctx) const
	{
		auto out = std::format_to(ctx.out(), "Mat{}(", N);
		for (std::size_t r = 0; r < N; ++r) {
			out = std::format_to(out, "{}(", r > 0 ? ", " : "");
			for (std::size_t c = 0; c < N; ++c) {
				if (c > 0)
					out = std::format_to(out, ", ");
				ctx.advance_to(out);
				out = std::formatter<T, char>::format(m[c][r], ctx);
			}
			out = std::format_to(out, ")");
		}
		return std::format_to(out, ")");
	}
};

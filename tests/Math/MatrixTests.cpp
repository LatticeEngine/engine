#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <format>
#include <numbers>
#include <sstream>
#include <type_traits>

#include "Math/Matrix.h"

// Tests written step by step, following ADR-0008. Each section matches a step of
// the implementation; new sections are added as the matrix type grows.

namespace {
	using lattice::math::Mat;
	using lattice::math::Vec3;
	using lattice::math::Vec4;

	// The ADR-0008 aliases. They also keep commas out of the gtest macros.
	using lattice::math::Mat3;
	using lattice::math::Mat4;

	// A matrix with nine different values, none symmetric: any mix-up between rows and
	// columns, or between two elements, changes the result.
	Mat3 distinctValues()
	{
		return Mat3::fromColumns(Vec3(1, 2, 3), Vec3(4, 5, 6), Vec3(7, 8, 9));
	}

	// Checks that m is the identity: 1 on the diagonal, 0 everywhere else.
	// Reads through a const reference, as most code will.
	template<std::size_t N, typename T>
	void expectIdentity(const Mat<N, T>& m)
	{
		for (std::size_t c = 0; c < N; ++c)
			for (std::size_t r = 0; r < N; ++r)
				EXPECT_EQ(m[c][r], c == r ? T(1) : T(0)) << "column " << c << ", row " << r;
	}
}

// ---- Memory layout (ADR-0008, section 2) -----------------------------------------
// Checked at compile time: the matrix must be copyable to the GPU as is.

static_assert(sizeof(Mat<3, float>) == 9 * sizeof(float));
static_assert(sizeof(Mat<4, float>) == 16 * sizeof(float));
static_assert(sizeof(Mat<4, double>) == 16 * sizeof(double));
static_assert(std::is_trivially_copyable_v<Mat<4, float>>);
static_assert(std::is_standard_layout_v<Mat<4, float>>);

// Aliases (ADR-0008, section 1).
static_assert(std::is_same_v<lattice::math::Mat3, Mat<3, float>>);
static_assert(std::is_same_v<lattice::math::Mat4, Mat<4, float>>);
static_assert(std::is_same_v<lattice::math::Mat3d, Mat<3, double>>);
static_assert(std::is_same_v<lattice::math::Mat4d, Mat<4, double>>);

// ---- constexpr (wherever possible, as for the vectors: ADR-0009) ----------------------
// Evaluated by the compiler: if one of these operations stops being constexpr, the build fails.

static_assert(Mat3() == Mat3());
static_assert(Mat3()[1][1] == 1.0f && Mat3()[0][1] == 0.0f);
static_assert(Mat3::fromColumns(Vec3(1, 2, 3), Vec3(4, 5, 6), Vec3(7, 8, 9))[1] == Vec3(4, 5, 6));
static_assert(Mat3::fromRows(Vec3(1, 2, 3), Vec3(4, 5, 6), Vec3(7, 8, 9))[1] == Vec3(2, 5, 8));
static_assert(Mat3() * Vec3(1, 2, 3) == Vec3(1, 2, 3));
static_assert(Mat4().nearlyEqual(Mat4()));

// ---- Default construction (ADR-0008, section 4) -----------------------------------

TEST(Mat, DefaultConstructionIsIdentity3)
{
	expectIdentity(Mat<3, float>());
}

TEST(Mat, DefaultConstructionIsIdentity4)
{
	expectIdentity(Mat<4, float>());
}

TEST(Mat, DefaultConstructionIsIdentityInDouble)
{
	expectIdentity(Mat<4, double>());
}

// ---- Element access (ADR-0008, section 3) -------------------------------------------
// m[c] is column c, so an element is m[col][row], as in GLSL and HLSL.

TEST(Mat, IndexReturnsAColumn)
{
	Mat<3, float> m;

	EXPECT_EQ(m[0], Vec3(1, 0, 0));
	EXPECT_EQ(m[1], Vec3(0, 1, 0));
	EXPECT_EQ(m[2], Vec3(0, 0, 1));
}

TEST(Mat, WritingThroughIndexChangesTheMatrix)
{
	// m[c] must return a reference: writing into a copy would be silently lost.
	Mat<3, float> m;
	m[0][1] = 5.0f;

	EXPECT_EQ(m[0][1], 5.0f);
}

TEST(Mat, WritingAColumnChangesOnlyThatColumn)
{
	Mat<4, float> m;
	m[3] = Vec4(1, 2, 3, 1);

	EXPECT_EQ(m[3], Vec4(1, 2, 3, 1));
	EXPECT_EQ(m[0], Vec4(1, 0, 0, 0));
	EXPECT_EQ(m[1], Vec4(0, 1, 0, 0));
	EXPECT_EQ(m[2], Vec4(0, 0, 1, 0));
}

TEST(Mat, ConstMatrixCanBeRead)
{
	const Mat<3, float> m;

	EXPECT_EQ(m[1][1], 1.0f);
	// Reading must not allow writing: the const operator[] returns a const reference.
	static_assert(std::is_const_v<std::remove_reference_t<decltype(m[0])>>);
}

// ---- Construction from vectors (ADR-0008, section 4) --------------------------------
// fromColumns and fromRows are static factories taking N vectors of size N.

TEST(Mat, FromColumnsPlacesEachVectorAsAColumn)
{
	Mat3 m = Mat3::fromColumns(Vec3(1, 2, 3), Vec3(4, 5, 6), Vec3(7, 8, 9));

	EXPECT_EQ(m[0], Vec3(1, 2, 3));
	EXPECT_EQ(m[1], Vec3(4, 5, 6));
	EXPECT_EQ(m[2], Vec3(7, 8, 9));
}

TEST(Mat, FromColumnsIn4D)
{
	Mat4 m = Mat4::fromColumns(
		Vec4(1, 2, 3, 4), Vec4(5, 6, 7, 8), Vec4(9, 10, 11, 12), Vec4(13, 14, 15, 16));

	EXPECT_EQ(m[0], Vec4(1, 2, 3, 4));
	EXPECT_EQ(m[1], Vec4(5, 6, 7, 8));
	EXPECT_EQ(m[2], Vec4(9, 10, 11, 12));
	EXPECT_EQ(m[3], Vec4(13, 14, 15, 16));
}

TEST(Mat, FromRowsPlacesEachVectorAsARow)
{
	// Typed as written in a textbook:
	//   | 1 2 3 |
	//   | 4 5 6 |
	//   | 7 8 9 |
	Mat3 m = Mat3::fromRows(Vec3(1, 2, 3), Vec3(4, 5, 6), Vec3(7, 8, 9));

	// Row r, column c is m[c][r].
	EXPECT_EQ(m[0][0], 1.0f);
	EXPECT_EQ(m[1][0], 2.0f);
	EXPECT_EQ(m[2][0], 3.0f);
	EXPECT_EQ(m[0][1], 4.0f);
	EXPECT_EQ(m[1][1], 5.0f);
	EXPECT_EQ(m[2][1], 6.0f);
	EXPECT_EQ(m[0][2], 7.0f);
	EXPECT_EQ(m[1][2], 8.0f);
	EXPECT_EQ(m[2][2], 9.0f);
}

TEST(Mat, FromRowsIn4D)
{
	Mat4 m = Mat4::fromRows(
		Vec4(1, 2, 3, 4), Vec4(5, 6, 7, 8), Vec4(9, 10, 11, 12), Vec4(13, 14, 15, 16));

	// The last column of a textbook 4x4 matrix holds the translation: 4, 8, 12, 16.
	EXPECT_EQ(m[3][0], 4.0f);
	EXPECT_EQ(m[3][1], 8.0f);
	EXPECT_EQ(m[3][2], 12.0f);
	EXPECT_EQ(m[3][3], 16.0f);
	EXPECT_EQ(m[0][3], 13.0f);
}

TEST(Mat, FromColumnsOfTheUnitAxesIsIdentity)
{
	expectIdentity(Mat3::fromColumns(Vec3::UNIT_X, Vec3::UNIT_Y, Vec3::UNIT_Z));
	expectIdentity(Mat3::fromRows(Vec3::UNIT_X, Vec3::UNIT_Y, Vec3::UNIT_Z));
}

// ---- Exact comparison (ADR-0008, section 5) -------------------------------------------

TEST(Mat, EqualMatricesCompareEqual)
{
	EXPECT_EQ(distinctValues(), distinctValues());
	EXPECT_EQ(Mat3(), Mat3());
	EXPECT_EQ(Mat4(), Mat4());
}

TEST(Mat, ADifferenceInAnyElementMakesThemDifferent)
{
	// Every element is checked, not only the first column or the diagonal.
	for (std::size_t c = 0; c < 3; ++c) {
		for (std::size_t r = 0; r < 3; ++r) {
			Mat3 m = distinctValues();
			m[c][r] += 1.0f;

			EXPECT_NE(m, distinctValues()) << "column " << c << ", row " << r;
			EXPECT_FALSE(m == distinctValues()) << "column " << c << ", row " << r;
		}
	}
}

TEST(Mat, ComparisonIsExact)
{
	// No hidden tolerance in operator==: that is nearlyEqual's job.
	Mat3 m = distinctValues();
	m[1][1] += 1e-5f;

	EXPECT_NE(m, distinctValues());
}

TEST(Mat, ComparisonWorksOnConstMatrices)
{
	const Mat3 a = distinctValues();
	const Mat3 b = distinctValues();

	EXPECT_TRUE(a == b);
	EXPECT_FALSE(a != b);
}

// ---- Approximate comparison (ADR-0008, section 5) ---------------------------------------
// Same default epsilon as the vectors (1e-5), and an overload with an explicit epsilon.

TEST(Mat, NearlyEqualToleratesRoundingErrors)
{
	Mat3 m = distinctValues();
	m[2][0] += 1e-6f;

	EXPECT_TRUE(m.nearlyEqual(distinctValues()));
	EXPECT_TRUE(distinctValues().nearlyEqual(m));
}

TEST(Mat, NearlyEqualRejectsRealDifferences)
{
	for (std::size_t c = 0; c < 3; ++c) {
		for (std::size_t r = 0; r < 3; ++r) {
			Mat3 m = distinctValues();
			m[c][r] += 0.1f;

			EXPECT_FALSE(m.nearlyEqual(distinctValues())) << "column " << c << ", row " << r;
		}
	}
}

TEST(Mat, NearlyEqualWithACustomEpsilon)
{
	Mat4 m;
	m[3][3] += 0.1f;

	EXPECT_FALSE(m.nearlyEqual(Mat4()));
	EXPECT_TRUE(m.nearlyEqual(Mat4(), 0.2f));
}

TEST(Mat, NearlyEqualWorksOnConstMatrices)
{
	const Mat3 a = distinctValues();
	const Mat3 b = distinctValues();

	EXPECT_TRUE(a.nearlyEqual(b));
	EXPECT_TRUE(a.nearlyEqual(b, 0.0f));
}

// ---- Matrix * vector (ADR-0008, section 5) -----------------------------------------------
// M * v transforms a column vector (ADR-0007, section 2). The result has the same size.

static_assert(std::is_same_v<decltype(Mat3() * Vec3()), Vec3>);
static_assert(std::is_same_v<decltype(Mat4() * Vec4()), Vec4>);

TEST(Mat, IdentityTimesVectorIsTheVector)
{
	EXPECT_EQ(Mat3() * Vec3(1, -2, 3), Vec3(1, -2, 3));
	EXPECT_EQ(Mat4() * Vec4(1, -2, 3, 1), Vec4(1, -2, 3, 1));
}

TEST(Mat, MatrixTimesZeroIsZero)
{
	EXPECT_EQ(distinctValues() * Vec3::ZERO, Vec3::ZERO);
}

TEST(Mat, ProductOfATextbookMatrix)
{
	//   | 1 2 3 |   | 1 |   | 1*1 + 2*2 + 3*3 |   | 14 |
	//   | 4 5 6 | * | 2 | = | 4*1 + 5*2 + 6*3 | = | 32 |
	//   | 7 8 9 |   | 3 |   | 7*1 + 8*2 + 9*3 |   | 50 |
	Mat3 m = Mat3::fromRows(Vec3(1, 2, 3), Vec3(4, 5, 6), Vec3(7, 8, 9));

	EXPECT_EQ(m * Vec3(1, 2, 3), Vec3(14, 32, 50));
}

TEST(Mat, ProductDoesNotMixUpRowsAndColumns)
{
	// Same numbers, given as columns this time: the matrix is the transpose of the
	// previous one, so the result must differ. A row/column mix-up swaps the two results.
	Mat3 m = Mat3::fromColumns(Vec3(1, 2, 3), Vec3(4, 5, 6), Vec3(7, 8, 9));

	EXPECT_EQ(m * Vec3(1, 2, 3), Vec3(30, 36, 42));
}

TEST(Mat, EachUnitAxisIsSentToAColumn)
{
	// Column c of a matrix is where it sends the c-th axis.
	Mat3 m = distinctValues();

	EXPECT_EQ(m * Vec3::UNIT_X, m[0]);
	EXPECT_EQ(m * Vec3::UNIT_Y, m[1]);
	EXPECT_EQ(m * Vec3::UNIT_Z, m[2]);
}

TEST(Mat, ProductIsLinear)
{
	Mat3 m = distinctValues();
	Vec3 a(1, -2, 3);
	Vec3 b(4, 5, -6);

	EXPECT_EQ(m * (a + b), m * a + m * b);
	EXPECT_EQ(m * (2.0f * a), 2.0f * (m * a));
}

TEST(Mat, Product4DMovesPointsButNotDirections)
{
	// A textbook translation by (10, 20, 30): the translation sits in the last column.
	Mat4 m = Mat4::fromRows(
		Vec4(1, 0, 0, 10),
		Vec4(0, 1, 0, 20),
		Vec4(0, 0, 1, 30),
		Vec4(0, 0, 0, 1));

	// A point (w = 1) is moved...
	EXPECT_EQ(m * Vec4(1, 2, 3, 1), Vec4(11, 22, 33, 1));
	// ...a direction (w = 0) is not.
	EXPECT_EQ(m * Vec4(1, 2, 3, 0), Vec4(1, 2, 3, 0));
}

TEST(Mat, ProductInDouble)
{
	Mat<3, double> m = Mat<3, double>::fromRows(
		lattice::math::Vec3d(1, 2, 3),
		lattice::math::Vec3d(4, 5, 6),
		lattice::math::Vec3d(7, 8, 9));

	EXPECT_EQ(m * lattice::math::Vec3d(1, 2, 3), lattice::math::Vec3d(14, 32, 50));
}

TEST(Mat, ProductWorksOnConstOperands)
{
	const Mat3 m = distinctValues();
	const Vec3 v(1, 2, 3);

	EXPECT_EQ(m * v, Vec3(30, 36, 42));
}

// ---- Matrix * matrix (ADR-0008, section 5; ADR-0007, section 4) ---------------------------
// (A * B) * v == A * (B * v): B is applied first, then A.

namespace {
	//   | 1 2 3 |
	//   | 4 5 6 |
	//   | 7 8 9 |
	Mat3 textbookA()
	{
		return Mat3::fromRows(Vec3(1, 2, 3), Vec3(4, 5, 6), Vec3(7, 8, 9));
	}

	//   | 9 8 7 |
	//   | 6 5 4 |
	//   | 3 2 1 |
	Mat3 textbookB()
	{
		return Mat3::fromRows(Vec3(9, 8, 7), Vec3(6, 5, 4), Vec3(3, 2, 1));
	}

	Mat4 translation(float x, float y, float z)
	{
		return Mat4::fromRows(
			Vec4(1, 0, 0, x),
			Vec4(0, 1, 0, y),
			Vec4(0, 0, 1, z),
			Vec4(0, 0, 0, 1));
	}

	Mat4 uniformScale(float s)
	{
		return Mat4::fromRows(
			Vec4(s, 0, 0, 0),
			Vec4(0, s, 0, 0),
			Vec4(0, 0, s, 0),
			Vec4(0, 0, 0, 1));
	}
}

static_assert(std::is_same_v<decltype(Mat3() * Mat3()), Mat3>);
static_assert(std::is_same_v<decltype(Mat4() * Mat4()), Mat4>);
static_assert(Mat3() * Mat3() == Mat3());	// constexpr

TEST(Mat, IdentityIsNeutralOnBothSides)
{
	EXPECT_EQ(Mat3() * textbookA(), textbookA());
	EXPECT_EQ(textbookA() * Mat3(), textbookA());
	EXPECT_EQ(Mat4() * translation(1, 2, 3), translation(1, 2, 3));
	EXPECT_EQ(translation(1, 2, 3) * Mat4(), translation(1, 2, 3));
}

TEST(Mat, ProductOfTextbookMatrices)
{
	// Element (row i, column j) = row i of A . column j of B.
	// Row 0, column 0: 1*9 + 2*6 + 3*3 = 30.
	Mat3 expected = Mat3::fromRows(Vec3(30, 24, 18), Vec3(84, 69, 54), Vec3(138, 114, 90));

	EXPECT_EQ(textbookA() * textbookB(), expected);
}

TEST(Mat, ProductIsNotCommutative)
{
	Mat3 ba = Mat3::fromRows(Vec3(90, 114, 138), Vec3(54, 69, 84), Vec3(18, 24, 30));

	EXPECT_EQ(textbookB() * textbookA(), ba);
	EXPECT_NE(textbookA() * textbookB(), textbookB() * textbookA());
}

TEST(Mat, ProductAppliesTheRightOperandFirst)
{
	// The composition rule of ADR-0007, section 4.
	Vec3 v(1, -2, 3);

	EXPECT_EQ((textbookA() * textbookB()) * v, textbookA() * (textbookB() * v));
	EXPECT_EQ((textbookB() * textbookA()) * v, textbookB() * (textbookA() * v));
}

TEST(Mat, ProductIsAssociative)
{
	Mat3 a = textbookA();
	Mat3 b = textbookB();
	Mat3 c = Mat3::fromRows(Vec3(1, 0, 2), Vec3(-1, 3, 0), Vec3(0, 1, -2));

	EXPECT_EQ((a * b) * c, a * (b * c));
}

TEST(Mat, TranslationsAddUp)
{
	EXPECT_EQ(translation(10, 20, 30) * translation(1, 2, 3), translation(11, 22, 33));
}

TEST(Mat, ScaleThenTranslateIsNotTranslateThenScale)
{
	// W = T * S scales first, then translates (ADR-0007, section 4).
	Vec4 point(1, 1, 1, 1);
	Mat4 t = translation(10, 20, 30);
	Mat4 s = uniformScale(2);

	EXPECT_EQ((t * s) * point, Vec4(12, 22, 32, 1));	// (2, 2, 2) then + (10, 20, 30)
	EXPECT_EQ((s * t) * point, Vec4(22, 42, 62, 1));	// (11, 21, 31) then * 2
}

TEST(Mat, CompoundProduct)
{
	Mat3 m = textbookA();
	m *= textbookB();

	EXPECT_EQ(m, textbookA() * textbookB());
}

TEST(Mat, CompoundProductReturnsTheMatrix)
{
	Mat3 m;
	static_assert(std::is_same_v<decltype(m *= m), Mat3&>);

	EXPECT_EQ(&(m *= textbookA()), &m);
}

TEST(Mat, CompoundProductWithItself)
{
	// Aliasing: the right operand is the matrix being modified. Its columns must not be
	// overwritten while they are still needed.
	Mat3 m = textbookA();
	m *= m;

	EXPECT_EQ(m, Mat3::fromRows(Vec3(30, 36, 42), Vec3(66, 81, 96), Vec3(102, 126, 150)));
}

TEST(Mat, MatrixProductWorksOnConstOperands)
{
	const Mat3 a = textbookA();
	const Mat3 b = textbookB();

	EXPECT_EQ(a * b, textbookA() * textbookB());
}

TEST(Mat, MatrixProductInDouble)
{
	using lattice::math::Mat3d;
	using lattice::math::Vec3d;

	Mat3d a = Mat3d::fromRows(Vec3d(1, 2, 3), Vec3d(4, 5, 6), Vec3d(7, 8, 9));
	Mat3d b = Mat3d::fromRows(Vec3d(9, 8, 7), Vec3d(6, 5, 4), Vec3d(3, 2, 1));

	EXPECT_EQ(a * b, Mat3d::fromRows(Vec3d(30, 24, 18), Vec3d(84, 69, 54), Vec3d(138, 114, 90)));
}

// ---- Transpose (ADR-0008, section 5) ----------------------------------------------------
// transposed() returns a new matrix; the matrix itself is not modified.

static_assert(std::is_same_v<decltype(Mat3().transposed()), Mat3>);
static_assert(Mat4().transposed() == Mat4());	// constexpr

TEST(Mat, TransposeOfIdentityIsIdentity)
{
	expectIdentity(Mat3().transposed());
	expectIdentity(Mat4().transposed());
}

TEST(Mat, TransposeSwapsRowsAndColumns)
{
	Mat3 m = distinctValues();
	Mat3 t = m.transposed();

	for (std::size_t c = 0; c < 3; ++c)
		for (std::size_t r = 0; r < 3; ++r)
			EXPECT_EQ(t[c][r], m[r][c]) << "column " << c << ", row " << r;
}

TEST(Mat, TransposeSwapsRowsAndColumnsIn4D)
{
	Mat4 m = Mat4::fromColumns(
		Vec4(1, 2, 3, 4), Vec4(5, 6, 7, 8), Vec4(9, 10, 11, 12), Vec4(13, 14, 15, 16));
	Mat4 t = m.transposed();

	for (std::size_t c = 0; c < 4; ++c)
		for (std::size_t r = 0; r < 4; ++r)
			EXPECT_EQ(t[c][r], m[r][c]) << "column " << c << ", row " << r;
}

TEST(Mat, TransposeTurnsRowsIntoColumns)
{
	Vec3 a(1, 2, 3);
	Vec3 b(4, 5, 6);
	Vec3 c(7, 8, 9);

	EXPECT_EQ(Mat3::fromRows(a, b, c).transposed(), Mat3::fromColumns(a, b, c));
	EXPECT_EQ(Mat3::fromColumns(a, b, c).transposed(), Mat3::fromRows(a, b, c));
}

TEST(Mat, TransposingTwiceGivesTheMatrixBack)
{
	EXPECT_EQ(distinctValues().transposed().transposed(), distinctValues());
	EXPECT_EQ(translation(1, 2, 3).transposed().transposed(), translation(1, 2, 3));
}

TEST(Mat, TransposeDoesNotModifyTheMatrix)
{
	const Mat3 m = distinctValues();
	Mat3 t = m.transposed();

	EXPECT_EQ(m, distinctValues());
	EXPECT_NE(t, m);
}

TEST(Mat, TransposeMovesTheTranslationToTheLastRow)
{
	Mat4 t = translation(10, 20, 30).transposed();

	EXPECT_EQ(t[0][3], 10.0f);
	EXPECT_EQ(t[1][3], 20.0f);
	EXPECT_EQ(t[2][3], 30.0f);
	EXPECT_EQ(t[3], Vec4(0, 0, 0, 1));
}

TEST(Mat, TransposeOfAProductReversesTheOrder)
{
	// (A * B)^T == B^T * A^T
	Mat3 a = textbookA();
	Mat3 b = textbookB();

	EXPECT_EQ((a * b).transposed(), b.transposed() * a.transposed());
}

// ---- Determinant (ADR-0008, section 5) --------------------------------------------------

namespace {
	//   |  2 -3  1 |
	//   |  2  0 -1 |   determinant 49
	//   |  1  4  5 |
	Mat3 det49()
	{
		return Mat3::fromRows(Vec3(2, -3, 1), Vec3(2, 0, -1), Vec3(1, 4, 5));
	}

	//   |  1  0  2 |
	//   | -1  3  0 |   determinant -8
	//   |  0  1 -2 |
	Mat3 detMinus8()
	{
		return Mat3::fromRows(Vec3(1, 0, 2), Vec3(-1, 3, 0), Vec3(0, 1, -2));
	}

	//   | 1 0 2 -1 |
	//   | 3 0 0  5 |   determinant 30
	//   | 2 1 4 -3 |
	//   | 1 0 5  0 |
	Mat4 det30()
	{
		return Mat4::fromRows(
			Vec4(1, 0, 2, -1),
			Vec4(3, 0, 0, 5),
			Vec4(2, 1, 4, -3),
			Vec4(1, 0, 5, 0));
	}
}

static_assert(std::is_same_v<decltype(Mat3().determinant()), float>);
static_assert(std::is_same_v<decltype(lattice::math::Mat4d().determinant()), double>);
static_assert(Mat3().determinant() == 1.0f);	// constexpr
static_assert(Mat4().determinant() == 1.0f);

TEST(Mat, DeterminantOfIdentityIsOne)
{
	EXPECT_FLOAT_EQ(Mat3().determinant(), 1.0f);
	EXPECT_FLOAT_EQ(Mat4().determinant(), 1.0f);
}

TEST(Mat, DeterminantOfKnownMatrices)
{
	EXPECT_FLOAT_EQ(det49().determinant(), 49.0f);
	EXPECT_FLOAT_EQ(detMinus8().determinant(), -8.0f);
	EXPECT_FLOAT_EQ(det30().determinant(), 30.0f);
}

TEST(Mat, DeterminantOfADiagonalMatrixIsTheProductOfItsDiagonal)
{
	Mat3 m3 = Mat3::fromRows(Vec3(2, 0, 0), Vec3(0, 3, 0), Vec3(0, 0, 4));
	Mat4 m4 = Mat4::fromRows(Vec4(2, 0, 0, 0), Vec4(0, 3, 0, 0), Vec4(0, 0, 4, 0), Vec4(0, 0, 0, 5));

	EXPECT_FLOAT_EQ(m3.determinant(), 24.0f);
	EXPECT_FLOAT_EQ(m4.determinant(), 120.0f);
}

TEST(Mat, DeterminantOfASingularMatrixIsZero)
{
	// Rows 1..9: the middle row is the average of the two others.
	EXPECT_FLOAT_EQ(textbookA().determinant(), 0.0f);
	// Two equal columns.
	EXPECT_FLOAT_EQ(Mat3::fromColumns(Vec3(1, 2, 3), Vec3(1, 2, 3), Vec3(0, 1, 5)).determinant(), 0.0f);
	// A zero column.
	Mat4 m;
	m[2] = Vec4::ZERO;
	EXPECT_FLOAT_EQ(m.determinant(), 0.0f);
}

TEST(Mat, SwappingTwoColumnsNegatesTheDeterminant)
{
	Mat3 m = det49();
	Mat3 swapped = Mat3::fromColumns(m[1], m[0], m[2]);

	EXPECT_FLOAT_EQ(swapped.determinant(), -49.0f);
}

TEST(Mat, DeterminantOfTransposeIsTheSame)
{
	EXPECT_FLOAT_EQ(det49().transposed().determinant(), 49.0f);
	EXPECT_FLOAT_EQ(det30().transposed().determinant(), 30.0f);
}

TEST(Mat, DeterminantOfAProductIsTheProductOfDeterminants)
{
	EXPECT_FLOAT_EQ((det49() * detMinus8()).determinant(), 49.0f * -8.0f);
	EXPECT_FLOAT_EQ((det30() * uniformScale(2)).determinant(), 30.0f * 8.0f);
}

TEST(Mat, DeterminantOfTransforms)
{
	// A translation keeps volumes, a uniform scale by 2 multiplies them by 2^3.
	EXPECT_FLOAT_EQ(translation(10, 20, 30).determinant(), 1.0f);
	EXPECT_FLOAT_EQ(uniformScale(2).determinant(), 8.0f);
}

TEST(Mat, DeterminantWorksOnConstMatrices)
{
	const Mat3 m = det49();

	EXPECT_FLOAT_EQ(m.determinant(), 49.0f);
}

// ---- Inverse (ADR-0008, section 5) ----------------------------------------------------------
// inverse() returns a new matrix and requires an invertible matrix: a zero determinant is
// caught by LATTICE_ASSERT in Debug (not tested here: it would stop the test run).
// safeInverse(fallback) returns fallback for a singular matrix instead.

namespace {
	// Floating-point results are compared with a tolerance: the inverse is never exact.
	template<std::size_t N, typename T>
	void expectNearlyIdentity(const Mat<N, T>& m, T epsilon)
	{
		for (std::size_t c = 0; c < N; ++c)
			for (std::size_t r = 0; r < N; ++r)
				EXPECT_NEAR(m[c][r], c == r ? T(1) : T(0), epsilon) << "column " << c << ", row " << r;
	}
}

static_assert(std::is_same_v<decltype(Mat3().inverse()), Mat3>);
static_assert(std::is_same_v<decltype(Mat4().inverse()), Mat4>);
static_assert(Mat3().inverse() == Mat3());	// constexpr
static_assert(Mat4().inverse() == Mat4());

TEST(Mat, InverseOfIdentityIsIdentity)
{
	expectIdentity(Mat3().inverse());
	expectIdentity(Mat4().inverse());
}

TEST(Mat, InverseOfADiagonalMatrixInvertsItsDiagonal)
{
	// Powers of two: the expected values are exact in floating point.
	Mat3 m = Mat3::fromRows(Vec3(2, 0, 0), Vec3(0, 4, 0), Vec3(0, 0, 8));

	EXPECT_EQ(m.inverse(), Mat3::fromRows(Vec3(0.5f, 0, 0), Vec3(0, 0.25f, 0), Vec3(0, 0, 0.125f)));
}

TEST(Mat, InverseOfAKnownMatrix)
{
	//   | 1 2 0 |^-1   | 1 -2 0 |
	//   | 0 1 0 |    = | 0  1 0 |
	//   | 0 0 1 |      | 0  0 1 |
	Mat3 shear = Mat3::fromRows(Vec3(1, 2, 0), Vec3(0, 1, 0), Vec3(0, 0, 1));
	Mat3 expected = Mat3::fromRows(Vec3(1, -2, 0), Vec3(0, 1, 0), Vec3(0, 0, 1));

	EXPECT_TRUE(shear.inverse().nearlyEqual(expected));
}

TEST(Mat, MatrixTimesItsInverseIsIdentity3)
{
	for (const Mat3& m : { det49(), detMinus8(), det49() * detMinus8() }) {
		expectNearlyIdentity(m * m.inverse(), 1e-5f);
		expectNearlyIdentity(m.inverse() * m, 1e-5f);
	}
}

TEST(Mat, MatrixTimesItsInverseIsIdentity4)
{
	expectNearlyIdentity(det30() * det30().inverse(), 1e-5f);
	expectNearlyIdentity(det30().inverse() * det30(), 1e-5f);
}

TEST(Mat, InverseOfATranslationGoesBack)
{
	EXPECT_TRUE(translation(10, 20, 30).inverse().nearlyEqual(translation(-10, -20, -30)));
}

TEST(Mat, InverseOfAScaleDivides)
{
	EXPECT_TRUE(uniformScale(2).inverse().nearlyEqual(uniformScale(0.5f)));
}

TEST(Mat, InverseUndoesATransform)
{
	// Typical use: going from world space back to an object's local space.
	Mat4 world = translation(10, 20, 30) * uniformScale(2);
	Vec4 local(1, -2, 3, 1);

	EXPECT_TRUE((world.inverse() * (world * local)).nearlyEqual(local));
}

TEST(Mat, InverseOfInverseGivesTheMatrixBack)
{
	EXPECT_TRUE(det49().inverse().inverse().nearlyEqual(det49()));
	EXPECT_TRUE(det30().inverse().inverse().nearlyEqual(det30(), 1e-4f));
}

TEST(Mat, InverseOfAProductReversesTheOrder)
{
	// (A * B)^-1 == B^-1 * A^-1
	Mat3 a = det49();
	Mat3 b = detMinus8();

	EXPECT_TRUE((a * b).inverse().nearlyEqual(b.inverse() * a.inverse()));
}

TEST(Mat, InverseAndTransposeCommute)
{
	EXPECT_TRUE(det49().transposed().inverse().nearlyEqual(det49().inverse().transposed()));
}

TEST(Mat, DeterminantOfTheInverseIsTheReciprocal)
{
	EXPECT_NEAR(det49().inverse().determinant(), 1.0f / 49.0f, 1e-6f);
	EXPECT_NEAR(det30().inverse().determinant(), 1.0f / 30.0f, 1e-6f);
}

TEST(Mat, InverseDoesNotModifyTheMatrix)
{
	const Mat3 m = det49();
	Mat3 inv = m.inverse();

	EXPECT_EQ(m, det49());
	EXPECT_NE(inv, m);
}

TEST(Mat, InverseInDouble)
{
	using lattice::math::Mat4d;
	using lattice::math::Vec4d;

	Mat4d m = Mat4d::fromRows(
		Vec4d(1, 0, 2, -1),
		Vec4d(3, 0, 0, 5),
		Vec4d(2, 1, 4, -3),
		Vec4d(1, 0, 5, 0));

	// Double precision: a much tighter tolerance than in float.
	expectNearlyIdentity(m * m.inverse(), 1e-12);
}

// ---- safeInverse (ADR-0008, section 5) ------------------------------------------------------

static_assert(std::is_same_v<decltype(Mat3().safeInverse(Mat3())), Mat3>);

TEST(Mat, SafeInverseOfASingularMatrixReturnsTheFallback)
{
	// The fallback can be any matrix: here a recognisable one.
	EXPECT_EQ(textbookA().safeInverse(det49()), det49());

	Mat4 flat;
	flat[2] = Vec4::ZERO;	// a zero column: the space is flattened
	EXPECT_EQ(flat.safeInverse(det30()), det30());
}

TEST(Mat, SafeInverseOfAnInvertibleMatrixIsTheInverse)
{
	EXPECT_EQ(det49().safeInverse(Mat3()), det49().inverse());
	EXPECT_EQ(det30().safeInverse(Mat4()), det30().inverse());
}

TEST(Mat, SafeInverseWorksOnConstMatrices)
{
	const Mat3 singular = textbookA();
	const Mat3 fallback;

	EXPECT_EQ(singular.safeInverse(fallback), fallback);
}

// ---- Factories: translation and scaling (ADR-0008, section 6) --------------------------------
// Static member functions. translation exists on Mat4 only (a 3x3 matrix cannot translate).

namespace {
	template<typename M>
	concept HasTranslation = requires(lattice::math::Vec3 v) { M::translation(v); };
}

static_assert(HasTranslation<Mat4>);
static_assert(!HasTranslation<Mat3>);
static_assert(std::is_same_v<decltype(Mat4::translation(Vec3())), Mat4>);
static_assert(std::is_same_v<decltype(Mat3::scaling(Vec3())), Mat3>);
static_assert(std::is_same_v<decltype(Mat4::scaling(Vec3())), Mat4>);
static_assert(Mat4::translation(Vec3(1, 2, 3))[3] == Vec4(1, 2, 3, 1));	// constexpr
static_assert(Mat3::scaling(Vec3(2, 3, 4))[1] == Vec3(0, 3, 0));

TEST(MatFactory, TranslationMatchesTheTextbookMatrix)
{
	// The textbook matrix: translation in the last column.
	EXPECT_EQ(Mat4::translation(Vec3(10, 20, 30)), translation(10, 20, 30));
}

TEST(MatFactory, TranslationMovesPointsButNotDirections)
{
	Mat4 t = Mat4::translation(Vec3(10, 20, 30));

	EXPECT_EQ(t * Vec4(1, 2, 3, 1), Vec4(11, 22, 33, 1));
	EXPECT_EQ(t * Vec4(1, 2, 3, 0), Vec4(1, 2, 3, 0));
}

TEST(MatFactory, ZeroTranslationIsIdentity)
{
	expectIdentity(Mat4::translation(Vec3::ZERO));
}

TEST(MatFactory, TranslationsCompose)
{
	EXPECT_EQ(Mat4::translation(Vec3(1, 2, 3)) * Mat4::translation(Vec3(10, 20, 30)),
		Mat4::translation(Vec3(11, 22, 33)));
}

TEST(MatFactory, ScalingPutsTheFactorsOnTheDiagonal)
{
	EXPECT_EQ(Mat3::scaling(Vec3(2, 3, 4)), Mat3::fromRows(Vec3(2, 0, 0), Vec3(0, 3, 0), Vec3(0, 0, 4)));
	// In 4D, w is not scaled.
	EXPECT_EQ(Mat4::scaling(Vec3(2, 3, 4)),
		Mat4::fromRows(Vec4(2, 0, 0, 0), Vec4(0, 3, 0, 0), Vec4(0, 0, 4, 0), Vec4(0, 0, 0, 1)));
}

TEST(MatFactory, ScalingMultipliesEachAxis)
{
	EXPECT_EQ(Mat3::scaling(Vec3(2, 3, 4)) * Vec3(1, -1, 2), Vec3(2, -3, 8));
	EXPECT_EQ(Mat4::scaling(Vec3(2, 3, 4)) * Vec4(1, -1, 2, 1), Vec4(2, -3, 8, 1));
}

TEST(MatFactory, ScalingByOneIsIdentity)
{
	expectIdentity(Mat3::scaling(Vec3::UNIT_SCALE));
	expectIdentity(Mat4::scaling(Vec3::UNIT_SCALE));
}

TEST(MatFactory, DeterminantOfAScalingIsTheProductOfItsFactors)
{
	EXPECT_FLOAT_EQ(Mat3::scaling(Vec3(2, 3, 4)).determinant(), 24.0f);
	EXPECT_FLOAT_EQ(Mat4::scaling(Vec3(2, 3, 4)).determinant(), 24.0f);
}

TEST(MatFactory, ScaleThenTranslate)
{
	// W = T * S (ADR-0007, section 4): scale first, then translate.
	Mat4 world = Mat4::translation(Vec3(10, 0, 0)) * Mat4::scaling(Vec3(2, 2, 2));

	EXPECT_EQ(world * Vec4(1, 1, 1, 1), Vec4(12, 2, 2, 1));
}

// ---- Factories: rotations (ADR-0008, section 6; ADR-0007, sections 6 and 7) ----------------------
// Angles in radians. Left-handed, Y up: a positive rotation about +Y turns forward (+Z) to the right
// (+X). The formulas are the standard ones, so about each axis the next axis follows, cyclically:
// about X, Y goes to Z; about Y, Z goes to X; about Z, X goes to Y.
// sin and cos are not constexpr in C++20: these factories are not checked at compile time.

namespace {
	constexpr float pi = std::numbers::pi_v<float>;

	bool nearlyEqual3(const Vec3& a, const Vec3& b)
	{
		return a.nearlyEqual(b, 1e-6f);
	}
}

static_assert(std::is_same_v<decltype(Mat3::rotationX(0.0f)), Mat3>);
static_assert(std::is_same_v<decltype(Mat4::rotationY(0.0f)), Mat4>);
static_assert(std::is_same_v<decltype(Mat3::rotationAxis(Vec3::UNIT_Y, 0.0f)), Mat3>);
static_assert(std::is_same_v<decltype(Mat4::rotationAxis(Vec3::UNIT_Y, 0.0f)), Mat4>);

TEST(MatFactory, PositiveRotationAboutYTurnsForwardToTheRight)
{
	// The reference case of ADR-0007, section 7.
	EXPECT_TRUE(nearlyEqual3(Mat3::rotationY(pi / 2) * Vec3::UNIT_Z, Vec3::UNIT_X));
}

TEST(MatFactory, QuarterTurnsAboutEachAxis)
{
	EXPECT_TRUE(nearlyEqual3(Mat3::rotationX(pi / 2) * Vec3::UNIT_Y, Vec3::UNIT_Z));
	EXPECT_TRUE(nearlyEqual3(Mat3::rotationX(pi / 2) * Vec3::UNIT_Z, Vec3::NEGATIVE_UNIT_Y));
	EXPECT_TRUE(nearlyEqual3(Mat3::rotationY(pi / 2) * Vec3::UNIT_X, Vec3::NEGATIVE_UNIT_Z));
	EXPECT_TRUE(nearlyEqual3(Mat3::rotationZ(pi / 2) * Vec3::UNIT_X, Vec3::UNIT_Y));
	EXPECT_TRUE(nearlyEqual3(Mat3::rotationZ(pi / 2) * Vec3::UNIT_Y, Vec3::NEGATIVE_UNIT_X));
}

TEST(MatFactory, RotationLeavesItsAxisUnchanged)
{
	EXPECT_TRUE(nearlyEqual3(Mat3::rotationX(0.7f) * Vec3::UNIT_X, Vec3::UNIT_X));
	EXPECT_TRUE(nearlyEqual3(Mat3::rotationY(0.7f) * Vec3::UNIT_Y, Vec3::UNIT_Y));
	EXPECT_TRUE(nearlyEqual3(Mat3::rotationZ(0.7f) * Vec3::UNIT_Z, Vec3::UNIT_Z));
}

TEST(MatFactory, RotationByZeroIsIdentity)
{
	expectIdentity(Mat3::rotationX(0.0f));
	expectIdentity(Mat3::rotationY(0.0f));
	expectIdentity(Mat3::rotationZ(0.0f));
	expectIdentity(Mat4::rotationY(0.0f));
}

TEST(MatFactory, FullTurnIsIdentity)
{
	expectNearlyIdentity(Mat3::rotationX(2 * pi), 1e-6f);
	expectNearlyIdentity(Mat3::rotationY(2 * pi), 1e-6f);
	expectNearlyIdentity(Mat3::rotationZ(2 * pi), 1e-6f);
}

TEST(MatFactory, RotationsAboutTheSameAxisAddUp)
{
	EXPECT_TRUE((Mat3::rotationY(0.3f) * Mat3::rotationY(0.5f)).nearlyEqual(Mat3::rotationY(0.8f)));
	EXPECT_TRUE((Mat3::rotationX(pi / 2) * Mat3::rotationX(-pi / 2)).nearlyEqual(Mat3()));
}

TEST(MatFactory, RotationKeepsLengthsAndVolumes)
{
	Mat3 r = Mat3::rotationX(0.4f) * Mat3::rotationY(-1.1f) * Mat3::rotationZ(2.5f);
	Vec3 v(1, -2, 3);

	EXPECT_NEAR((r * v).length(), v.length(), 1e-5f);
	EXPECT_NEAR(r.determinant(), 1.0f, 1e-5f);
}

TEST(MatFactory, InverseOfARotationIsItsTranspose)
{
	Mat3 r = Mat3::rotationX(0.4f) * Mat3::rotationY(-1.1f) * Mat3::rotationZ(2.5f);

	EXPECT_TRUE(r.inverse().nearlyEqual(r.transposed()));
	EXPECT_TRUE(Mat3::rotationY(-0.6f).nearlyEqual(Mat3::rotationY(0.6f).transposed()));
}

TEST(MatFactory, Rotation4DIsTheRotation3DWithoutTranslation)
{
	const float angle = 0.9f;
	Mat3 r3 = Mat3::rotationZ(angle);
	Mat4 r4 = Mat4::rotationZ(angle);

	for (std::size_t c = 0; c < 3; ++c) {
		for (std::size_t r = 0; r < 3; ++r)
			EXPECT_FLOAT_EQ(r4[c][r], r3[c][r]) << "column " << c << ", row " << r;
		EXPECT_EQ(r4[c][3], 0.0f) << "column " << c;
	}
	EXPECT_EQ(r4[3], Vec4(0, 0, 0, 1));
}

TEST(MatFactory, Rotation4DTurnsPointsAndDirections)
{
	Vec4 rotated = Mat4::rotationY(pi / 2) * Vec4(0, 0, 1, 1);

	EXPECT_TRUE(rotated.nearlyEqual(Vec4(1, 0, 0, 1), 1e-6f));
}

TEST(MatFactory, RotationAxisOnTheMainAxesMatchesRotationXYZ)
{
	const float angle = 1.3f;

	EXPECT_TRUE(Mat3::rotationAxis(Vec3::UNIT_X, angle).nearlyEqual(Mat3::rotationX(angle)));
	EXPECT_TRUE(Mat3::rotationAxis(Vec3::UNIT_Y, angle).nearlyEqual(Mat3::rotationY(angle)));
	EXPECT_TRUE(Mat3::rotationAxis(Vec3::UNIT_Z, angle).nearlyEqual(Mat3::rotationZ(angle)));
	EXPECT_TRUE(Mat4::rotationAxis(Vec3::UNIT_Y, angle).nearlyEqual(Mat4::rotationY(angle)));
}

TEST(MatFactory, RotationAxisAboutTheDiagonalCyclesTheAxes)
{
	// A third of a turn about (1, 1, 1) sends X to Y, Y to Z and Z to X.
	Vec3 diagonal = Vec3(1, 1, 1).normalisedCopy();
	Mat3 r = Mat3::rotationAxis(diagonal, 2 * pi / 3);

	EXPECT_TRUE(nearlyEqual3(r * Vec3::UNIT_X, Vec3::UNIT_Y));
	EXPECT_TRUE(nearlyEqual3(r * Vec3::UNIT_Y, Vec3::UNIT_Z));
	EXPECT_TRUE(nearlyEqual3(r * Vec3::UNIT_Z, Vec3::UNIT_X));
	EXPECT_TRUE(nearlyEqual3(r * diagonal, diagonal));
}

TEST(MatFactory, RotationAxisIsARotation)
{
	Vec3 axis = Vec3(2, -1, 3).normalisedCopy();
	Mat3 r = Mat3::rotationAxis(axis, 0.8f);

	EXPECT_NEAR(r.determinant(), 1.0f, 1e-5f);
	EXPECT_TRUE(r.inverse().nearlyEqual(r.transposed()));
	EXPECT_TRUE(Mat3::rotationAxis(axis, -0.8f).nearlyEqual(r.transposed()));
}

// ---- Factories: view and projection (ADR-0008, section 6; ADR-0007, section 1; ADR-0019, section 4) --
// Mat4 only. lookAt(eye, target, up) builds the view matrix: the camera sits at eye and looks
// along +Z of view space, with +X to its right and +Y up (left-handed). perspective and
// orthographic map view space to the Direct3D clip space: x and y in [-1, 1] with y up,
// depth in [0, 1], reversed: 1 on the near plane, 0 on the far plane.

namespace {
	template<typename M>
	concept HasViewAndProjection = requires(lattice::math::Vec3 v, float f) {
		M::lookAt(v, v, v);
		M::perspective(f, f, f, f);
		M::orthographic(f, f, f, f, f, f);
	};

	// Clip space to NDC: the division by w that the GPU does after the vertex shader.
	Vec3 toNdc(const Vec4& clip)
	{
		return clip.xyz() / clip.w;
	}

	Vec4 point(float x, float y, float z)
	{
		return Vec4(x, y, z, 1);
	}
}

static_assert(HasViewAndProjection<Mat4>);
static_assert(!HasViewAndProjection<Mat3>);
static_assert(std::is_same_v<decltype(Mat4::lookAt(Vec3(), Vec3(), Vec3())), Mat4>);
static_assert(std::is_same_v<decltype(Mat4::perspective(1.0f, 1.0f, 1.0f, 2.0f)), Mat4>);
static_assert(std::is_same_v<decltype(Mat4::orthographic(-1.0f, 1.0f, -1.0f, 1.0f, 0.0f, 1.0f)), Mat4>);

// -- lookAt --

TEST(MatView, CameraAtTheOriginLookingForwardIsIdentity)
{
	// The camera is already in view space: nothing to change.
	expectNearlyIdentity(Mat4::lookAt(Vec3::ZERO, Vec3::UNIT_Z, Vec3::UNIT_Y), 1e-6f);
}

TEST(MatView, EyeGoesToTheOrigin)
{
	Vec3 eye(3, -2, 7);
	Mat4 view = Mat4::lookAt(eye, Vec3(10, 4, -1), Vec3::UNIT_Y);

	EXPECT_TRUE((view * point(eye.x, eye.y, eye.z)).nearlyEqual(point(0, 0, 0), 1e-5f));
}

TEST(MatView, TargetGoesOntoThePositiveZAxis)
{
	// ADR-0008, section 9: lookAt sends target onto the +Z axis of view space,
	// at the distance between eye and target.
	Vec3 eye(3, -2, 7);
	Vec3 target(10, 4, -1);
	Mat4 view = Mat4::lookAt(eye, target, Vec3::UNIT_Y);

	EXPECT_TRUE((view * point(target.x, target.y, target.z))
		.nearlyEqual(point(0, 0, eye.distance(target)), 1e-4f));
}

TEST(MatView, CameraBehindTheOriginIsATranslation)
{
	// Camera at z = -10 looking at the origin: the world just moves 10 units forward.
	Mat4 view = Mat4::lookAt(Vec3(0, 0, -10), Vec3::ZERO, Vec3::UNIT_Y);

	EXPECT_TRUE(view.nearlyEqual(translation(0, 0, 10)));
}

TEST(MatView, CameraLookingAlongXHasMinusZOnItsRight)
{
	// Left-handed, Y up: facing +X, the right-hand side is -Z.
	Mat4 view = Mat4::lookAt(Vec3::ZERO, Vec3::UNIT_X, Vec3::UNIT_Y);

	EXPECT_TRUE((view * point(5, 0, 0)).nearlyEqual(point(0, 0, 5), 1e-6f));
	EXPECT_TRUE((view * point(0, 0, -1)).nearlyEqual(point(1, 0, 0), 1e-6f));
	EXPECT_TRUE((view * point(0, 1, 0)).nearlyEqual(point(0, 1, 0), 1e-6f));
}

TEST(MatView, WorldUpStaysUpForATiltedCamera)
{
	// The camera looks down at the origin from above and behind: up does not need to be
	// perpendicular to the view direction.
	Vec3 eye(0, 10, -10);
	Mat4 view = Mat4::lookAt(eye, Vec3::ZERO, Vec3::UNIT_Y);
	Vec4 above = view * point(eye.x, eye.y + 1, eye.z);
	Vec4 right = view * point(eye.x + 1, eye.y, eye.z);

	EXPECT_NEAR(above.x, 0.0f, 1e-5f);
	EXPECT_GT(above.y, 0.0f);
	EXPECT_TRUE(right.nearlyEqual(point(1, 0, 0), 1e-5f));
}

TEST(MatView, UpDoesNotNeedToBeUnitLength)
{
	Vec3 eye(3, -2, 7);
	Vec3 target(10, 4, -1);

	EXPECT_TRUE(Mat4::lookAt(eye, target, Vec3(0, 5, 0))
		.nearlyEqual(Mat4::lookAt(eye, target, Vec3::UNIT_Y)));
}

TEST(MatView, ViewMatrixIsRigid)
{
	// A view matrix only rotates and translates: no scaling, no mirroring.
	Mat4 view = Mat4::lookAt(Vec3(3, -2, 7), Vec3(10, 4, -1), Vec3::UNIT_Y);
	Vec4 a = view * point(1, 2, 3);
	Vec4 b = view * point(-4, 0, 6);

	EXPECT_NEAR(view.determinant(), 1.0f, 1e-5f);
	EXPECT_NEAR(a.xyz().distance(b.xyz()), Vec3(1, 2, 3).distance(Vec3(-4, 0, 6)), 1e-4f);
	EXPECT_EQ(view[0][3], 0.0f);
	EXPECT_EQ(view[1][3], 0.0f);
	EXPECT_EQ(view[2][3], 0.0f);
	EXPECT_EQ(view[3][3], 1.0f);
}

TEST(MatView, InverseOfTheViewPlacesTheCamera)
{
	// The inverse of the view matrix is the camera's world matrix.
	Vec3 eye(3, -2, 7);
	Vec3 target(10, 4, -1);
	Mat4 cameraWorld = Mat4::lookAt(eye, target, Vec3::UNIT_Y).inverse();

	EXPECT_TRUE((cameraWorld * point(0, 0, 0)).nearlyEqual(point(eye.x, eye.y, eye.z), 1e-4f));
	// The camera's forward (+Z of view space, a direction: w = 0) points at the target.
	EXPECT_TRUE((cameraWorld * Vec4(0, 0, 1, 0)).xyz().nearlyEqual((target - eye).normalisedCopy(), 1e-5f));
}

// -- perspective --

TEST(MatProjection, PerspectiveMatchesTheReferenceMatrix)
{
	// ADR-0019, section 4: reversed-Z.
	const float fovY = 1.2f, aspect = 16.0f / 9.0f, n = 0.5f, f = 200.0f;
	const float ys = 1.0f / std::tan(fovY / 2);
	const float xs = ys / aspect;
	Mat4 expected = Mat4::fromRows(
		Vec4(xs, 0, 0, 0),
		Vec4(0, ys, 0, 0),
		Vec4(0, 0, -n / (f - n), n * f / (f - n)),
		Vec4(0, 0, 1, 0));

	EXPECT_TRUE(Mat4::perspective(fovY, aspect, n, f).nearlyEqual(expected));
}

TEST(MatProjection, PerspectiveMapsNearToOneAndFarToZero)
{
	Mat4 p = Mat4::perspective(pi / 3, 1.5f, 0.1f, 100.0f);

	EXPECT_NEAR(toNdc(p * point(0, 0, 0.1f)).z, 1.0f, 1e-6f);
	EXPECT_NEAR(toNdc(p * point(0, 0, 100.0f)).z, 0.0f, 1e-6f);
	EXPECT_NEAR(toNdc(p * point(2, -1, 0.1f)).z, 1.0f, 1e-6f);	// the whole near plane, not just its centre
}

TEST(MatProjection, PerspectiveDepthShrinksWithDistance)
{
	Mat4 p = Mat4::perspective(pi / 3, 1.5f, 0.1f, 100.0f);
	float previous = 2.0f;

	for (float z : { 0.1f, 0.5f, 1.0f, 10.0f, 50.0f, 100.0f }) {
		float depth = toNdc(p * point(0, 0, z)).z;
		EXPECT_LT(depth, previous) << "z = " << z;
		previous = depth;
	}
}

TEST(MatProjection, PerspectiveTellsDistantSurfacesApart)
{
	// What reversed-Z is for: 500 units away, two surfaces 1 cm apart keep different depths. With
	// near at 0 and far at 1, both would round to the same float.
	Mat4 p = Mat4::perspective(pi / 3, 1.5f, 0.1f, 1000.0f);

	const float closer = toNdc(p * point(0, 0, 500.0f)).z;
	const float farther = toNdc(p * point(0, 0, 500.01f)).z;
	EXPECT_GT(closer, farther);
}

TEST(MatProjection, PerspectiveCopiesTheDistanceIntoW)
{
	// The perspective division divides by the distance along +Z.
	Mat4 p = Mat4::perspective(pi / 3, 1.5f, 0.1f, 100.0f);

	EXPECT_FLOAT_EQ((p * point(3, -2, 7)).w, 7.0f);
}

TEST(MatProjection, PerspectiveFrustumEdgesLandOnTheScreenEdges)
{
	// Half the vertical field of view up from the centre is the top of the screen (y = 1, y up);
	// the horizontal extent is the vertical one times the aspect ratio.
	const float fovY = pi / 3, aspect = 1.5f, z = 10.0f;
	const float halfHeight = z * std::tan(fovY / 2);
	Mat4 p = Mat4::perspective(fovY, aspect, 0.1f, 100.0f);

	EXPECT_NEAR(toNdc(p * point(0, halfHeight, z)).y, 1.0f, 1e-5f);
	EXPECT_NEAR(toNdc(p * point(0, -halfHeight, z)).y, -1.0f, 1e-5f);
	EXPECT_NEAR(toNdc(p * point(halfHeight * aspect, 0, z)).x, 1.0f, 1e-5f);
	EXPECT_NEAR(toNdc(p * point(-halfHeight * aspect, 0, z)).x, -1.0f, 1e-5f);
}

TEST(MatProjection, PerspectiveWithARightAngleAndSquareAspect)
{
	// fovY = 90 degrees: tan(45 degrees) = 1, so xs = ys = 1.
	Mat4 p = Mat4::perspective(pi / 2, 1.0f, 1.0f, 10.0f);

	EXPECT_NEAR(p[0][0], 1.0f, 1e-6f);
	EXPECT_NEAR(p[1][1], 1.0f, 1e-6f);
}

// -- orthographic --

TEST(MatProjection, OrthographicMapsTheBoxCornersToTheClipCorners)
{
	Mat4 o = Mat4::orthographic(-4, 6, -1, 3, 2, 12);

	EXPECT_TRUE((o * point(-4, -1, 2)).nearlyEqual(point(-1, -1, 1), 1e-6f));
	EXPECT_TRUE((o * point(6, 3, 12)).nearlyEqual(point(1, 1, 0), 1e-6f));
	EXPECT_TRUE((o * point(6, -1, 2)).nearlyEqual(point(1, -1, 1), 1e-6f));
}

TEST(MatProjection, OrthographicMapsTheBoxCentreToTheClipCentre)
{
	Mat4 o = Mat4::orthographic(-4, 6, -1, 3, 2, 12);

	EXPECT_TRUE((o * point(1, 1, 7)).nearlyEqual(point(0, 0, 0.5f), 1e-6f));
}

TEST(MatProjection, OrthographicKeepsWAtOne)
{
	// No perspective: the division by w changes nothing.
	Mat4 o = Mat4::orthographic(-4, 6, -1, 3, 2, 12);

	EXPECT_EQ((o * point(5, -7, 3)).w, 1.0f);
	EXPECT_EQ(o[0][3], 0.0f);
	EXPECT_EQ(o[1][3], 0.0f);
	EXPECT_EQ(o[2][3], 0.0f);
}

TEST(MatProjection, SymmetricOrthographicOnlyOffsetsDepth)
{
	// A box centred on the view axis only scales x and y. Depth goes from 1 (near) down to 0 (far).
	Mat4 o = Mat4::orthographic(-10, 10, -5, 5, 0, 100);

	EXPECT_TRUE(o.nearlyEqual(Mat4::fromRows(
		Vec4(0.1f, 0, 0, 0),
		Vec4(0, 0.2f, 0, 0),
		Vec4(0, 0, -0.01f, 1),
		Vec4(0, 0, 0, 1))));
}

// ---- Constants (ADR-0008, section 4) ---------------------------------------------------------
// static const members, like the vector constants.

static_assert(std::is_same_v<decltype(Mat3::IDENTITY), const Mat3>);
static_assert(std::is_same_v<decltype(Mat4::ZERO), const Mat4>);

TEST(MatConstants, IdentityIsTheDefaultMatrix)
{
	EXPECT_EQ(Mat3::IDENTITY, Mat3());
	EXPECT_EQ(Mat4::IDENTITY, Mat4());
	expectIdentity(Mat3::IDENTITY);
	expectIdentity(Mat4::IDENTITY);
}

TEST(MatConstants, ZeroHasEveryElementAtZero)
{
	for (std::size_t c = 0; c < 4; ++c) {
		EXPECT_EQ(Mat4::ZERO[c], Vec4::ZERO) << "column " << c;
		if (c < 3)
			EXPECT_EQ(Mat3::ZERO[c], Vec3::ZERO) << "column " << c;
	}
}

TEST(MatConstants, ZeroTimesAnythingIsZero)
{
	EXPECT_EQ(Mat3::ZERO * distinctValues(), Mat3::ZERO);
	EXPECT_EQ(Mat4::ZERO * Vec4(1, 2, 3, 4), Vec4::ZERO);
}

TEST(MatConstants, ConstantsExistInDouble)
{
	EXPECT_EQ(lattice::math::Mat3d::IDENTITY, lattice::math::Mat3d());
	EXPECT_EQ(lattice::math::Mat4d::ZERO[3][3], 0.0);
}

// ---- column() and row() (ADR-0008, section 3) ------------------------------------------------
// column(c) is the same as m[c]; row(r) returns a copy of row r.

static_assert(std::is_same_v<decltype(Mat3().row(0)), Vec3>);	// a copy, not a reference
static_assert(std::is_same_v<decltype(Mat4().row(0)), Vec4>);
static_assert(Mat3().row(1) == Vec3(0, 1, 0));						// constexpr
static_assert(Mat3().column(2) == Vec3(0, 0, 1));

TEST(MatAccess, ColumnIsTheSameAsIndex)
{
	Mat3 m = distinctValues();

	for (std::size_t c = 0; c < 3; ++c)
		EXPECT_EQ(m.column(c), m[c]) << "column " << c;
	EXPECT_EQ(m.column(1), Vec3(4, 5, 6));
}

TEST(MatAccess, WritingThroughColumnChangesTheMatrix)
{
	Mat3 m;
	m.column(1) = Vec3(7, 8, 9);

	EXPECT_EQ(m[1], Vec3(7, 8, 9));
}

TEST(MatAccess, RowReadsAcrossTheColumns)
{
	// textbookA is typed row by row: row(r) gives the rows back as they were written.
	Mat3 m = textbookA();

	EXPECT_EQ(m.row(0), Vec3(1, 2, 3));
	EXPECT_EQ(m.row(1), Vec3(4, 5, 6));
	EXPECT_EQ(m.row(2), Vec3(7, 8, 9));
}

TEST(MatAccess, RowsOfAMatrixAreTheColumnsOfItsTranspose)
{
	Mat4 m = Mat4::fromColumns(Vec4(1, 2, 3, 4), Vec4(5, 6, 7, 8), Vec4(9, 10, 11, 12), Vec4(13, 14, 15, 16));

	for (std::size_t i = 0; i < 4; ++i)
		EXPECT_EQ(m.row(i), m.transposed().column(i)) << "row " << i;
	EXPECT_EQ(m.row(3), Vec4(4, 8, 12, 16));
}

TEST(MatAccess, RowIsACopy)
{
	Mat3 m = textbookA();
	Vec3 r = m.row(0);
	r.x = 100;

	EXPECT_EQ(m, textbookA());
}

TEST(MatAccess, ColumnAndRowWorkOnConstMatrices)
{
	const Mat3 m = textbookA();

	EXPECT_EQ(m.column(0), Vec3(1, 4, 7));
	EXPECT_EQ(m.row(0), Vec3(1, 2, 3));
}

// ---- Mat4(Mat3) and upperLeft3x3() (ADR-0008, section 4) --------------------------------------
// explicit: the 3x3 matrix goes in the upper-left corner, the rest comes from the identity.

namespace {
	template<typename M>
	concept HasUpperLeft3x3 = requires(M m) { m.upperLeft3x3(); };
}

static_assert(std::is_constructible_v<Mat4, const Mat3&>);
static_assert(!std::is_convertible_v<Mat3, Mat4>);	// explicit
static_assert(HasUpperLeft3x3<Mat4>);
static_assert(!HasUpperLeft3x3<Mat3>);
static_assert(std::is_same_v<decltype(Mat4().upperLeft3x3()), Mat3>);
static_assert(Mat4(Mat3()) == Mat4());				// constexpr
static_assert(Mat4().upperLeft3x3() == Mat3());

TEST(MatConversion, Mat3GoesInTheUpperLeftCorner)
{
	Mat4 m(textbookA());

	EXPECT_EQ(m, Mat4::fromRows(
		Vec4(1, 2, 3, 0),
		Vec4(4, 5, 6, 0),
		Vec4(7, 8, 9, 0),
		Vec4(0, 0, 0, 1)));
}

TEST(MatConversion, UpperLeft3x3TakesTheCorner)
{
	Mat4 m = Mat4::fromRows(
		Vec4(1, 2, 3, 10),
		Vec4(4, 5, 6, 11),
		Vec4(7, 8, 9, 12),
		Vec4(13, 14, 15, 16));

	EXPECT_EQ(m.upperLeft3x3(), textbookA());
}

TEST(MatConversion, RoundTripKeepsTheMat3)
{
	EXPECT_EQ(Mat4(distinctValues()).upperLeft3x3(), distinctValues());
}

TEST(MatConversion, UpperLeft3x3DropsTheTranslation)
{
	// World matrix T * R: its upper-left 3x3 is the rotation alone.
	Mat4 world = Mat4::translation(Vec3(10, 20, 30)) * Mat4::rotationY(0.7f);

	EXPECT_TRUE(world.upperLeft3x3().nearlyEqual(Mat3::rotationY(0.7f)));
}

TEST(MatConversion, Mat4OfARotationTurnsLikeTheMat3)
{
	Mat3 r = Mat3::rotationAxis(Vec3(1, 2, 2) / 3.0f, 0.9f);
	Vec3 v(1, -2, 3);

	EXPECT_TRUE((Mat4(r) * Vec4(v, 0)).xyz().nearlyEqual(r * v));
}

// ---- transformPoint() and transformDirection() (ADR-0008, section 5) --------------------------
// Mat4 only. transformPoint uses w = 1 (translation applies), transformDirection w = 0 (it does not).

namespace {
	template<typename M>
	concept HasTransformHelpers = requires(M m, lattice::math::Vec3 v) {
		m.transformPoint(v);
		m.transformDirection(v);
	};
}

static_assert(HasTransformHelpers<Mat4>);
static_assert(!HasTransformHelpers<Mat3>);
static_assert(std::is_same_v<decltype(Mat4().transformPoint(Vec3())), Vec3>);
static_assert(std::is_same_v<decltype(Mat4().transformDirection(Vec3())), Vec3>);
static_assert(Mat4::translation(Vec3(1, 2, 3)).transformPoint(Vec3()) == Vec3(1, 2, 3));	// constexpr

TEST(MatTransform, TranslationMovesPointsOnly)
{
	Mat4 t = Mat4::translation(Vec3(10, 20, 30));

	EXPECT_EQ(t.transformPoint(Vec3(1, 2, 3)), Vec3(11, 22, 33));
	EXPECT_EQ(t.transformDirection(Vec3(1, 2, 3)), Vec3(1, 2, 3));
}

TEST(MatTransform, RotationAndScaleApplyToBoth)
{
	Mat4 r = Mat4::rotationY(pi / 2);
	Mat4 s = Mat4::scaling(Vec3(2, 3, 4));

	EXPECT_TRUE(r.transformPoint(Vec3::UNIT_Z).nearlyEqual(Vec3::UNIT_X, 1e-6f));
	EXPECT_TRUE(r.transformDirection(Vec3::UNIT_Z).nearlyEqual(Vec3::UNIT_X, 1e-6f));
	EXPECT_EQ(s.transformPoint(Vec3(1, 1, 1)), Vec3(2, 3, 4));
	EXPECT_EQ(s.transformDirection(Vec3(1, 1, 1)), Vec3(2, 3, 4));
}

TEST(MatTransform, SameAsMultiplyingByAVec4)
{
	Mat4 world = Mat4::translation(Vec3(5, -1, 2)) * Mat4::rotationX(0.4f) * Mat4::scaling(Vec3(2, 2, 2));
	Vec3 v(1, 2, 3);

	EXPECT_TRUE(world.transformPoint(v).nearlyEqual((world * Vec4(v, 1)).xyz()));
	EXPECT_TRUE(world.transformDirection(v).nearlyEqual((world * Vec4(v, 0)).xyz()));
}

TEST(MatTransform, DifferenceOfTwoPointsIsTransformedAsADirection)
{
	// The translation cancels out: (M p) - (M q) == M (p - q) as a direction.
	Mat4 world = Mat4::translation(Vec3(5, -1, 2)) * Mat4::rotationZ(1.1f);
	Vec3 p(1, 2, 3);
	Vec3 q(-4, 0, 6);

	EXPECT_TRUE((world.transformPoint(p) - world.transformPoint(q))
		.nearlyEqual(world.transformDirection(p - q), 1e-5f));
}

TEST(MatTransform, WorksOnConstMatrices)
{
	const Mat4 t = Mat4::translation(Vec3(1, 0, 0));

	EXPECT_EQ(t.transformPoint(Vec3::ZERO), Vec3(1, 0, 0));
	EXPECT_EQ(t.transformDirection(Vec3::UNIT_Y), Vec3::UNIT_Y);
}

// ---- Printing (ADR-0008, section 9) ------------------------------------------------------------
// operator<< and std::format, row by row as written in mathematics, whatever the storage:
// Mat3((1, 0, 0), (0, 1, 0), (0, 0, 1)). The format spec applies to each element.

TEST(MatPrint, StreamPrintsRowByRow)
{
	std::ostringstream os;
	os << textbookA();

	EXPECT_EQ(os.str(), "Mat3((1, 2, 3), (4, 5, 6), (7, 8, 9))");
}

TEST(MatPrint, StreamPrintsRowsNotColumns)
{
	// distinctValues is built from columns (1, 2, 3), (4, 5, 6), (7, 8, 9).
	std::ostringstream os;
	os << distinctValues();

	EXPECT_EQ(os.str(), "Mat3((1, 4, 7), (2, 5, 8), (3, 6, 9))");
}

TEST(MatPrint, StreamPrintsA4x4)
{
	std::ostringstream os;
	os << Mat4::translation(Vec3(10, 20, 30));

	EXPECT_EQ(os.str(), "Mat4((1, 0, 0, 10), (0, 1, 0, 20), (0, 0, 1, 30), (0, 0, 0, 1))");
}

TEST(MatPrint, FormatPrintsRowByRow)
{
	EXPECT_EQ(std::format("{}", textbookA()), "Mat3((1, 2, 3), (4, 5, 6), (7, 8, 9))");
	EXPECT_EQ(std::format("{}", Mat4()), "Mat4((1, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0), (0, 0, 0, 1))");
}

TEST(MatPrint, FormatSpecAppliesToEachElement)
{
	EXPECT_EQ(std::format("{:.1f}", Mat3::scaling(Vec3(2, 3, 4))),
		"Mat3((2.0, 0.0, 0.0), (0.0, 3.0, 0.0), (0.0, 0.0, 4.0))");
}

TEST(MatPrint, PrintsInDouble)
{
	EXPECT_EQ(std::format("{}", lattice::math::Mat3d()), "Mat3((1, 0, 0), (0, 1, 0), (0, 0, 1))");
}

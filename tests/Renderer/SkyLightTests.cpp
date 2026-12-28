#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

#include "Math/Vector.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Sampler.h"
#include "RHI/Shader.h"
#include "Renderer/Atmosphere.h"
#include "Renderer/AtmosphereImages.h"
#include "Renderer/SkyLight.h"
#include "Support/DeviceTest.h"

// ADR-0025, step 4: what the surfaces read to be lit by the sky. Each image is compared with a sum made here, over the
// sky read back from the GPU. SurfaceTests.cpp and SkyTests.cpp test what the surfaces do with them.

namespace {
	using lattice::tests::DeviceTest;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::AtmosphereImages;
	using lattice::renderer::SkyLight;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::TextureHandle;

	using Color = std::array<double, 3>;
	constexpr double kPi = std::numbers::pi;
	constexpr float kHeight = 0.002f;
	const Vec3 kAfternoon(0.5f, 0.5f, 0.3f);

	float fromHalf(std::uint16_t half)
	{
		const int exponent = (half >> 10) & 0x1F;
		const float mantissa = static_cast<float>(half & 0x3FF);
		const float value = exponent == 0 ? std::ldexp(mantissa, -24) : std::ldexp(mantissa + 1024.0f, exponent - 25);
		return (half & 0x8000) != 0 ? -value : value;
	}

	struct Image {
		std::uint32_t width = 0;
		std::vector<Color> pixels;
		[[nodiscard]] const Color& at(std::uint32_t x, std::uint32_t y) const { return pixels.at(y * width + x); }
	};

	class GpuSkyLight : public DeviceTest {
	protected:
		void SetUp() override
		{
			DeviceTest::SetUp();
			if (list == nullptr)
				return;
			images = AtmosphereImages::create(*device);
			ASSERT_NE(images, nullptr);
			light = SkyLight::create(*device);
			ASSERT_NE(light, nullptr);
		}

		void TearDown() override
		{
			images.reset();
			light.reset();
			DeviceTest::TearDown();
		}

		// The sky of a sun in this direction, and its light. Keeps the sky in view.
		bool update(const Vec3& direction, float haze = 1.0f)
		{
			toSun = direction.normalisedCopy();
			device->beginFrame();
			list->begin();
			const bool isNew = images->update(*list, { .haze = haze, .sunCosine = toSun.y, .height = kHeight }) > 0;
			const bool isComputed = light->update(*list, images->view(), isNew, toSun, kHeight);
			list->end();
			device->submit(*list);
			device->endFrame();
			view = read(images->view());
			return isComputed;
		}

		// The sky in a direction, as in Atmosphere.hlsli.
		[[nodiscard]] Color sky(const Vec3& direction) const
		{
			const double horizon = std::acos(static_cast<double>(lattice::renderer::horizonCosine(kHeight)));
			const double angle = std::acos(std::clamp(static_cast<double>(direction.y), -1.0, 1.0));
			const double around = std::abs(std::remainder(std::atan2(static_cast<double>(direction.x), static_cast<double>(direction.z))
				- std::atan2(static_cast<double>(toSun.x), static_cast<double>(toSun.z)), 2.0 * kPi));
			const double row = angle <= horizon ? 53.0 * (1.0 - std::sqrt(1.0 - angle / horizon)) : 54.0 + 53.0 * std::sqrt((angle - horizon) / (kPi - horizon));
			const double column = around / kPi * 191.0;
			const std::uint32_t left = std::min(static_cast<std::uint32_t>(column), 190u);
			const std::uint32_t top = std::min(static_cast<std::uint32_t>(row), 106u);
			Color result{};
			for (std::size_t c = 0; c < 3; ++c)
				result[c] = std::lerp(std::lerp(view.at(left, top)[c], view.at(left + 1, top)[c], column - left),
					std::lerp(view.at(left, top + 1)[c], view.at(left + 1, top + 1)[c], column - left), row - top);
			return result;
		}

		// The average of the sky around a direction; weight is given the cosine with it.
		template<typename Weight>
		[[nodiscard]] Color average(const Vec3& axis, Weight weight) const
		{
			const Vec3 right = (std::abs(axis.y) < 0.9f ? Vec3::UNIT_Y : Vec3::UNIT_X).crossProduct(axis).normalisedCopy();
			const Vec3 above = axis.crossProduct(right);
			constexpr int kRings = 300;
			constexpr int kAround = 128;
			Color sum{};
			double all = 0.0;
			for (int ring = 0; ring < kRings; ++ring) {
				const double part = (ring + 0.5) / kRings;
				const double angle = part * part * kPi / 2.0;	// more of them near the axis
				const double each = weight(std::cos(angle)) * std::sin(angle) * part;
				for (int i = 0; i < kAround; ++i) {
					const double turn = 2.0 * kPi * (i + 0.5) / kAround;
					const Color color = sky(right * static_cast<float>(std::sin(angle) * std::cos(turn))
						+ above * static_cast<float>(std::sin(angle) * std::sin(turn)) + axis * static_cast<float>(std::cos(angle)));
					for (std::size_t c = 0; c < 3; ++c)
						sum[c] += color[c] * each;
					all += each;
				}
			}
			return { sum[0] / all, sum[1] / all, sum[2] / all };
		}

		// The cube in these directions; w is the level.
		std::vector<Vec4> readCube(const std::vector<Vec4>& directions)
		{
			const auto shader = lattice::rhi::loadShader(backend(), "Directions", lattice::rhi::ShaderStage::Compute);
			lattice::rhi::ComputePipelineDesc pipelineDesc;
			pipelineDesc.computeShader = shader ? &*shader : nullptr;
			const lattice::rhi::ComputePipelineHandle pipeline = device->createComputePipeline(pipelineDesc);
			lattice::rhi::BufferDesc desc;
			desc.usage = lattice::rhi::BufferUsage::Storage;
			desc.size = directions.size() * sizeof(Vec4);
			desc.stride = sizeof(Vec4);
			desc.initialData = directions.data();
			const lattice::rhi::BufferHandle asked = device->createBuffer(desc);
			const lattice::rhi::BufferHandle found = device->createBuffer(desc);
			device->beginFrame();
			list->begin();
			list->setComputePipeline(pipeline);
			list->barrier(found, ResourceState::ShaderRead, ResourceState::ShaderWrite);
			list->setBuffer(0, asked);
			list->setTexture(23, light->cube());
			list->setSampler(0, device->createSampler({}));
			list->setStorageBuffer(0, found);
			list->dispatch(static_cast<std::uint32_t>(directions.size() + 63) / 64);
			list->barrier(found, ResourceState::ShaderWrite, ResourceState::CopySource);
			const ReadbackHandle readback = list->readBuffer(found, 0, static_cast<std::uint32_t>(desc.size));
			list->end();
			device->submit(*list);
			device->endFrame();
			device->waitIdle();
			std::vector<Vec4> result(directions.size());
			const auto data = device->takeReadback(readback);
			EXPECT_TRUE(data.has_value());
			if (data)
				std::memcpy(result.data(), data->pixels.data(), result.size() * sizeof(Vec4));
			device->destroy(pipeline);
			device->destroy(asked);
			device->destroy(found);
			return result;
		}

		Image read(TextureHandle texture)
		{
			device->beginFrame();
			list->begin();
			list->barrier(texture, ResourceState::ShaderRead, ResourceState::CopySource);
			const ReadbackHandle readback = list->readTexture(texture);
			list->barrier(texture, ResourceState::CopySource, ResourceState::ShaderRead);
			list->end();
			device->submit(*list);
			device->endFrame();
			device->waitIdle();
			const auto data = device->takeReadback(readback);
			Image image;
			if (!data) {
				ADD_FAILURE() << "no data";
				return image;
			}
			image.width = data->width;
			for (std::size_t i = 0; i + 8 <= data->pixels.size(); i += 8) {
				std::array<std::uint16_t, 4> half{};
				std::memcpy(half.data(), data->pixels.data() + i, 8);
				image.pixels.push_back({ fromHalf(half[0]), fromHalf(half[1]), fromHalf(half[2]) });
			}
			return image;
		}

		static void expectNear(const Color& found, const Color& expected, double part, const std::string& where)
		{
			for (std::size_t c = 0; c < 3; ++c)
				EXPECT_NEAR(found[c], expected[c], std::max(expected[c] * part, 2e-6)) << where << ", colour " << c;
		}

		std::unique_ptr<AtmosphereImages> images;
		std::unique_ptr<SkyLight> light;
		Vec3 toSun;
		Image view;
	};

	// The centre of the pixel a direction falls in, in a cube whose faces have this size: nothing is blended there.
	Vec3 pixelCenter(const Vec3& direction, std::uint32_t size)
	{
		const float largest = std::max({ std::abs(direction.x), std::abs(direction.y), std::abs(direction.z) });
		const auto snap = [size](float place) {
			if (std::abs(place) == 1.0f)
				return place;	// the axis of the face
			const float side = static_cast<float>(size);
			return (std::floor((place * 0.5f + 0.5f) * side) + 0.5f) / side * 2.0f - 1.0f;
		};
		return Vec3(snap(direction.x / largest), snap(direction.y / largest), snap(direction.z / largest));
	}

	// Every side, and no axis of the cube alone.
	const std::vector<Vec3> kDirections{
		Vec3(0.1f, 1.0f, 0.2f), Vec3(1.0f, 0.3f, 0.1f), Vec3(-0.6f, 0.5f, 0.7f), Vec3(-1.0f, 0.15f, -0.4f),
		Vec3(0.2f, 0.2f, -1.0f), Vec3(0.7f, 0.6f, 0.4f), Vec3(0.3f, -1.0f, 0.1f), Vec3(-0.5f, -0.4f, -0.8f) };
}

TEST_P(GpuSkyLight, IsOnlyComputedWhenSomethingChanges)
{
	EXPECT_TRUE(update(kAfternoon));
	EXPECT_FALSE(update(kAfternoon));
	EXPECT_TRUE(update(Vec3(-0.5f, 0.5f, 0.3f)));	// the same sky, turned
	EXPECT_FALSE(update(Vec3(-0.5f, 0.5f, 0.3f)));
	EXPECT_TRUE(update(Vec3(-0.5f, 0.5f, 0.3f), 2.0f));
}

TEST_P(GpuSkyLight, TheFirstLevelIsTheSky)
{
	update(kAfternoon);
	std::vector<Vec4> asked;
	for (const Vec3& direction : kDirections)
		asked.emplace_back(direction.x, direction.y, direction.z, 0.0f);
	const std::vector<Vec4> found = readCube(asked);
	for (std::size_t i = 0; i < kDirections.size(); ++i)
		expectNear({ found[i].x, found[i].y, found[i].z }, sky(kDirections[i].normalisedCopy()), 0.02, "direction " + std::to_string(i));
}

TEST_P(GpuSkyLight, TheOtherLevelsAreWhatARoughMirrorShows)
{
	for (const Vec3& sun : { kAfternoon, Vec3(1.0f, 0.03f, 0.2f) }) {
		update(sun);
		for (std::uint32_t level = 1; level < SkyLight::kCubeLevels; ++level) {
			const double roughness = static_cast<double>(level) / (SkyLight::kCubeLevels - 1);
			const double alpha2 = std::pow(roughness, 4.0);
			std::vector<Vec4> asked;
			std::vector<Vec3> centers;
			for (const Vec3& direction : kDirections)
				centers.push_back(pixelCenter(direction, SkyLight::kCubeSize >> level));
			for (const Vec3& direction : centers)
				asked.emplace_back(direction.x, direction.y, direction.z, static_cast<float>(level));
			const std::vector<Vec4> found = readCube(asked);
			std::vector<Color> expected;
			Color brightest{};
			for (const Vec3& direction : centers) {
				// Seen from the front: the tiny mirror is halfway between the normal and the light.
				expected.push_back(average(direction.normalisedCopy(), [alpha2](double cosine) {
					const double square = (1.0 + cosine) * 0.5;
					return cosine / std::pow(square * (alpha2 - 1.0) + 1.0, 2.0);
				}));
				for (std::size_t c = 0; c < 3; ++c)
					brightest[c] = std::max(brightest[c], expected.back()[c]);
			}
			// A few hundred samples: a dark side can be wrong by a small part of the bright one.
			for (std::size_t i = 0; i < kDirections.size(); ++i)
				for (std::size_t c = 0; c < 3; ++c)
					EXPECT_NEAR(found[i][c], expected[i][c], std::max(expected[i][c] * 0.05, brightest[c] * 0.03))
						<< "level " << level << ", direction " << i << ", colour " << c;
		}
	}
}

TEST_P(GpuSkyLight, TheNineColorsGiveTheLightReceived)
{
	for (const Vec3& sun : { kAfternoon, Vec3(1.0f, 0.03f, 0.2f) }) {
		update(sun);
		const Image colors = read(light->colors());
		ASSERT_EQ(colors.pixels.size(), std::size_t{ SkyLight::kColorCount });
		double brightest = 0.0;
		std::vector<Color> expected;
		for (const Vec3& direction : kDirections) {
			expected.push_back(average(direction.normalisedCopy(), [](double cosine) { return cosine; }));
			brightest = std::max({ brightest, expected.back()[0], expected.back()[1], expected.back()[2] });
		}
		for (std::size_t i = 0; i < kDirections.size(); ++i) {
			const Vec3 n = kDirections[i].normalisedCopy();
			const std::array<float, 9> shapes{ 1.0f, n.y, n.z, n.x, n.x * n.y, n.y * n.z, 3.0f * n.z * n.z - 1.0f, n.x * n.z, n.x * n.x - n.y * n.y };
			for (std::size_t c = 0; c < 3; ++c) {
				double found = 0.0;
				for (std::uint32_t k = 0; k < 9; ++k)
					found += colors.at(k, 0)[c] * shapes[k];
				// 9 colours cannot do better than a few hundredths of the brightest side.
				EXPECT_NEAR(found, expected[i][c], brightest * 0.04) << "direction " << i << ", colour " << c;
			}
		}
	}
}

TEST_P(GpuSkyLight, TheTableIsTheExactReflection)
{
	update(kAfternoon);
	const Image table = read(light->table());
	ASSERT_EQ(table.pixels.size(), std::size_t{ SkyLight::kTableSize } * SkyLight::kTableSize);
	for (const std::uint32_t y : { 20u, 32u, 48u, 63u })
		for (const std::uint32_t x : { 6u, 20u, 40u, 63u }) {
			const double nv = x / 63.0;
			const double a2 = std::pow(y / 63.0, 4.0);
			const double side = std::sqrt(1.0 - nv * nv);
			// Every direction the light can come from, with the formulas of ADR-0021, section 8.
			constexpr int kRings = 400;
			constexpr int kAround = 400;
			double mirror = 0.0;
			double grazing = 0.0;
			for (int ring = 0; ring < kRings; ++ring)
				for (int i = 0; i < kAround; ++i) {
					const double nl = (ring + 0.5) / kRings;
					const double turn = kPi * (i + 0.5) / kAround;	// the other half is the same
					const double lx = std::sqrt(1.0 - nl * nl) * std::cos(turn);
					const double ly = std::sqrt(1.0 - nl * nl) * std::sin(turn);
					const double length = std::sqrt((lx + side) * (lx + side) + ly * ly + (nl + nv) * (nl + nv));
					const double nh = (nl + nv) / length;
					const double vh = ((lx + side) * side + (nl + nv) * nv) / length;
					const double d = a2 / (kPi * std::pow(nh * nh * (a2 - 1.0) + 1.0, 2.0));
					const auto lambda = [a2](double cosine) { return (std::sqrt(1.0 + a2 * (1.0 - cosine * cosine) / (cosine * cosine)) - 1.0) / 2.0; };
					const double part = d / (1.0 + lambda(nl) + lambda(nv)) / (4.0 * nv) * 2.0 * kPi / (kRings * kAround);
					const double fresnel = std::pow(1.0 - vh, 5.0);
					mirror += part * (1.0 - fresnel);
					grazing += part * fresnel;
				}
			EXPECT_NEAR(table.at(x, y)[0], mirror, 0.005) << x << ", " << y;
			EXPECT_NEAR(table.at(x, y)[1], grazing, 0.005) << x << ", " << y;
		}
	// A mirror loses nothing.
	for (std::uint32_t x = 0; x < SkyLight::kTableSize; ++x)
		EXPECT_NEAR(table.at(x, 0)[0] + table.at(x, 0)[1], 1.0, 0.001) << x;
}

LATTICE_TEST_ON_EACH_BACKEND(GpuSkyLight);

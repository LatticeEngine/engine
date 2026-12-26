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

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "Math/Vector.h"
#include "RHI/CommandList.h"
#include "RHI/Readback.h"
#include "Renderer/Atmosphere.h"
#include "Renderer/AtmosphereImages.h"

// ADR-0025, step 2: the atmosphere. The formulas of the CPU and the images of the GPU are compared with the same
// sums, made here with doubles and many more steps.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Vec3;
	using lattice::renderer::AtmosphereImages;
	using lattice::renderer::AtmosphereState;
	using lattice::renderer::airExtinction;
	using lattice::renderer::distanceToSpace;
	using lattice::renderer::horizonCosine;
	using lattice::renderer::sunTransmittance;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::TextureHandle;

	// --- The reference ---

	using Color = std::array<double, 3>;
	constexpr double kPi = std::numbers::pi;
	constexpr double kGround = 6360.0;
	constexpr double kSpace = 6460.0;

	struct Point { double side; double up; };	// from the centre of the planet

	double heightOf(const Point& p) { return std::hypot(p.side, p.up) - kGround; }

	struct Matter { Color scatteredByAir; double scatteredByDust; Color lost; };
	Matter matterAt(double height, double haze)
	{
		constexpr Color kAir{ 0.005802, 0.013558, 0.033100 };
		constexpr Color kOzone{ 0.000650, 0.001881, 0.000085 };
		const double air = std::exp(-height / 8.0);
		const double dust = std::exp(-height / 1.2) * haze;
		const double ozone = std::max(0.0, 1.0 - std::abs(height - 25.0) / 15.0);
		Matter result{};
		result.scatteredByDust = 0.003996 * dust;
		for (std::size_t c = 0; c < 3; ++c) {
			result.scatteredByAir[c] = kAir[c] * air;
			result.lost[c] = result.scatteredByAir[c] + 0.00444 * dust + kOzone[c] * ozone;
		}
		return result;
	}

	// The distance to the sphere of this radius, or a negative number.
	double distanceTo(double radius, const Point& p, const Point& direction, bool enters)
	{
		const double along = p.side * direction.side + p.up * direction.up;
		const double inside = along * along - (p.side * p.side + p.up * p.up - radius * radius);
		if (inside < 0.0)
			return -1.0;
		return enters ? -along - std::sqrt(inside) : -along + std::sqrt(inside);
	}
	// From the ground itself, a ray that goes down meets it at once.
	bool meetsGround(const Point& p, const Point& direction)
	{
		return p.side * direction.side + p.up * direction.up < 0.0 && distanceTo(kGround, p, direction, false) >= 0.0;
	}

	Color exactTransmittance(const Point& p, const Point& direction, double haze, int steps)
	{
		if (meetsGround(p, direction))
			return {};
		const double length = distanceTo(kSpace, p, direction, false);
		Color lost{};
		double from = 0.0;
		for (int i = 1; i <= steps; ++i) {
			const double part = static_cast<double>(i) / steps;
			const double to = length * part * part;
			const double middle = (from + to) * 0.5;
			const Matter matter = matterAt(heightOf({ p.side + direction.side * middle, p.up + direction.up * middle }), haze);
			for (std::size_t c = 0; c < 3; ++c)
				lost[c] += matter.lost[c] * (to - from);
			from = to;
		}
		return { std::exp(-lost[0]), std::exp(-lost[1]), std::exp(-lost[2]) };
	}
	Color exactAt(double height, double cosine, double haze, int steps = 20000)
	{
		return exactTransmittance({ 0.0, kGround + height }, { std::sqrt(1.0 - cosine * cosine), cosine }, haze, steps);
	}

	// What a ray meets, whose direction has a part across the plane of the vertical and of the sun.
	struct Ray { double side; double across; double up; };
	struct Met { Color light{}; Color scattered{}; };	// scattered: the part of a light of 1 from everywhere
	// around(height, cosine of the sun) is the light scattered several times.
	template<typename Phase, typename Around>
	Met follow(double height, const Ray& ray, double sunUp, double haze, double groundColor, int steps, Phase phase, Around around)
	{
		const double sunSide = std::sqrt(1.0 - sunUp * sunUp);
		const Point flat{ std::hypot(ray.side, ray.across), ray.up };	// the height only depends on it
		const Point start{ 0.0, kGround + height };
		const bool toGround = meetsGround(start, flat);
		const double length = toGround ? distanceTo(kGround, start, flat, true) : distanceTo(kSpace, start, flat, false);
		const auto lightAt = [&](double distance, double& there, double& sunThere) {
			const double x = ray.side * distance;
			const double y = kGround + height + ray.up * distance;
			const double z = ray.across * distance;
			const double radius = std::sqrt(x * x + y * y + z * z);
			there = std::max(0.0, radius - kGround);
			sunThere = std::clamp((x * sunSide + y * sunUp) / radius, -1.0, 1.0);
			return exactAt(there, sunThere, haze, 100);
		};
		Met met;
		Color left{ 1.0, 1.0, 1.0 };
		double from = 0.0, there = 0.0, sunThere = 0.0;
		for (int i = 1; i <= steps; ++i) {
			const double part = static_cast<double>(i) / steps;
			const double to = length * part * part;
			const Color sun = lightAt((from + to) * 0.5, there, sunThere);
			const Matter matter = matterAt(there, haze);
			const auto [airPhase, dustPhase] = phase;
			const Color more = around(there, sunThere);
			for (std::size_t c = 0; c < 3; ++c) {
				const double all = matter.scatteredByAir[c] + matter.scatteredByDust;
				const double kept = std::exp(-matter.lost[c] * (to - from));
				const double seen = left[c] * (1.0 - kept) / std::max(matter.lost[c], 1e-12);
				met.light[c] += seen * (sun[c] * (matter.scatteredByAir[c] * airPhase + matter.scatteredByDust * dustPhase) + more[c] * all);
				met.scattered[c] += seen * all;
				left[c] *= kept;
			}
			from = to;
		}
		if (toGround) {
			const Color sun = lightAt(length, there, sunThere);
			for (std::size_t c = 0; c < 3; ++c)
				met.light[c] += left[c] * groundColor / kPi * std::max(0.0, sunThere) * sun[c];
		}
		return met;
	}
	constexpr auto kNothingAround = [](double, double) { return Color{}; };

	double brightness(const Color& c) { return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]; }

	// --- The images ---

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category category, std::string_view msg, std::string_view) override
		{
			if (category == Category::Renderer && level >= Level::Error)
				_errors.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
	};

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

	class D3D12Atmosphere : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));

			device = lattice::d3d12::Device::create();
			if (device == nullptr)
				GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
			// Missing in Release: the messages are then not checked.
			if (SUCCEEDED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&_messages))))
				_messages->ClearStoredMessages();
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);
			images = AtmosphereImages::create(*device);
			ASSERT_NE(images, nullptr);
		}

		void TearDown() override
		{
			images.reset();
			if (device != nullptr) {
				device->waitIdle();
				Logger::getInstance().flush();
				for (const std::string& error : errors)
					ADD_FAILURE() << error;
				for (UINT64 i = 0; _messages && i < _messages->GetNumStoredMessages(); ++i) {
					SIZE_T length = 0;
					_messages->GetMessage(i, nullptr, &length);
					std::vector<std::byte> storage(length);
					auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
					_messages->GetMessage(i, message, &length);
					if (message->Severity <= D3D12_MESSAGE_SEVERITY_WARNING)
						ADD_FAILURE() << message->pDescription;
				}
			}
			_messages.Reset();
			list.reset();
			device.reset();

			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		std::uint32_t update(const AtmosphereState& state)
		{
			device->beginFrame();
			list->begin();
			const std::uint32_t count = images->update(*list, state);
			list->end();
			device->submit(*list);
			device->endFrame();
			return count;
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

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
		std::unique_ptr<AtmosphereImages> images;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel = Level::Info;
	};

	// The direction of a pixel of AtmosphereImages::view(): the angle from the vertical, and around it.
	struct Look { double angle; double around; };
	Look lookAt(std::uint32_t x, std::uint32_t y, double height)
	{
		constexpr std::uint32_t kHalf = AtmosphereImages::kViewHeight / 2;
		const double horizon = std::acos(-std::sqrt(1.0 - std::pow(kGround / (kGround + height), 2.0)));
		const double row = static_cast<double>(y % kHalf) / (kHalf - 1);
		const double angle = y < kHalf ? horizon * (1.0 - (1.0 - row) * (1.0 - row)) : horizon + (kPi - horizon) * row * row;
		return { angle, kPi * x / (AtmosphereImages::kViewWidth - 1) };
	}
}

// --- The formulas ---

TEST(Atmosphere, TheHorizonGoesDownWithTheHeight)
{
	EXPECT_EQ(horizonCosine(0.0f), 0.0f);
	for (const float height : { 0.001f, 1.0f, 10.0f, 100.0f }) {
		const double ratio = kGround / (kGround + height);
		EXPECT_NEAR(horizonCosine(height), -std::sqrt(1.0 - ratio * ratio), 1e-6) << height;
	}
}

TEST(Atmosphere, SpaceIsAHundredKilometresUpAndMuchFartherToTheSide)
{
	EXPECT_NEAR(distanceToSpace(0.0f, 1.0f), 100.0f, 0.01f);
	EXPECT_NEAR(distanceToSpace(40.0f, 1.0f), 60.0f, 0.01f);
	EXPECT_NEAR(distanceToSpace(0.0f, 0.0f), std::sqrt(kSpace * kSpace - kGround * kGround), 0.1);	// 1132 km
	EXPECT_NEAR(distanceToSpace(100.0f, 0.5f), 0.0f, 0.01f);
}

TEST(Atmosphere, TheCpuFindsTheExactTransmittance)
{
	for (const float haze : { 0.0f, 1.0f, 5.0f })
		for (const float height : { 0.0f, 0.002f, 1.0f, 8.0f, 60.0f })
			for (const float cosine : { 1.0f, 0.5f, 0.1f, 0.02f, 0.006f }) {
				SCOPED_TRACE(testing::Message() << "haze " << haze << ", height " << height << ", cosine " << cosine);
				const Vec3 found = sunTransmittance(height, cosine, haze);
				const Color expected = exactAt(height, cosine, haze);
				for (std::size_t c = 0; c < 3; ++c)
					EXPECT_NEAR(found[c], expected[c], 0.003) << c;
			}
}

TEST(Atmosphere, ALowSunIsOrange)
{
	const Vec3 noon = sunTransmittance(0.0f, 1.0f, 1.0f);
	EXPECT_NEAR(noon.x, 0.94f, 0.01f);
	EXPECT_NEAR(noon.y, 0.87f, 0.01f);
	EXPECT_NEAR(noon.z, 0.76f, 0.01f);
	const Vec3 evening = sunTransmittance(0.0f, 0.05f, 1.0f);	// 3 degrees above the horizon
	EXPECT_GT(evening.x, evening.y * 1.5f);
	EXPECT_GT(evening.y, evening.z * 2.0f);
}

TEST(Atmosphere, TheSunFadesWhileItSets)
{
	float previous = 1.0f;
	for (float cosine = 0.02f; cosine > -0.006f; cosine -= 0.0001f) {
		const float red = sunTransmittance(0.0f, cosine, 1.0f).x;
		EXPECT_LE(red, previous);
		EXPECT_LT(previous == 1.0f ? 0.0f : previous - red, 0.01f) << cosine;	// no jump
		previous = red;
	}
	EXPECT_EQ(sunTransmittance(0.0f, -0.005f, 1.0f), Vec3(0.0f));
	EXPECT_EQ(sunTransmittance(0.0f, -1.0f, 1.0f), Vec3(0.0f));
	EXPECT_GT(sunTransmittance(10.0f, -0.03f, 1.0f).x, 0.0f);	// a plane still sees it
}

TEST(Atmosphere, AHeightOutsideTheAirIsBroughtBack)
{
	EXPECT_EQ(sunTransmittance(-5.0f, 0.5f, 1.0f), sunTransmittance(0.0f, 0.5f, 1.0f));
	const Vec3 space = sunTransmittance(1000.0f, 0.5f, 1.0f);
	EXPECT_NEAR(space.z, 1.0f, 1e-4f);
	EXPECT_GT(airExtinction(0.0f, 1.0f).z, airExtinction(10.0f, 1.0f).z);
}

// --- The images ---

TEST_F(D3D12Atmosphere, OnlyWhatChangesIsComputed)
{
	AtmosphereState state;
	EXPECT_EQ(update(state), 3u);
	EXPECT_EQ(update(state), 0u);
	state.sunCosine = 0.5f;
	EXPECT_EQ(update(state), 1u);
	state.height = 0.01f;
	EXPECT_EQ(update(state), 1u);
	state.groundColor = Vec3(0.1f, 0.2f, 0.1f);
	EXPECT_EQ(update(state), 2u);
	state.haze = 2.0f;
	EXPECT_EQ(update(state), 3u);
	EXPECT_EQ(update(state), 0u);
}

TEST_F(D3D12Atmosphere, TheTransmittanceIsTheExactOne)
{
	for (const float haze : { 1.0f, 5.0f }) {
		update({ .haze = haze });
		const Image image = read(images->transmittance());
		ASSERT_EQ(image.pixels.size(), std::size_t{ AtmosphereImages::kTransmittanceWidth } * AtmosphereImages::kTransmittanceHeight);
		const double farthest = std::sqrt(kSpace * kSpace - kGround * kGround);
		for (std::uint32_t y = 0; y < AtmosphereImages::kTransmittanceHeight; y += 7)
			for (std::uint32_t x = 0; x < AtmosphereImages::kTransmittanceWidth; x += 15) {
				const double toHorizon = farthest * y / (AtmosphereImages::kTransmittanceHeight - 1);
				const double radius = std::sqrt(toHorizon * toHorizon + kGround * kGround);
				const double shortest = kSpace - radius;
				const double length = shortest + (toHorizon + farthest - shortest) * x / (AtmosphereImages::kTransmittanceWidth - 1);
				const double cosine = length <= 0.0 ? 1.0 : std::min(1.0, (kSpace * kSpace - radius * radius - length * length) / (2.0 * radius * length));
				if (cosine < -std::sqrt(1.0 - std::pow(kGround / radius, 2.0)) + 1e-6)
					continue;	// the horizon itself: the reference may see the ground
				const Color expected = exactAt(radius - kGround, cosine, haze, 3000);
				for (std::size_t c = 0; c < 3; ++c)
					EXPECT_NEAR(image.at(x, y)[c], expected[c], 0.004) << x << ", " << y << ", colour " << c << ", haze " << haze;
			}
	}
}

TEST_F(D3D12Atmosphere, TheLightScatteredSeveralTimesIsTheExactOne)
{
	update({});
	const Image image = read(images->scattered());
	ASSERT_EQ(image.pixels.size(), 1024u);
	struct Place { std::uint32_t x; std::uint32_t y; };
	for (const Place& place : { Place{ 31, 0 }, Place{ 20, 0 }, Place{ 17, 1 }, Place{ 24, 6 } }) {
		const double sunUp = place.x / 31.0 * 2.0 - 1.0;
		const double height = place.y / 31.0 * 100.0;
		constexpr int kUp = 96;
		constexpr int kAround = 8;
		Color second{}, sentBack{};
		for (int i = 0; i < kUp * kAround; ++i) {
			const double up = 1.0 - 2.0 * (i / kAround + 0.5) / kUp;
			const double around = 2.0 * kPi * (i % kAround + 0.5) / kAround;
			const double flat = std::sqrt(1.0 - up * up);
			const Met met = follow(height, { flat * std::cos(around), flat * std::sin(around), up }, sunUp, 1.0, 0.3, 60,
				std::pair(1.0 / (4.0 * kPi), 1.0 / (4.0 * kPi)), kNothingAround);
			for (std::size_t c = 0; c < 3; ++c) {
				second[c] += met.light[c] / (kUp * kAround);
				sentBack[c] += met.scattered[c] / (kUp * kAround);
			}
		}
		Color expected{};
		for (std::size_t c = 0; c < 3; ++c)
			expected[c] = second[c] / (1.0 - sentBack[c]);
		expectNear(image.at(place.x, place.y), expected, 0.05, "sun " + std::to_string(sunUp) + ", height " + std::to_string(height));
	}
}

TEST_F(D3D12Atmosphere, TheSkyIsTheExactOne)
{
	struct Case { float sunCosine; float height; };
	for (const Case& c : { Case{ 0.8f, 0.0f }, Case{ 0.1f, 0.002f }, Case{ -0.05f, 0.002f }, Case{ 0.5f, 10.0f } }) {
		update({ .sunCosine = c.sunCosine, .height = c.height });
		const Image view = read(images->view());
		const Image scattered = read(images->scattered());
		ASSERT_EQ(view.pixels.size(), std::size_t{ AtmosphereImages::kViewWidth } * AtmosphereImages::kViewHeight);
		// The test before this one checks these: here, they are read as the shader does.
		const auto around = [&](double height, double sunUp) {
			const double x = std::clamp((sunUp * 0.5 + 0.5) * 31.0, 0.0, 31.0);
			const double y = std::clamp(height / 100.0 * 31.0, 0.0, 31.0);
			const std::uint32_t left = std::min(static_cast<std::uint32_t>(x), 30u);
			const std::uint32_t top = std::min(static_cast<std::uint32_t>(y), 30u);
			Color result{};
			for (std::size_t i = 0; i < 3; ++i)
				result[i] = std::lerp(std::lerp(scattered.at(left, top)[i], scattered.at(left + 1, top)[i], x - left),
					std::lerp(scattered.at(left, top + 1)[i], scattered.at(left + 1, top + 1)[i], x - left), y - top);
			return result;
		};
		for (const std::uint32_t y : { 0u, 20u, 45u, 51u, 57u, 70u, 107u })
			for (const std::uint32_t x : { 0u, 40u, 100u, 191u }) {
				const Look look = lookAt(x, y, c.height);
				const Ray ray{ std::sin(look.angle) * std::cos(look.around), std::sin(look.angle) * std::sin(look.around), std::cos(look.angle) };
				const double withSun = ray.side * std::sqrt(1.0 - c.sunCosine * c.sunCosine) + ray.up * c.sunCosine;
				constexpr double g = 0.8;
				const double air = 3.0 / (16.0 * kPi) * (1.0 + withSun * withSun);
				const double dust = 3.0 / (8.0 * kPi) * (1.0 - g * g) * (1.0 + withSun * withSun) / ((2.0 + g * g) * std::pow(1.0 + g * g - 2.0 * g * withSun, 1.5));
				const Met met = follow(c.height, ray, c.sunCosine, 1.0, 0.3, 400, std::pair(air, dust), around);
				expectNear(view.at(x, y), met.light, 0.05, "sun " + std::to_string(c.sunCosine) + ", height " + std::to_string(c.height)
					+ ", pixel " + std::to_string(x) + ", " + std::to_string(y));
			}
	}
}

TEST_F(D3D12Atmosphere, TheSkyIsBlueAtNoonAndOrangeInTheEvening)
{
	update({ .sunCosine = 0.9f });
	const Image noon = read(images->view());
	const Color zenith = noon.at(191, 0);
	EXPECT_GT(zenith[2], zenith[1] * 1.3);
	EXPECT_GT(zenith[1], zenith[0] * 1.3);
	// A clear sky gives a few thousand cd/m2 for 120 000 lux.
	EXPECT_GT(brightness(zenith) * 120'000.0, 1'000.0);
	EXPECT_LT(brightness(zenith) * 120'000.0, 10'000.0);

	update({ .sunCosine = 0.02f });
	const Image evening = read(images->view());
	const Color nearSun = evening.at(0, AtmosphereImages::kViewHeight / 2 - 4);
	EXPECT_GT(nearSun[0], nearSun[1] * 1.2);
	EXPECT_GT(nearSun[1], nearSun[2] * 1.5);
	EXPECT_LT(brightness(evening.at(191, 0)), brightness(zenith) * 0.3);

	update({ .sunCosine = -0.5f });	// 30 degrees below the horizon
	for (const Color& pixel : read(images->view()).pixels)
		ASSERT_LT(brightness(pixel), 1e-5);
}

TEST_F(D3D12Atmosphere, EveryPixelIsANumber)
{
	for (const float haze : { 0.0f, 1.0f, 10.0f })
		for (const float sunCosine : { -1.0f, -0.01f, 0.0f, 0.3f, 1.0f })
			for (const float height : { 0.0f, 0.5f, 100.0f }) {
				update({ .haze = haze, .sunCosine = sunCosine, .height = height });
				for (const Color& pixel : read(images->view()).pixels)
					for (const double value : pixel)
						ASSERT_TRUE(value >= 0.0 && value < 1000.0) << value << ", haze " << haze << ", sun " << sunCosine << ", height " << height;
			}
	for (const Color& pixel : read(images->scattered()).pixels)
		ASSERT_TRUE(pixel[2] >= 0.0 && pixel[2] < 1.0) << pixel[2];
}

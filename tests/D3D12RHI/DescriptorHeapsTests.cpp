#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "D3D12/DescriptorHeaps.h"
#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "RHI/Device.h"
#include "RHI/Sampler.h"

// ADR-0020, section 7: the heaps of texture views, texture tables and sampler tables. What shaders
// read through them is in TextureBindingTests.cpp. These tests need a GPU that runs Direct3D 12; on
// a machine without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::d3d12::DescriptorHeaps;
	using lattice::d3d12::Sampler;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Filter;
	using lattice::rhi::SamplerDesc;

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

	class D3D12DescriptorHeaps : public ::testing::Test {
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
			heaps = DescriptorHeaps::create(device->nativeDevice());
			ASSERT_NE(heaps, nullptr);
			heaps->beginFrame(0);
			viewSize = device->nativeDevice().GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

			D3D12_HEAP_PROPERTIES heap{};
			heap.Type = D3D12_HEAP_TYPE_DEFAULT;
			D3D12_RESOURCE_DESC desc{};
			desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
			desc.Width = 4;
			desc.Height = 4;
			desc.DepthOrArraySize = 1;
			desc.MipLevels = 1;
			desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
			desc.SampleDesc.Count = 1;
			ASSERT_TRUE(SUCCEEDED(device->nativeDevice().CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&texture))));
		}

		void TearDown() override
		{
			texture.Reset();
			heaps.reset();
			device.reset();
			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		// A sampler as createSampler fills it.
		Sampler sampler(const SamplerDesc& desc)
		{
			return *device->sampler(device->createSampler(desc));
		}

		std::size_t errorCount()
		{
			Logger::getInstance().flush();
			return errors.size();
		}

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<DescriptorHeaps> heaps;
		Microsoft::WRL::ComPtr<ID3D12Resource> texture;
		std::uint64_t viewSize = 0;
	private:
		Level _previousLevel = Level::Info;
	};
}

TEST_F(D3D12DescriptorHeaps, EachViewHasItsPlaceUntilTheHeapIsFull)
{
	std::vector<SIZE_T> places;
	for (std::uint32_t i = 0; i < DescriptorHeaps::kMaxTextures; ++i)
		places.push_back(heaps->addView(*texture.Get()).ptr);
	EXPECT_EQ(heaps->addView(*texture.Get()).ptr, 0u);

	std::sort(places.begin(), places.end());
	EXPECT_NE(places.front(), 0u);
	EXPECT_EQ(std::adjacent_find(places.begin(), places.end()), places.end());
}

TEST_F(D3D12DescriptorHeaps, AViewGivenBackIsUsedAgain)
{
	D3D12_CPU_DESCRIPTOR_HANDLE last{};
	for (std::uint32_t i = 0; i < DescriptorHeaps::kMaxTextures; ++i)
		last = heaps->addView(*texture.Get());
	heaps->removeView(last);
	EXPECT_EQ(heaps->addView(*texture.Get()).ptr, last.ptr);
}

TEST_F(D3D12DescriptorHeaps, TheTablesOfAFrameFollowEachOther)
{
	const std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> views{ heaps->addView(*texture.Get()), {}, {}, {} };
	const auto a = heaps->textureTable(views);
	const auto b = heaps->textureTable(views);
	ASSERT_TRUE(a.has_value());
	ASSERT_TRUE(b.has_value());
	EXPECT_EQ(b->ptr - a->ptr, 4 * viewSize);
}

TEST_F(D3D12DescriptorHeaps, EachFrameInFlightHasItsPart)
{
	const std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> views(1);
	const auto first = heaps->textureTable(views);
	heaps->beginFrame(1);
	const auto second = heaps->textureTable(views);
	heaps->beginFrame(0);
	const auto again = heaps->textureTable(views);
	ASSERT_TRUE(first && second && again);
	EXPECT_EQ(second->ptr - first->ptr, DescriptorHeaps::kTablePlacesPerFrame * viewSize);
	EXPECT_EQ(again->ptr, first->ptr);
}

TEST_F(D3D12DescriptorHeaps, AFrameWithoutPlaceLeftGivesNothing)
{
	const std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> views(16);
	for (std::uint32_t i = 0; i < DescriptorHeaps::kTablePlacesPerFrame / 16; ++i)
		ASSERT_TRUE(heaps->textureTable(views).has_value()) << i;
	EXPECT_EQ(errorCount(), 0u);
	EXPECT_FALSE(heaps->textureTable(views).has_value());
	EXPECT_EQ(errorCount(), 1u);

	heaps->beginFrame(1);
	EXPECT_TRUE(heaps->textureTable(views).has_value());
}

TEST_F(D3D12DescriptorHeaps, TheSameSamplersInTheSameOrderShareATable)
{
	const Sampler smooth = sampler({});
	const Sampler sharp = sampler({ Filter::Nearest, Filter::Nearest });
	const auto a = heaps->samplerTable(std::vector{ smooth, sharp });
	const auto b = heaps->samplerTable(std::vector{ sharp, smooth });
	const auto c = heaps->samplerTable(std::vector{ smooth });
	ASSERT_TRUE(a && b && c);
	EXPECT_NE(a->ptr, b->ptr);
	EXPECT_NE(a->ptr, c->ptr);	// a longer table is not the same
	heaps->beginFrame(1);
	EXPECT_EQ(heaps->samplerTable(std::vector{ smooth, sharp })->ptr, a->ptr);
	EXPECT_EQ(heaps->samplerTable(std::vector{ sharp, smooth })->ptr, b->ptr);
}

TEST_F(D3D12DescriptorHeaps, AFullSamplerHeapGivesNothingNew)
{
	// Tables of 8 samplers, each one the binary digits of its number: all different.
	const Sampler smooth = sampler({});
	const Sampler sharp = sampler({ Filter::Nearest, Filter::Nearest });
	const auto table = [&](std::uint32_t number) {
		std::vector<Sampler> samplers;
		for (std::uint32_t bit = 0; bit < 8; ++bit)
			samplers.push_back((number >> bit) & 1 ? sharp : smooth);
		return heaps->samplerTable(samplers);
	};
	static_assert(DescriptorHeaps::kSamplerPlaces / 8 == 256);
	const auto first = table(0);
	for (std::uint32_t i = 1; i < 256; ++i)
		ASSERT_TRUE(table(i).has_value()) << i;
	EXPECT_EQ(errorCount(), 0u);
	EXPECT_FALSE(heaps->samplerTable(std::vector{ smooth }).has_value());
	EXPECT_EQ(errorCount(), 1u);
	EXPECT_EQ(table(0)->ptr, first->ptr);	// the ones made still work
}

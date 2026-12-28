#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "D3D12/DescriptorHeaps.h"
#include "D3D12/Device.h"
#include "D3D12/Texture.h"
#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "RHI/Format.h"
#include "RHI/Texture.h"
#include "Support/DeviceTest.h"

// The views of the textures and of the storage buffers in the descriptor heaps of Direct3D 12: which ones
// they have, and that they come back. What the textures do is tested on each backend, in tests/RHI.

namespace {
	using lattice::Logger;
	using lattice::d3d12::DescriptorHeaps;
	using lattice::d3d12::Device;
	using lattice::d3d12::Texture;
	using lattice::rhi::BufferDesc;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::BufferUsage;
	using lattice::rhi::Format;
	using lattice::rhi::TextureDesc;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::TextureLevel;
	using lattice::rhi::TextureUsage;

	// Those of a storage texture.
	constexpr std::array<Format, 4> kFormats{ Format::RGBA8Unorm, Format::RGBA16Float, Format::R32Float, Format::R32Uint };

	class D3D12TextureViews : public lattice::tests::DeviceTest {
	protected:
		Device& native() { return static_cast<Device&>(*device); }

		static TextureDesc describe(TextureUsage usage, Format format, std::uint32_t width, std::uint32_t height, std::uint32_t levelCount = 1)
		{
			TextureDesc desc;
			desc.usage = usage;
			desc.format = format;
			desc.width = width;
			desc.height = height;
			desc.levelCount = levelCount;
			desc.name = "Views test";
			return desc;
		}

		// The one error logged since the last call has this text.
		void expectError(std::string_view text)
		{
			Logger::getInstance().flush();
			EXPECT_EQ(errors.size(), 1u);
			const std::string error = errors.empty() ? std::string() : errors.front();
			errors.clear();
			EXPECT_NE(error.find(text), std::string::npos) << error;
		}
	};
}

TEST_P(D3D12TextureViews, ARenderTargetHasAViewToDrawAndOneToRead)
{
	for (const Format format : { Format::RGBA16Float, Format::RG16Float, Format::RGBA8Unorm, Format::RGBA8UnormSrgb, Format::BGRA8UnormSrgb }) {
		const TextureHandle handle = device->createTexture(describe(TextureUsage::RenderTarget, format, 20, 10));
		ASSERT_FALSE(handle.isNull());
		const Texture* texture = native().texture(handle);
		ASSERT_NE(texture, nullptr);
		EXPECT_NE(texture->rtv.ptr, 0u);
		EXPECT_NE(texture->srv.ptr, 0u);
		EXPECT_EQ(texture->dsv.ptr, 0u);
		EXPECT_EQ(texture->format, format);
	}
}

TEST_P(D3D12TextureViews, OneMoreRenderTargetThanTheHeapHoldsIsAnError)
{
	std::vector<TextureHandle> targets;
	for (std::uint32_t i = 0; i < Device::kMaxRenderTargets; ++i)
		targets.push_back(device->createTexture(describe(TextureUsage::RenderTarget, Format::RGBA8Unorm, 4, 4)));
	EXPECT_TRUE(std::none_of(targets.begin(), targets.end(), [](TextureHandle t) { return t.isNull(); }));
	EXPECT_TRUE(device->createTexture(describe(TextureUsage::RenderTarget, Format::RGBA16Float, 20, 10)).isNull());
	expectError("all in use");

	// Both views come back once the GPU is done.
	device->destroy(targets.back());
	device->waitIdle();
	EXPECT_FALSE(device->createTexture(describe(TextureUsage::RenderTarget, Format::RGBA16Float, 20, 10)).isNull());
}

TEST_P(D3D12TextureViews, ManyRenderTargetsInARowNeverRunOutOfViews)
{
	for (std::uint32_t i = 0; i < 3 * Device::kMaxRenderTargets; ++i) {
		const TextureHandle texture = device->createTexture(describe(TextureUsage::RenderTarget, Format::RGBA8Unorm, 4, 4));
		ASSERT_FALSE(texture.isNull()) << i;
		device->destroy(texture);
		device->waitIdle();
	}
}

TEST_P(D3D12TextureViews, ASampledTextureTakesNoDepthView)
{
	const std::vector<std::byte> pixels(4 * 4 * 4);
	const TextureLevel level{ pixels.data() };
	TextureDesc desc = describe(TextureUsage::Sampled, Format::RGBA8Unorm, 4, 4);
	desc.levels = { &level, 1 };
	for (std::uint32_t i = 0; i < Device::kMaxDepthTargets + 1; ++i)
		ASSERT_FALSE(device->createTexture(desc).isNull()) << i;
}

TEST_P(D3D12TextureViews, ASampledTextureCanBeDestroyedBeforeItsCopyIsSent)
{
	const std::vector<std::byte> pixels(20 * 20 * 4);
	const TextureLevel level{ pixels.data() };
	TextureDesc desc = describe(TextureUsage::Sampled, Format::RGBA8Unorm, 20, 20);
	desc.levels = { &level, 1 };
	const TextureHandle texture = device->createTexture(desc);
	device->destroy(texture);
	device->waitIdle();
	EXPECT_EQ(native().texture(texture), nullptr);
}

TEST_P(D3D12TextureViews, AStorageTextureHasItsViewsInEveryFormat)
{
	for (const Format format : kFormats) {
		SCOPED_TRACE(static_cast<int>(format));
		const TextureHandle handle = device->createTexture(describe(TextureUsage::Storage, format, 64, 32));
		const Texture* texture = native().texture(handle);
		ASSERT_NE(texture, nullptr);
		EXPECT_EQ(texture->format, format);
		EXPECT_NE(texture->srv.ptr, 0u);
		EXPECT_EQ(texture->uavs.size(), 1u);
		EXPECT_EQ(texture->rtv.ptr, 0u);
		EXPECT_EQ(texture->dsv.ptr, 0u);
	}
}

TEST_P(D3D12TextureViews, EachLevelOfAStorageTextureHasItsOwnView)
{
	const Texture* texture = native().texture(device->createTexture(describe(TextureUsage::Storage, Format::R32Float, 64, 32, 7)));
	ASSERT_NE(texture, nullptr);
	EXPECT_EQ(texture->resource->GetDesc().MipLevels, 7u);	// 64, 32, 16, 8, 4, 2, 1
	ASSERT_EQ(texture->uavs.size(), 7u);
	for (std::size_t i = 1; i < texture->uavs.size(); ++i)
		EXPECT_NE(texture->uavs[i].ptr, texture->uavs[i - 1].ptr);
}

TEST_P(D3D12TextureViews, TheViewsOfAStorageTextureComeBack)
{
	// 5 views each (4 levels): the heap is full after 1638 of them, and the last one fails halfway.
	const TextureDesc desc = describe(TextureUsage::Storage, Format::R32Uint, 8, 8, 4);
	for (int round = 0; round < 2; ++round) {
		std::vector<TextureHandle> textures;
		for (std::uint32_t i = 0; i < DescriptorHeaps::kMaxViews / 5; ++i) {
			textures.push_back(device->createTexture(desc));
			ASSERT_FALSE(textures.back().isNull()) << round << ", " << i;
		}
		EXPECT_TRUE(device->createTexture(desc).isNull());
		expectError("views of textures and buffers are all in use");
		// What the failure took is free again: there is room for one smaller texture.
		textures.push_back(device->createTexture(describe(TextureUsage::Storage, Format::R32Uint, 8, 8)));
		EXPECT_FALSE(textures.back().isNull());
		for (const TextureHandle texture : textures)
			device->destroy(texture);
		device->waitIdle();
	}
}

TEST_P(D3D12TextureViews, ACubeHasSixFacesAndAViewPerLevel)
{
	for (const Format format : kFormats) {
		TextureDesc desc = describe(TextureUsage::Storage, format, 16, 16, 5);
		desc.isCube = true;
		const Texture* texture = native().texture(device->createTexture(desc));
		ASSERT_NE(texture, nullptr);
		EXPECT_TRUE(texture->isCube);
		EXPECT_EQ(texture->resource->GetDesc().DepthOrArraySize, 6u);
		EXPECT_EQ(texture->uavs.size(), 5u);
		EXPECT_NE(texture->srv.ptr, 0u);
	}
}

TEST_P(D3D12TextureViews, ADestroyedBufferGivesItsViewsBack)
{
	// Two views each: without them back, the heap would be full halfway.
	for (std::uint32_t i = 0; i < 4; ++i) {
		std::vector<BufferHandle> buffers;
		for (std::uint32_t j = 0; j < DescriptorHeaps::kMaxViews / 6; ++j) {
			BufferDesc desc;
			desc.usage = BufferUsage::Storage;
			desc.size = 16;
			desc.stride = 16;
			buffers.push_back(device->createBuffer(desc));
			ASSERT_FALSE(buffers.back().isNull()) << i << ", " << j;
		}
		for (const BufferHandle handle : buffers)
			device->destroy(handle);
		device->waitIdle();
	}
}

INSTANTIATE_TEST_SUITE_P(Backend, D3D12TextureViews, testing::Values(lattice::rhi::Backend::D3D12), lattice::tests::backendName);

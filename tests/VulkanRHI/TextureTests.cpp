#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/CommandList.h"
#include "RHI/Readback.h"
#include "RHI/Texture.h"
#include "Vulkan/Buffer.h"
#include "Vulkan/CommandList.h"
#include "Vulkan/Device.h"
#include "Vulkan/ImageBarrier.h"
#include "Vulkan/Texture.h"

// ADR-0027, section 12, step 8: the textures of the Vulkan backend. What a description can hold is in RHI/TextureDescTests.cpp.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Vec4;
	using lattice::rhi::Format;
	using lattice::rhi::ResourceState;
	using lattice::rhi::TextureDesc;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::TextureLevel;
	using lattice::rhi::TextureUsage;
	using lattice::vulkan::Device;
	using lattice::vulkan::Functions;
	using lattice::vulkan::LevelLayout;
	using lattice::vulkan::levelLayoutsOf;
	using lattice::vulkan::Texture;

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& messages) : _messages(messages) {}
		void write(Level level, Category category, std::string_view message, std::string_view) override
		{
			if (category == Category::Renderer && level >= Level::Warn)
				_messages.emplace_back(message);
		}
	private:
		std::vector<std::string>& _messages;
	};

	TextureDesc makeDesc(TextureUsage usage = TextureUsage::RenderTarget, Format format = Format::RGBA8Unorm, std::uint32_t width = 40, std::uint32_t height = 20)
	{
		TextureDesc desc;
		desc.usage = usage;
		desc.format = format;
		desc.width = width;
		desc.height = height;
		desc.name = "Test texture";
		return desc;
	}

	class VulkanTexture : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
			device = Device::create();
			ASSERT_NE(device, nullptr);
			list = device->createCommandList();
		}

		void TearDown() override
		{
			if (device != nullptr)
				device->waitIdle();
			list.reset();
			device.reset();		// the validation layer names here what was not destroyed
			EXPECT_TRUE(messages.empty()) << messages.front();
			Logger::getInstance().clearSinks();
		}

		// The one message since the last call has this text.
		void expectMessage(std::string_view text)
		{
			Logger::getInstance().flush();
			ASSERT_EQ(messages.size(), 1u);
			EXPECT_NE(messages.front().find(text), std::string::npos) << messages.front();
			messages.clear();
		}
		// A creation that Vulkan refuses: its reason, then the name of the texture.
		void expectRefusedByVulkan(std::string_view text)
		{
			Logger::getInstance().flush();
			EXPECT_TRUE(device->createTexture(makeDesc()).isNull());
			ASSERT_EQ(messages.size(), 2u);
			EXPECT_NE(messages[0].find(text), std::string::npos) << messages[0];
			EXPECT_NE(messages[1].find("Test texture"), std::string::npos) << messages[1];
			messages.clear();
		}

		// The table is const only for its users: the instance of the test is not.
		Functions& functions() { return const_cast<Functions&>(device->instance().functions()); }

		// A sampled texture whose bytes are all different from their neighbours, with extra bytes after each row, then its bytes read
		// back: the same, without the extra ones. All the levels at once.
		void expectFilled(Format format, std::uint32_t width, std::uint32_t height, std::uint32_t levelCount, std::uint32_t extra = 0)
		{
			SCOPED_TRACE(testing::Message() << "format " << static_cast<int>(format) << ", " << width << "x" << height << ", " << levelCount << " levels");
			const std::vector<LevelLayout> layouts = levelLayoutsOf(format, { width, height }, levelCount);
			std::vector<std::vector<std::byte>> pixels(levelCount);
			std::vector<TextureLevel> levels(levelCount);
			std::vector<std::byte> expected;
			for (std::uint32_t level = 0; level < levelCount; ++level) {
				const std::uint32_t pitch = layouts[level].rowSize + extra;
				pixels[level].resize(std::size_t{ pitch } * layouts[level].rowCount, std::byte{ 0xEE });
				for (std::uint32_t row = 0; row < layouts[level].rowCount; ++row) {
					for (std::uint32_t i = 0; i < layouts[level].rowSize; ++i) {
						const std::byte value{ static_cast<unsigned char>(i * 7 + row * 31 + level * 101) };
						pixels[level][std::size_t{ row } * pitch + i] = value;
						expected.push_back(value);
					}
				}
				levels[level] = { pixels[level].data(), extra != 0 ? pitch : 0 };
			}
			TextureDesc desc = makeDesc(TextureUsage::Sampled, format, width, height);
			desc.levels = levels;
			const TextureHandle handle = device->createTexture(desc);
			ASSERT_FALSE(handle.isNull());
			for (std::vector<std::byte>& level : pixels)
				std::fill(level.begin(), level.end(), std::byte{ 0 });	// the caller can reuse them at once
			EXPECT_TRUE(readBack(*device->texture(handle), layouts, expected.size()) == expected);
			device->destroy(handle);
		}

		// Straight with Vulkan, since readTexture refuses the compressed formats. The image must be ready for shaders.
		std::vector<std::byte> readBack(const Texture& texture, std::span<const LevelLayout> layouts, std::size_t size)
		{
			lattice::vulkan::MemoryAllocator memory(device->instance(), device->card(), device->logicalDevice());
			const auto copy = lattice::vulkan::makeBuffer(device->instance(), device->card(), device->logicalDevice(), memory, size,
				VK_BUFFER_USAGE_TRANSFER_DST_BIT, lattice::vulkan::MemoryUse::Readback);
			if (!copy) {
				ADD_FAILURE() << "no buffer for the pixels";
				return {};
			}
			const Functions& table = device->instance().functions();
			device->beginFrame();
			list->begin();
			const VkCommandBuffer commands = static_cast<lattice::vulkan::CommandList&>(*list).handle();	// begin() can change it
			VkImageMemoryBarrier2 toCopy{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
			toCopy.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
			toCopy.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
			toCopy.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
			toCopy.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
			toCopy.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			toCopy.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			toCopy.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			toCopy.image = texture.image;
			toCopy.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1 };
			VkDependencyInfo before{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
			before.imageMemoryBarrierCount = 1;
			before.pImageMemoryBarriers = &toCopy;
			table.vkCmdPipelineBarrier2(commands, &before);

			std::vector<VkBufferImageCopy> regions(layouts.size());
			for (std::size_t level = 0; level < layouts.size(); ++level) {
				regions[level].bufferOffset = layouts[level].offset;
				regions[level].imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, static_cast<std::uint32_t>(level), 0, 1 };
				regions[level].imageExtent = { layouts[level].width, layouts[level].height, 1 };
			}
			const auto copyImage = reinterpret_cast<PFN_vkCmdCopyImageToBuffer>(table.vkGetInstanceProcAddr(device->instance().handle(), "vkCmdCopyImageToBuffer"));
			copyImage(commands, texture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, copy->buffer, static_cast<std::uint32_t>(regions.size()), regions.data());

			VkMemoryBarrier2 toProgram{ VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
			toProgram.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
			toProgram.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
			toProgram.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
			toProgram.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
			VkDependencyInfo after{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
			after.memoryBarrierCount = 1;
			after.pMemoryBarriers = &toProgram;
			table.vkCmdPipelineBarrier2(commands, &after);
			list->end();
			device->submit(*list);
			device->endFrame();
			device->waitIdle();

			std::vector<std::byte> bytes(size);
			std::memcpy(bytes.data(), copy->allocation.mapped, size);
			lattice::vulkan::destroyBuffer(device->instance(), device->logicalDevice(), memory, *copy);
			return bytes;
		}

		std::vector<std::string> messages;
		std::unique_ptr<Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
	};

	VKAPI_ATTR VkResult VKAPI_CALL refuseImage(VkDevice, const VkImageCreateInfo*, const VkAllocationCallbacks*, VkImage*)
	{
		return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}
	VKAPI_ATTR VkResult VKAPI_CALL refuseBuffer(VkDevice, const VkBufferCreateInfo*, const VkAllocationCallbacks*, VkBuffer*)
	{
		return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}
	VKAPI_ATTR VkResult VKAPI_CALL refuseBinding(VkDevice, VkImage, VkDeviceMemory, VkDeviceSize)
	{
		return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}
	VKAPI_ATTR VkResult VKAPI_CALL refuseView(VkDevice, const VkImageViewCreateInfo*, const VkAllocationCallbacks*, VkImageView*)
	{
		return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}
}

TEST(VulkanLevelLayouts, FollowEachOther)
{
	const std::vector<LevelLayout> layouts = levelLayoutsOf(Format::RGBA8Unorm, { 4, 2 }, 3);
	ASSERT_EQ(layouts.size(), 3u);
	const std::uint64_t offsets[] = { 0, 32, 40 };
	const std::uint32_t widths[] = { 4, 2, 1 };
	const std::uint32_t heights[] = { 2, 1, 1 };	// never 0
	for (std::size_t level = 0; level < 3; ++level) {
		SCOPED_TRACE(level);
		EXPECT_EQ(layouts[level].offset, offsets[level]);
		EXPECT_EQ(layouts[level].width, widths[level]);
		EXPECT_EQ(layouts[level].height, heights[level]);
		EXPECT_EQ(layouts[level].rowSize, widths[level] * 4);
		EXPECT_EQ(layouts[level].rowCount, heights[level]);
	}
}

TEST(VulkanLevelLayouts, CompressedOnesHaveWholeBlocks)
{
	const std::vector<LevelLayout> layouts = levelLayoutsOf(Format::BC7Unorm, { 12, 8 }, 4);
	ASSERT_EQ(layouts.size(), 4u);
	const std::uint64_t offsets[] = { 0, 96, 128, 144 };
	const std::uint32_t widths[] = { 12, 6, 3, 1 };		// in pixels
	const std::uint32_t rowSizes[] = { 48, 32, 16, 16 };	// 3, 2, 1 and 1 blocks
	const std::uint32_t rowCounts[] = { 2, 1, 1, 1 };
	for (std::size_t level = 0; level < 4; ++level) {
		SCOPED_TRACE(level);
		EXPECT_EQ(layouts[level].offset, offsets[level]);
		EXPECT_EQ(layouts[level].width, widths[level]);
		EXPECT_EQ(layouts[level].rowSize, rowSizes[level]);
		EXPECT_EQ(layouts[level].rowCount, rowCounts[level]);
	}
}

TEST_F(VulkanTexture, IsFilledWithItsPixels)
{
	expectFilled(Format::RGBA8Unorm, 64, 32, 1);
	expectFilled(Format::RGBA8UnormSrgb, 64, 32, 7);
	expectFilled(Format::RGBA8Unorm, 5, 3, 3);			// sizes that are not powers of 2
	expectFilled(Format::RGBA8Unorm, 5, 3, 3, 12);		// something between the rows
	expectFilled(Format::RGBA8Unorm, 1, 1, 1);
	expectFilled(Format::R8Unorm, 64, 32, 1);
	expectFilled(Format::R8Unorm, 5, 3, 1);			// one byte per pixel: rows of 5 bytes
}

TEST_F(VulkanTexture, ACompressedOneToo)
{
	expectFilled(Format::BC5Unorm, 64, 32, 7);
	expectFilled(Format::BC7Unorm, 12, 8, 4);
	expectFilled(Format::BC7UnormSrgb, 12, 8, 4, 16);
}

TEST_F(VulkanTexture, SeveralFilledAtOnceAndDestroyedAtOnce)
{
	// Their copies wait in the same batch, and need them until it is done.
	const std::vector<std::uint32_t> pixels(256 * 256, 0xFF00FF00);
	const TextureLevel level{ pixels.data() };
	TextureDesc desc = makeDesc(TextureUsage::Sampled, Format::RGBA8Unorm, 256, 256);
	desc.levels = { &level, 1 };
	for (int i = 0; i < 20; ++i) {
		const TextureHandle handle = device->createTexture(desc);
		ASSERT_FALSE(handle.isNull());
		device->destroy(handle);
	}
	expectFilled(Format::RGBA8Unorm, 16, 16, 5);
}

TEST_F(VulkanTexture, WithoutAStagingBufferItIsRefused)
{
	const std::uint32_t pixel = 0;
	const TextureLevel level{ &pixel };
	TextureDesc desc = makeDesc(TextureUsage::Sampled, Format::RGBA8Unorm, 1, 1);
	desc.levels = { &level, 1 };
	Functions& table = functions();
	const Functions real = table;
	table.vkCreateBuffer = refuseBuffer;
	EXPECT_TRUE(device->createTexture(desc).isNull());
	table = real;
	ASSERT_EQ(messages.size(), 2u);		// why, then which texture
	EXPECT_NE(messages[1].find("\"Test texture\": its pixels could not be recorded"), std::string::npos) << messages[1];
	messages.clear();
	EXPECT_FALSE(device->createTexture(desc).isNull());
}

TEST_F(VulkanTexture, EachUsageSaysWhatVulkanCanDo)
{
	using lattice::vulkan::imageUsageOf;
	EXPECT_TRUE(imageUsageOf(TextureUsage::DepthTarget) & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
	EXPECT_TRUE(imageUsageOf(TextureUsage::RenderTarget) & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
	EXPECT_TRUE(imageUsageOf(TextureUsage::Sampled) & VK_IMAGE_USAGE_TRANSFER_DST_BIT);
	EXPECT_TRUE(imageUsageOf(TextureUsage::Storage) & VK_IMAGE_USAGE_STORAGE_BIT);
	for (const TextureUsage usage : { TextureUsage::DepthTarget, TextureUsage::Sampled, TextureUsage::RenderTarget, TextureUsage::Storage }) {
		EXPECT_TRUE(imageUsageOf(usage) & VK_IMAGE_USAGE_SAMPLED_BIT);
		EXPECT_TRUE(imageUsageOf(usage) & VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
	}
}

TEST_F(VulkanTexture, KeepsWhatWasAsked)
{
	const TextureHandle handle = device->createTexture(makeDesc(TextureUsage::DepthTarget, Format::D32Float));
	const Texture* const texture = device->texture(handle);
	ASSERT_NE(texture, nullptr);
	EXPECT_NE(texture->image, VkImage{ VK_NULL_HANDLE });
	EXPECT_NE(texture->view, VkImageView{ VK_NULL_HANDLE });
	EXPECT_EQ(texture->size.width, 40u);
	EXPECT_EQ(texture->size.height, 20u);
	EXPECT_EQ(texture->format, Format::D32Float);
	EXPECT_EQ(texture->usage, TextureUsage::DepthTarget);
	EXPECT_TRUE(texture->ownedByDevice);
	EXPECT_NE(device->createTexture(makeDesc()), handle);
	// Nobody destroys them: the device does.
}

TEST_F(VulkanTexture, EachFormatCanBeDrawnInto)
{
	// Its first state is RenderTarget: no barrier before.
	for (const Format format : { Format::RGBA8Unorm, Format::RGBA8UnormSrgb, Format::BGRA8UnormSrgb, Format::RGBA16Float, Format::RG16Float }) {
		SCOPED_TRACE(static_cast<int>(format));
		const TextureHandle target = device->createTexture(makeDesc(TextureUsage::RenderTarget, format));
		ASSERT_FALSE(target.isNull());
		device->beginFrame();
		list->begin();
		list->clearRenderTarget(target, Vec4(1.0f, 0.5f, 0.0f, 1.0f));
		list->end();
		device->submit(*list);
		device->endFrame();
		device->destroy(target);	// the GPU may still use it
	}
}

TEST_F(VulkanTexture, TheLargestSizeIsAccepted)
{
	EXPECT_FALSE(device->createTexture(makeDesc(TextureUsage::DepthTarget, Format::D32Float, 16384, 1)).isNull());
	EXPECT_FALSE(device->createTexture(makeDesc(TextureUsage::RenderTarget, Format::RGBA8Unorm, 1, 16384)).isNull());
}

TEST_F(VulkanTexture, IsReleasedOnceTheGpuIsDone)
{
	const TextureHandle handle = device->createTexture(makeDesc());
	device->beginFrame();
	device->destroy(handle);
	device->endFrame();
	EXPECT_NE(device->texture(handle), nullptr);
	for (std::uint32_t frame = 0; frame < lattice::rhi::kFramesInFlight; ++frame) {
		device->beginFrame();
		device->endFrame();
	}
	EXPECT_EQ(device->texture(handle), nullptr);

	device->destroy(TextureHandle{});	// nothing, and no error
	device->destroy(handle);
	expectMessage("Destroy of a texture already released");
}

TEST_F(VulkanTexture, DestroyedTwiceInAFrameIsReleasedOnce)
{
	const TextureHandle handle = device->createTexture(makeDesc());
	device->destroy(handle);
	device->destroy(handle);
	device->waitIdle();
	EXPECT_EQ(device->texture(handle), nullptr);
}

TEST_F(VulkanTexture, ItsPlaceIsUsedAgain)
{
	const std::size_t blocks = device->memory().blockCount();
	for (int i = 0; i < 40; ++i) {
		const TextureHandle handle = device->createTexture(makeDesc(TextureUsage::RenderTarget, Format::RGBA16Float, 1024, 1024));	// 8 MiB
		ASSERT_FALSE(handle.isNull());
		device->destroy(handle);
		device->waitIdle();
	}
	EXPECT_LE(device->memory().blockCount(), blocks + 1);
}

TEST_F(VulkanTexture, AnImageOfASwapChainIsNotTheirs)
{
	const Texture* const source = device->texture(device->createTexture(makeDesc()));
	Texture foreign = *source;
	foreign.ownedByDevice = false;
	const TextureHandle handle = device->addTexture(foreign);
	device->destroy(handle);
	expectMessage("only the swap chain can release it");
	device->removeTexture(handle);
}

TEST_F(VulkanTexture, AStorageTextureHasAViewForEachLevel)
{
	TextureDesc desc = makeDesc(TextureUsage::Storage, Format::RGBA16Float, 32, 32);
	desc.levelCount = 6;
	for (const bool isCube : { false, true }) {
		SCOPED_TRACE(isCube);
		desc.isCube = isCube;
		const TextureHandle handle = device->createTexture(desc);
		const Texture* const texture = device->texture(handle);
		ASSERT_NE(texture, nullptr);
		EXPECT_EQ(texture->isCube, isCube);
		EXPECT_EQ(texture->levelCount, 6u);
		EXPECT_EQ(texture->levelViews.size(), 6u);
	}
	const Texture* const drawn = device->texture(device->createTexture(makeDesc()));
	ASSERT_NE(drawn, nullptr);
	EXPECT_TRUE(drawn->levelViews.empty());		// nothing writes it but the draws
}

namespace {
	int viewsLeft = 0;
	PFN_vkCreateImageView realCreateImageView = nullptr;
	VKAPI_ATTR VkResult VKAPI_CALL onlySomeViews(VkDevice device, const VkImageViewCreateInfo* info, const VkAllocationCallbacks* allocator, VkImageView* view)
	{
		return viewsLeft-- > 0 ? realCreateImageView(device, info, allocator, view) : VK_ERROR_OUT_OF_HOST_MEMORY;
	}
}

// The views already made go with it: the validation layer names what is left at the end.
TEST_F(VulkanTexture, AStorageTextureWithoutAllItsViewsIsDestroyed)
{
	TextureDesc desc = makeDesc(TextureUsage::Storage);
	desc.levelCount = 4;
	realCreateImageView = functions().vkCreateImageView;
	functions().vkCreateImageView = onlySomeViews;
	viewsLeft = 3;	// the one of the whole texture, and two levels
	EXPECT_TRUE(device->createTexture(desc).isNull());
	functions().vkCreateImageView = realCreateImageView;
	Logger::getInstance().flush();
	ASSERT_EQ(messages.size(), 2u);
	EXPECT_NE(messages[0].find("view of a Vulkan image"), std::string::npos) << messages[0];
	messages.clear();
}

TEST_F(VulkanTexture, AWrongDescriptionIsRefused)
{
	EXPECT_TRUE(device->createTexture(makeDesc(TextureUsage::DepthTarget)).isNull());
	expectMessage("must be D32Float");
}

TEST_F(VulkanTexture, EachStateSaysWhatTheGpuDoes)
{
	using lattice::vulkan::imageUseOf;
	EXPECT_EQ(imageUseOf(ResourceState::Present)->layout, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
	EXPECT_EQ(imageUseOf(ResourceState::RenderTarget)->layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	EXPECT_EQ(imageUseOf(ResourceState::DepthWrite)->layout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
	EXPECT_EQ(imageUseOf(ResourceState::CopySource)->layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
	EXPECT_EQ(imageUseOf(ResourceState::ShaderRead)->layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
	EXPECT_EQ(imageUseOf(ResourceState::ComputeRead)->layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
	EXPECT_EQ(imageUseOf(ResourceState::ComputeRead)->stages, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
	EXPECT_EQ(imageUseOf(ResourceState::ShaderWrite)->layout, VK_IMAGE_LAYOUT_GENERAL);
	EXPECT_FALSE(imageUseOf(ResourceState::CopyDest));
	EXPECT_FALSE(imageUseOf(ResourceState::IndirectArgument));
}

TEST_F(VulkanTexture, GoesThroughItsStates)
{
	// The validation layer checks that each barrier starts from the real layout.
	const TextureHandle color = device->createTexture(makeDesc());
	const TextureHandle depth = device->createTexture(makeDesc(TextureUsage::DepthTarget, Format::D32Float));
	device->beginFrame();
	list->begin();
	list->clearRenderTarget(color, Vec4(1.0f, 0.0f, 0.0f, 1.0f));	// each barrier ends the rendering
	for (const ResourceState state : { ResourceState::ShaderRead, ResourceState::ComputeRead, ResourceState::CopySource }) {
		list->barrier(color, ResourceState::RenderTarget, state);
		list->barrier(color, state, state);		// nothing to do
		list->barrier(color, state, ResourceState::RenderTarget);
	}
	list->barrier(depth, ResourceState::DepthWrite, ResourceState::ShaderRead);
	list->barrier(depth, ResourceState::ShaderRead, ResourceState::ComputeRead);
	list->barrier(depth, ResourceState::ComputeRead, ResourceState::DepthWrite);
	list->end();
	device->submit(*list);
	device->endFrame();
}

TEST_F(VulkanTexture, AStateItWasNotCreatedForIsRefused)
{
	const TextureHandle color = device->createTexture(makeDesc());
	list->begin();
	for (const ResourceState state : { ResourceState::Present, ResourceState::DepthWrite, ResourceState::ShaderWrite, ResourceState::CopyDest, ResourceState::IndirectArgument }) {
		list->barrier(color, ResourceState::RenderTarget, state);
		expectMessage("this texture cannot be in the");
	}
	list->end();

	const std::unique_ptr<lattice::rhi::CommandList> compute = device->createCommandList(lattice::rhi::QueueType::Compute);
	compute->begin();
	compute->barrier(color, ResourceState::RenderTarget, ResourceState::ComputeRead);
	expectMessage("command list of the compute queue cannot use the RenderTarget state");
	compute->end();
}

TEST_F(VulkanTexture, EachOfItsLevelsIsRead)
{
	// Sampled: no barrier, and it is ready for the shaders again after, so it can be read twice.
	const std::vector<std::uint32_t> pixels[] = { std::vector<std::uint32_t>(5 * 3, 0x11223344), { 1, 2 }, { 7 } };
	const TextureLevel levels[] = { { pixels[0].data() }, { pixels[1].data() }, { pixels[2].data() } };
	TextureDesc desc = makeDesc(TextureUsage::Sampled, Format::RGBA8Unorm, 5, 3);
	desc.levels = levels;
	const TextureHandle texture = device->createTexture(desc);
	for (int time = 0; time < 2; ++time) {
		lattice::rhi::ReadbackHandle readbacks[3];
		device->beginFrame();
		list->begin();
		for (std::uint32_t level = 0; level < 3; ++level)
			readbacks[level] = list->readTexture(texture, level);
		EXPECT_TRUE(list->readTexture(texture, 3).isNull());
		expectMessage("Read of level 3 of a texture that has 3");
		list->end();
		device->submit(*list);
		device->endFrame();
		device->waitIdle();
		for (std::uint32_t level = 0; level < 3; ++level) {
			SCOPED_TRACE(level);
			const std::optional<lattice::rhi::ReadbackData> data = device->takeReadback(readbacks[level]);
			ASSERT_TRUE(data.has_value());
			EXPECT_EQ(data->format, Format::RGBA8Unorm);
			EXPECT_EQ(data->width, level == 0 ? 5u : level == 1 ? 2u : 1u);
			EXPECT_EQ(data->height, level == 0 ? 3u : 1u);
			ASSERT_EQ(data->pixels.size(), pixels[level].size() * 4);
			EXPECT_EQ(std::memcmp(data->pixels.data(), pixels[level].data(), data->pixels.size()), 0);
		}
	}
}

TEST_F(VulkanTexture, WhatCannotBeReadIsLogged)
{
	const std::uint32_t pixel = 0;
	const TextureLevel level{ &pixel };
	TextureDesc desc = makeDesc(TextureUsage::Sampled, Format::RGBA8Unorm, 1, 1);
	desc.levels = { &level, 1 };
	const TextureHandle sampled = device->createTexture(desc);
	const std::unique_ptr<lattice::rhi::CommandList> compute = device->createCommandList(lattice::rhi::QueueType::Compute);
	compute->begin();
	EXPECT_TRUE(compute->readTexture(sampled).isNull());
	expectMessage("Read of a sampled texture in a command list of the compute queue");
	compute->end();

	Texture window = *device->texture(device->createTexture(makeDesc()));
	window.ownedByDevice = false;
	window.canBeCopied = false;
	const TextureHandle foreign = device->addTexture(window);
	list->begin();
	EXPECT_TRUE(list->readTexture(foreign).isNull());
	expectMessage("whose driver does not let copy it");
	EXPECT_TRUE(list->readTexture(device->createTexture(makeDesc(TextureUsage::DepthTarget, Format::D32Float))).isNull());
	expectMessage("whose format is not");
	list->end();
	device->removeTexture(foreign);
}

TEST_F(VulkanTexture, ADepthTargetHasNoColours)
{
	const TextureHandle depth = device->createTexture(makeDesc(TextureUsage::DepthTarget, Format::D32Float));
	list->begin();
	list->clearRenderTarget(depth, Vec4(0.0f, 0.0f, 0.0f, 1.0f));
	expectMessage("Clear of a texture that is not a render target");
	list->setRenderTarget(depth);
	expectMessage("Render target is a texture that is not a render target");
	list->barrier(depth, ResourceState::RenderTarget, ResourceState::Present);
	expectMessage("cannot be in the RenderTarget state");
	list->end();
}

TEST_F(VulkanTexture, ARefusalOfVulkanIsLoggedAndLeavesNothing)
{
	Functions& table = functions();
	const Functions real = table;
	table.vkCreateImageView = refuseView;	// the image and its memory are already there
	expectRefusedByVulkan("Could not create the view");
	table.vkBindImageMemory = refuseBinding;
	expectRefusedByVulkan("Could not give its memory");
	table.vkCreateImage = refuseImage;
	expectRefusedByVulkan("Could not create a Vulkan image of 40x20");
	table = real;
	EXPECT_FALSE(device->createTexture(makeDesc()).isNull());
}

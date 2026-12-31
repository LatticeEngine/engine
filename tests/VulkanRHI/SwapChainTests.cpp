#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "Platform/Platform.h"
#include "Math/Vector.h"
#include "Platform/Window.h"
#include "Vulkan/CommandList.h"
#include "Vulkan/Frames.h"
#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"
#include "Vulkan/PhysicalDevice.h"
#include "Vulkan/Surface.h"
#include "Vulkan/SwapChain.h"

// ADR-0027, sections 5 and 7: the images shown in a window. The window is real, but hidden.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::platform::Window;
	using lattice::platform::WindowDesc;
	using lattice::vulkan::chooseSwapChainSettings;
	using lattice::vulkan::CommandList;
	using lattice::vulkan::Frames;
	using lattice::vulkan::Functions;
	using lattice::vulkan::Instance;
	using lattice::vulkan::LogicalDevice;
	using lattice::vulkan::PhysicalDevice;
	using lattice::vulkan::pickPhysicalDevice;
	using lattice::vulkan::Surface;
	using lattice::vulkan::SwapChain;
	using lattice::vulkan::SwapChainSettings;

	// Keeps the warnings and the errors of the Renderer: in Debug, those of the validation layer too.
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

	class VulkanSwapChain : public testing::Test {
	protected:
		static constexpr std::uint32_t kWidth = 320;
		static constexpr std::uint32_t kHeight = 200;

		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			instance = Instance::create();
			ASSERT_NE(instance, nullptr);
			card = pickPhysicalDevice(*instance);
			ASSERT_TRUE(card.has_value());

			WindowDesc desc;
			desc.width = kWidth;
			desc.height = kHeight;
			desc.visible = false;
			window = Window::create(desc);
			ASSERT_NE(window, nullptr);
			surface = Surface::create(*instance, *card, static_cast<HWND>(window->nativeHandle().hwnd));
			ASSERT_NE(surface, nullptr);
			device = LogicalDevice::create(*instance, *card);
			ASSERT_NE(device, nullptr);
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
		}

		void TearDown() override { Logger::getInstance().clearSinks(); }

		std::optional<SwapChainSettings> choose() const { return chooseSwapChainSettings(*instance, *card, *surface); }
		std::unique_ptr<SwapChain> create() const { return SwapChain::create(*instance, *card, *device, *surface); }

		// Destroys everything: the validation layer complains if something made from them is still there.
		void destroyAll()
		{
			device.reset();
			surface.reset();
			instance.reset();
		}

		// The table is const only for its users: the instance of the test is not.
		Functions& functions() { return const_cast<Functions&>(instance->functions()); }

		// The members are destroyed from the last one: the device and the surface go before the instance and the window.
		std::unique_ptr<Window> window;
		std::unique_ptr<Instance> instance;
		std::optional<PhysicalDevice> card;
		std::unique_ptr<Surface> surface;
		std::unique_ptr<LogicalDevice> device;
		std::vector<std::string> messages;
	};

	// A window with the limits and the formats of our choice.
	std::uint32_t fakeMinimum = 0;
	std::uint32_t fakeMaximum = 0;
	std::vector<VkSurfaceFormatKHR> fakeFormats;

	VKAPI_ATTR VkResult VKAPI_CALL chosenCapabilities(VkPhysicalDevice, VkSurfaceKHR, VkSurfaceCapabilitiesKHR* capabilities)
	{
		*capabilities = {};
		capabilities->minImageCount = fakeMinimum;
		capabilities->maxImageCount = fakeMaximum;
		return VK_SUCCESS;
	}

	VKAPI_ATTR VkResult VKAPI_CALL lostSurface(VkPhysicalDevice, VkSurfaceKHR, VkSurfaceCapabilitiesKHR*)
	{
		return VK_ERROR_SURFACE_LOST_KHR;
	}

	VKAPI_ATTR VkResult VKAPI_CALL chosenFormats(VkPhysicalDevice, VkSurfaceKHR, std::uint32_t* count, VkSurfaceFormatKHR* formats)
	{
		if (formats == nullptr)
			*count = static_cast<std::uint32_t>(fakeFormats.size());
		else
			std::copy_n(fakeFormats.begin(), *count, formats);
		return VK_SUCCESS;
	}

	VKAPI_ATTR VkResult VKAPI_CALL refuseSwapChain(VkDevice, const VkSwapchainCreateInfoKHR*, const VkAllocationCallbacks*, VkSwapchainKHR*)
	{
		return VK_ERROR_NATIVE_WINDOW_IN_USE_KHR;
	}

	// Makes two semaphores, then no more.
	PFN_vkCreateSemaphore realCreateSemaphore = nullptr;
	int semaphoresAsked = 0;

	VKAPI_ATTR VkResult VKAPI_CALL onlyTwoSemaphores(VkDevice device, const VkSemaphoreCreateInfo* info, const VkAllocationCallbacks* allocator, VkSemaphore* semaphore)
	{
		return ++semaphoresAsked <= 2 ? realCreateSemaphore(device, info, allocator, semaphore) : VK_ERROR_OUT_OF_HOST_MEMORY;
	}

	// Makes the first view, then no more.
	PFN_vkCreateImageView realCreateImageView = nullptr;
	int viewsAsked = 0;

	VKAPI_ATTR VkResult VKAPI_CALL onlyOneView(VkDevice device, const VkImageViewCreateInfo* info, const VkAllocationCallbacks* allocator, VkImageView* view)
	{
		return ++viewsAsked == 1 ? realCreateImageView(device, info, allocator, view) : VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}
}

TEST_F(VulkanSwapChain, ItsSettingsAreWhatTheWindowAccepts)
{
	const std::optional<SwapChainSettings> settings = choose();
	ASSERT_TRUE(settings.has_value());
	EXPECT_EQ(settings->size.width, kWidth);
	EXPECT_EQ(settings->size.height, kHeight);
	EXPECT_GE(settings->imageCount, 2u);
	EXPECT_TRUE(settings->format.format == VK_FORMAT_R8G8B8A8_SRGB || settings->format.format == VK_FORMAT_B8G8R8A8_SRGB);
	EXPECT_EQ(settings->format.colorSpace, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
	EXPECT_TRUE(messages.empty()) << messages.front();
	RecordProperty("images", static_cast<int>(settings->imageCount));
	RecordProperty("format", static_cast<int>(settings->format.format));
}

TEST_F(VulkanSwapChain, AsksForOneImageMoreThanTheLeastWithinTheMaximum)
{
	functions().vkGetPhysicalDeviceSurfaceCapabilitiesKHR = chosenCapabilities;
	struct Case { std::uint32_t minimum, maximum, expected; };
	for (const Case& c : { Case{ 2, 8, 3 }, Case{ 2, 2, 2 }, Case{ 3, 0, 4 } }) {	// 0: no maximum
		SCOPED_TRACE(testing::Message() << "from " << c.minimum << " to " << c.maximum);
		fakeMinimum = c.minimum;
		fakeMaximum = c.maximum;
		const std::optional<SwapChainSettings> settings = choose();
		ASSERT_TRUE(settings.has_value());
		EXPECT_EQ(settings->imageCount, c.expected);
	}
}

TEST_F(VulkanSwapChain, PrefersTheFormatOfD3D12)
{
	functions().vkGetPhysicalDeviceSurfaceFormatsKHR = chosenFormats;
	constexpr VkSurfaceFormatKHR kRgba{ VK_FORMAT_R8G8B8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR };
	constexpr VkSurfaceFormatKHR kBgra{ VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR };
	constexpr VkSurfaceFormatKHR kLinear{ VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR };
	constexpr VkSurfaceFormatKHR kOtherSpace{ VK_FORMAT_R8G8B8A8_SRGB, VK_COLOR_SPACE_HDR10_ST2084_EXT };

	// Whatever their order.
	fakeFormats = { kLinear, kBgra, kRgba };
	std::optional<SwapChainSettings> settings = choose();
	ASSERT_TRUE(settings.has_value());
	EXPECT_EQ(settings->format.format, VK_FORMAT_R8G8B8A8_SRGB);

	fakeFormats = { kOtherSpace, kLinear, kBgra };
	settings = choose();
	ASSERT_TRUE(settings.has_value());
	EXPECT_EQ(settings->format.format, VK_FORMAT_B8G8R8A8_SRGB);
	EXPECT_TRUE(messages.empty());

	fakeFormats = { kLinear, kOtherSpace };
	EXPECT_FALSE(choose().has_value());
	EXPECT_EQ(messages.size(), 1u);
}

TEST_F(VulkanSwapChain, ALostWindowIsLogged)
{
	functions().vkGetPhysicalDeviceSurfaceCapabilitiesKHR = lostSurface;
	EXPECT_FALSE(choose().has_value());
	EXPECT_EQ(messages.size(), 1u);
}

TEST_F(VulkanSwapChain, HasItsImagesAViewOfEachAndNoValidationMessage)
{
	std::unique_ptr<SwapChain> swapChain = create();
	ASSERT_NE(swapChain, nullptr) << (messages.empty() ? "" : messages.front());
	EXPECT_NE(swapChain->handle(), VkSwapchainKHR{ VK_NULL_HANDLE });
	EXPECT_EQ(swapChain->settings().size.width, kWidth);
	EXPECT_EQ(swapChain->settings().size.height, kHeight);
	EXPECT_GE(swapChain->images().size(), swapChain->settings().imageCount);
	EXPECT_EQ(swapChain->views().size(), swapChain->images().size());

	swapChain.reset();
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanSwapChain, CanBeCreatedAgainOnceDestroyed)
{
	// What happens each time the window changes its size.
	for (int i = 0; i < 3; ++i)
		ASSERT_NE(create(), nullptr) << i;
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanSwapChain, IsNotCreatedForAMinimisedWindow)
{
	functions().vkGetPhysicalDeviceSurfaceCapabilitiesKHR = chosenCapabilities;	// its size is 0 x 0
	fakeMinimum = 2;
	fakeMaximum = 8;
	EXPECT_EQ(create(), nullptr);
	EXPECT_TRUE(messages.empty()) << messages.front();	// this is normal, not an error
}

TEST_F(VulkanSwapChain, ARefusalIsLogged)
{
	functions().vkCreateSwapchainKHR = refuseSwapChain;
	EXPECT_EQ(create(), nullptr);
	EXPECT_EQ(messages.size(), 1u);
}

TEST_F(VulkanSwapChain, LeavesNothingWhenAViewFails)
{
	realCreateImageView = functions().vkCreateImageView;
	viewsAsked = 0;
	functions().vkCreateImageView = onlyOneView;
	EXPECT_EQ(create(), nullptr);
	EXPECT_EQ(viewsAsked, 2);
	EXPECT_EQ(messages.size(), 1u);

	messages.clear();
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanSwapChain, TheClearingOfItsImagesCanBeRecorded)
{
	// The list is not sent: the validation layer already checks each command when it is written.
	const std::unique_ptr<SwapChain> swapChain = create();
	ASSERT_NE(swapChain, nullptr);
	const std::unique_ptr<CommandList> list = CommandList::create(*instance, *device, card->families.graphics);
	ASSERT_NE(list, nullptr);
	for (std::size_t i = 0; i < swapChain->images().size(); ++i) {
		list->begin();
		list->barrier(swapChain->images()[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		list->clear(swapChain->views()[i], swapChain->settings().size, lattice::math::Vec4{ 0.1f, 0.2f, 0.4f, 1.0f });
		list->barrier(swapChain->images()[i], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
		list->end();
	}
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanSwapChain, AClearingLargerThanTheImageIsRefusedInDebug)
{
	if (instance->functions().vkCreateDebugUtilsMessengerEXT == nullptr)
		GTEST_SKIP() << "the validation layer is off: it needs a Debug build and the Vulkan SDK";
	const std::unique_ptr<SwapChain> swapChain = create();
	ASSERT_NE(swapChain, nullptr);
	const std::unique_ptr<CommandList> list = CommandList::create(*instance, *device, card->families.graphics);
	ASSERT_NE(list, nullptr);
	list->begin();
	list->barrier(swapChain->images()[0], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	EXPECT_TRUE(messages.empty()) << messages.front();
	list->clear(swapChain->views()[0], VkExtent2D{ kWidth + 1, kHeight }, lattice::math::Vec4{ 0.0f, 0.0f, 0.0f, 1.0f });
	EXPECT_FALSE(messages.empty());
	list->end();
}

TEST_F(VulkanSwapChain, ItsFramesLeaveNothingOnceDestroyed)
{
	std::unique_ptr<SwapChain> swapChain = create();
	ASSERT_NE(swapChain, nullptr);
	std::unique_ptr<Frames> frames = Frames::create(*instance, *card, *device, *swapChain);
	ASSERT_NE(frames, nullptr);

	frames.reset();
	swapChain.reset();
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanSwapChain, ItsFramesLeaveNothingWhenASemaphoreFails)
{
	std::unique_ptr<SwapChain> swapChain = create();
	ASSERT_NE(swapChain, nullptr);
	realCreateSemaphore = functions().vkCreateSemaphore;
	semaphoresAsked = 0;
	functions().vkCreateSemaphore = onlyTwoSemaphores;
	EXPECT_EQ(Frames::create(*instance, *card, *device, *swapChain), nullptr);
	EXPECT_EQ(messages.size(), 1u);

	messages.clear();
	swapChain.reset();
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

namespace {
	// Fills the image of a frame with a color. False if the frame is skipped.
	bool drawFrame(Frames& frames, const SwapChain& swapChain, const lattice::math::Vec4& color)
	{
		CommandList* const list = frames.begin();
		if (list == nullptr)
			return false;
		const VkImage image = swapChain.images()[frames.image()];
		list->barrier(image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		list->clear(swapChain.views()[frames.image()], swapChain.settings().size, color);
		list->barrier(image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
		frames.end();
		return true;
	}

	VKAPI_ATTR VkResult VKAPI_CALL outOfDate(VkDevice, VkSwapchainKHR, std::uint64_t, VkSemaphore, VkFence, std::uint32_t*)
	{
		return VK_ERROR_OUT_OF_DATE_KHR;
	}
}

TEST_F(VulkanSwapChain, ShowsManyFramesWithoutAValidationMessage)
{
	std::unique_ptr<SwapChain> swapChain = create();
	ASSERT_NE(swapChain, nullptr);
	std::unique_ptr<Frames> frames = Frames::create(*instance, *card, *device, *swapChain);
	ASSERT_NE(frames, nullptr);

	// Enough for each image and each frame in flight to come back several times.
	for (int i = 0; i < 20; ++i)
		ASSERT_TRUE(drawFrame(*frames, *swapChain, lattice::math::Vec4{ 0.1f, 0.2f, 0.4f, 1.0f })) << i;

	frames.reset();
	swapChain.reset();
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanSwapChain, AFrameIsSkippedWhenTheWindowChanged)
{
	functions().vkAcquireNextImageKHR = outOfDate;
	const std::unique_ptr<SwapChain> swapChain = create();
	ASSERT_NE(swapChain, nullptr);
	const std::unique_ptr<Frames> frames = Frames::create(*instance, *card, *device, *swapChain);
	ASSERT_NE(frames, nullptr);
	EXPECT_EQ(frames->begin(), nullptr);
	EXPECT_TRUE(messages.empty()) << messages.front();	// this is normal, not an error
}

// Opens a window on the screen for some seconds, then reads the color of a pixel there. Disabled: it needs a real screen.
// lattice_vulkanrhi_tests --gtest_also_run_disabled_tests --gtest_filter=*AWindowWithAColour
TEST_F(VulkanSwapChain, DISABLED_AWindowWithAColour)
{
	WindowDesc desc;
	desc.title = "Lattice - Vulkan";
	desc.width = 640;
	desc.height = 360;
	desc.resizable = false;
	const std::unique_ptr<Window> visible = Window::create(desc);
	ASSERT_NE(visible, nullptr);
	const HWND hwnd = static_cast<HWND>(visible->nativeHandle().hwnd);
	SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);

	const std::unique_ptr<Surface> screen = Surface::create(*instance, *card, hwnd);
	ASSERT_NE(screen, nullptr);
	const std::unique_ptr<SwapChain> swapChain = SwapChain::create(*instance, *card, *device, *screen);
	ASSERT_NE(swapChain, nullptr);
	const std::unique_ptr<Frames> frames = Frames::create(*instance, *card, *device, *swapChain);
	ASSERT_NE(frames, nullptr);

	const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(4);
	while (std::chrono::steady_clock::now() < end) {
		(void)lattice::platform::pumpEvents();
		drawFrame(*frames, *swapChain, lattice::math::Vec4{ 0.1f, 0.2f, 0.4f, 1.0f });
	}

	POINT middle{ 320, 180 };
	ClientToScreen(hwnd, &middle);
	const HDC desktop = GetDC(nullptr);
	const COLORREF pixel = GetPixel(desktop, middle.x, middle.y);
	ReleaseDC(nullptr, desktop);
	// 0.1, 0.2 and 0.4 are linear: the screen gets them in sRGB.
	EXPECT_NEAR(GetRValue(pixel), 89, 2);
	EXPECT_NEAR(GetGValue(pixel), 124, 2);
	EXPECT_NEAR(GetBValue(pixel), 170, 2);
	EXPECT_TRUE(messages.empty()) << messages.front();
}

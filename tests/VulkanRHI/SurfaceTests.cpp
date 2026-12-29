#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "Platform/Window.h"
#include "Vulkan/Instance.h"
#include "Vulkan/PhysicalDevice.h"
#include "Vulkan/Surface.h"

// ADR-0027, section 5: the link between a window and Vulkan. The window is real, but hidden.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::platform::Window;
	using lattice::platform::WindowDesc;
	using lattice::vulkan::Functions;
	using lattice::vulkan::Instance;
	using lattice::vulkan::PhysicalDevice;
	using lattice::vulkan::pickPhysicalDevice;
	using lattice::vulkan::Surface;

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

	class VulkanSurface : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			instance = Instance::create();
			ASSERT_NE(instance, nullptr);
			card = pickPhysicalDevice(*instance);
			ASSERT_TRUE(card.has_value());

			WindowDesc desc;
			desc.width = 320;
			desc.height = 200;
			desc.visible = false;
			window = Window::create(desc);
			ASSERT_NE(window, nullptr);
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
		}

		void TearDown() override { Logger::getInstance().clearSinks(); }

		std::unique_ptr<Surface> createSurface() const
		{
			return Surface::create(*instance, *card, static_cast<HWND>(window->nativeHandle().hwnd));
		}

		// The table is const only for its users: the instance of the test is not.
		Functions& functions() { return const_cast<Functions&>(instance->functions()); }

		std::unique_ptr<Window> window;
		std::unique_ptr<Instance> instance;
		std::optional<PhysicalDevice> card;
		std::vector<std::string> messages;
	};

	VKAPI_ATTR VkResult VKAPI_CALL refuseSurface(VkInstance, const VkWin32SurfaceCreateInfoKHR*, const VkAllocationCallbacks*, VkSurfaceKHR*)
	{
		return VK_ERROR_OUT_OF_HOST_MEMORY;
	}

	VKAPI_ATTR VkResult VKAPI_CALL cannotPresent(VkPhysicalDevice, std::uint32_t, VkSurfaceKHR, VkBool32* supported)
	{
		*supported = VK_FALSE;
		return VK_SUCCESS;
	}
}

TEST_F(VulkanSurface, IsCreatedForAWindowWithNoValidationMessage)
{
	std::unique_ptr<Surface> surface = createSurface();
	ASSERT_NE(surface, nullptr) << (messages.empty() ? "" : messages.front());
	EXPECT_NE(surface->handle(), VkSurfaceKHR{ VK_NULL_HANDLE });

	// The validation layer complains if the surface is still there when the instance goes.
	surface.reset();
	instance.reset();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanSurface, ARefusalIsLogged)
{
	functions().vkCreateWin32SurfaceKHR = refuseSurface;
	EXPECT_EQ(createSurface(), nullptr);
	EXPECT_EQ(messages.size(), 1u);
}

TEST_F(VulkanSurface, ACardThatCannotShowImagesIsRefusedAndNothingIsLeft)
{
	functions().vkGetPhysicalDeviceSurfaceSupportKHR = cannotPresent;
	EXPECT_EQ(createSurface(), nullptr);
	ASSERT_EQ(messages.size(), 1u);
	EXPECT_NE(messages.front().find(card->name), std::string::npos) << messages.front();

	messages.clear();
	instance.reset();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

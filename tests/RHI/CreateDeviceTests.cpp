#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "Platform/Window.h"
#include "RHI/Backend.h"
#include "RHI/CreateDevice.h"
#include "RHI/Device.h"

// ADR-0016, section 4: createDevice(backend, window), Backend::Auto, fallback to the default
// backend (D3D12 on Windows), an error in the log when a backend cannot be used.
//
// On Windows, Auto and D3D12 give a D3D12 device. Vulkan gives a Vulkan one if the engine was built with
// the Vulkan SDK (ADR-0027). OpenGL has no backend yet: it fails and falls back to D3D12.
//
// These tests need a GPU that runs Direct3D 12. On a machine without one (CI), the tests that
// expect a device are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::platform::Window;
	using lattice::platform::WindowDesc;
	using lattice::rhi::Backend;
	using lattice::rhi::createDevice;
	using lattice::rhi::Device;

	struct Entry {
		Level level;
		Category category;
		std::string msg;
	};

	// Sink that records into a vector owned by the test.
	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<Entry>& out) : _out(out) {}
		void write(Level level, Category category, std::string_view msg, std::string_view) override
		{
			_out.push_back({ level, category, std::string(msg) });
		}
	private:
		std::vector<Entry>& _out;
	};

	// A hidden window, and the logger's messages captured for the duration of a test.
	class RHICreateDevice : public ::testing::Test {
	protected:
		void SetUp() override
		{
			WindowDesc desc;
			desc.title = "Lattice test";
			desc.width = 320;
			desc.height = 200;
			desc.visible = false;
			window = Window::create(desc);
			ASSERT_NE(window, nullptr);

			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(entries));
		}

		void TearDown() override
		{
			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		// Messages of the Renderer category at this level or above.
		[[nodiscard]] std::vector<std::string> rendererMessages(Level minLevel) const
		{
			std::vector<std::string> messages;
			for (const Entry& entry : entries) {
				if (entry.category == Category::Renderer && entry.level >= minLevel)
					messages.push_back(entry.msg);
			}
			return messages;
		}

		[[nodiscard]] std::vector<std::string> rendererErrors() const { return rendererMessages(Level::Error); }

		[[nodiscard]] bool anyRendererErrorMentions(std::string_view text) const
		{
			const std::vector<std::string> errors = rendererErrors();
			return std::any_of(errors.begin(), errors.end(),
				[text](const std::string& msg) { return msg.find(text) != std::string::npos; });
		}

		[[nodiscard]] bool anyRendererMessageMentions(std::string_view text) const
		{
			const std::vector<std::string> messages = rendererMessages(Level::Debug);
			return std::any_of(messages.begin(), messages.end(),
				[text](const std::string& msg) { return msg.find(text) != std::string::npos; });
		}

		std::unique_ptr<Window> window;
		std::vector<Entry> entries;

	private:
		Level _previousLevel = Level::Info;
	};
}

// Skips the test when the machine has no GPU that runs D3D12 (createDevice returned nullptr).
#define LATTICE_REQUIRE_DEVICE(device) \
	if ((device) == nullptr) GTEST_SKIP() << "no GPU running Direct3D 12 on this machine"

#ifdef _WIN32

// ---- Auto and D3D12 give a D3D12 device ---------------------------------------------------------

TEST_F(RHICreateDevice, AutoGivesAD3D12DeviceOnWindows)
{
	const std::unique_ptr<Device> device = createDevice(Backend::Auto, *window);
	LATTICE_REQUIRE_DEVICE(device);
	EXPECT_EQ(device->backend(), Backend::D3D12);
}

TEST_F(RHICreateDevice, D3D12GivesAD3D12Device)
{
	const std::unique_ptr<Device> device = createDevice(Backend::D3D12, *window);
	LATTICE_REQUIRE_DEVICE(device);
	EXPECT_EQ(device->backend(), Backend::D3D12);
}

TEST_F(RHICreateDevice, AWorkingBackendLogsNoError)
{
	const std::unique_ptr<Device> device = createDevice(Backend::Auto, *window);
	LATTICE_REQUIRE_DEVICE(device);
	EXPECT_TRUE(rendererErrors().empty());
}

TEST_F(RHICreateDevice, TheDeviceKnowsItsGPU)
{
	const std::unique_ptr<Device> device = createDevice(Backend::D3D12, *window);
	LATTICE_REQUIRE_DEVICE(device);
	EXPECT_FALSE(device->adapterName().empty());
}

TEST_F(RHICreateDevice, TheGPUNameIsLogged)
{
	// ADR-0016, step 2: "Logs the GPU name".
	const std::unique_ptr<Device> device = createDevice(Backend::D3D12, *window);
	LATTICE_REQUIRE_DEVICE(device);
	EXPECT_TRUE(anyRendererMessageMentions(device->adapterName()));
}

TEST_F(RHICreateDevice, AutoIsResolvedBeforeAnyBackendIsTried)
{
	// Auto is not a backend: the log never names it.
	const std::unique_ptr<Device> device = createDevice(Backend::Auto, *window);
	EXPECT_FALSE(anyRendererMessageMentions("Auto"));
}

TEST_F(RHICreateDevice, ADeviceCanBeCreatedAgainAfterTheFirstIsDestroyed)
{
	{
		const std::unique_ptr<Device> first = createDevice(Backend::D3D12, *window);
		LATTICE_REQUIRE_DEVICE(first);
	}
	const std::unique_ptr<Device> second = createDevice(Backend::D3D12, *window);
	ASSERT_NE(second, nullptr);
	EXPECT_EQ(second->backend(), Backend::D3D12);
}

// ---- Vulkan, only when asked for ----------------------------------------------------------------

#ifdef LATTICE_HAS_VULKAN_RHI
TEST_F(RHICreateDevice, VulkanGivesAVulkanDevice)
{
	const std::unique_ptr<Device> device = createDevice(Backend::Vulkan, *window);
	if (device == nullptr || device->backend() != Backend::Vulkan) {
		// The user asked for something else: the log says why.
		EXPECT_TRUE(anyRendererErrorMentions("The Vulkan backend failed"));
		GTEST_SKIP() << "no GPU running Vulkan on this machine";
	}
	EXPECT_TRUE(rendererErrors().empty()) << rendererErrors().front();
	EXPECT_TRUE(anyRendererMessageMentions(device->adapterName()));
}
#endif

// ---- Backends not built yet fall back to D3D12 --------------------------------------------------

#ifndef LATTICE_HAS_VULKAN_RHI
TEST_F(RHICreateDevice, VulkanFallsBackToD3D12WithoutItsSDK)
{
	const std::unique_ptr<Device> device = createDevice(Backend::Vulkan, *window);
	LATTICE_REQUIRE_DEVICE(device);
	EXPECT_EQ(device->backend(), Backend::D3D12);
}
#endif

TEST_F(RHICreateDevice, OpenGLFallsBackToD3D12OnWindows)
{
	const std::unique_ptr<Device> device = createDevice(Backend::OpenGL, *window);
	LATTICE_REQUIRE_DEVICE(device);
	EXPECT_EQ(device->backend(), Backend::D3D12);
}

TEST_F(RHICreateDevice, TheFailedBackendIsLoggedAsAnError)
{
	// Even when the fallback works, the user asked for something else: that is an error.
	(void)createDevice(Backend::OpenGL, *window);
	EXPECT_TRUE(anyRendererErrorMentions("OpenGL"));
}

TEST_F(RHICreateDevice, TheDefaultBackendIsNotTriedTwice)
{
	// Asking for D3D12 on Windows: it is the default, so there is nothing to fall back to.
	(void)createDevice(Backend::D3D12, *window);
	EXPECT_FALSE(anyRendererMessageMentions("falling back"));
}

#endif

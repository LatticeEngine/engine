#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "Logging/Logger.h"
#include "Platform/Window.h"
#include "RHI/Backend.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Pipeline.h"
#include "RHI/Shader.h"
#include "RHI/SwapChain.h"

// The tests shared by the backends (ADR-0027, section 4): they only use the RHI, and run once on each
// backend. DeviceTest.cpp is the only file of the shared tests that knows them.
//
//	class GpuDraw : public DeviceTest { ... };
//	TEST_P(GpuDraw, DrawsATriangle) { ... }
//	LATTICE_TEST_ON_EACH_BACKEND(GpuDraw);		// EachBackend/GpuDraw.DrawsATriangle/D3D12

namespace lattice::tests {
	// Those the tests run on. A new backend is added here.
	std::vector<rhi::Backend> testedBackends();
	// The same, and those that are being written: only for the tests of what they have already.
	std::vector<rhi::Backend> startedBackends();
	std::string backendName(const testing::TestParamInfo<rhi::Backend>& info);

	// The device of exactly this backend: unlike rhi::createDevice, never another one. nullptr if the
	// machine cannot run it.
	std::unique_ptr<rhi::Device> createDevice(rhi::Backend backend);
	// Whether createDevice works, for the tests of Application, which makes its own device. Tried once.
	bool canRun(rhi::Backend backend);

	// The warnings and errors of the layer that checks how the engine uses the API: the debug layer of
	// Direct3D 12. Without it, as in Release, there are never any. Those of Vulkan are in the log.
	class ValidationMessages {
	public:
		virtual ~ValidationMessages() = default;
		// Those since the last call, or since watch().
		virtual std::vector<std::string> take() = 0;
		// Destroy it before the device.
		static std::unique_ptr<ValidationMessages> watch(rhi::Device& device);
	};

	// What the RHI does not tell: whether device still has an object, and the bytes of a buffer that is
	// not a storage buffer. The device must be idle for the bytes.
	bool exists(rhi::Device& device, rhi::BufferHandle buffer);
	bool exists(rhi::Device& device, rhi::PipelineHandle pipeline);
	std::vector<std::byte> bytesOf(rhi::Device& device, rhi::BufferHandle buffer);

	// Keeps the errors of the log, and its warnings, during a test.
	class LogTest : public testing::TestWithParam<rhi::Backend> {
	protected:
		void SetUp() override;
		void TearDown() override;

		std::vector<std::string> errors;
		std::vector<std::string> warnings;
		bool warningsAreErrors = false;	// true, set by the constructor of a fixture: they go to errors
	private:
		logging::Level _previousLevel = logging::Level::Info;
	};

	// A device, and a list for its graphics queue. The test is skipped if the machine cannot run the
	// backend. At the end, a message of the validation layer is a failure, and so is an error of the log
	// that the test did not remove from errors.
	//
	// A fixture that overrides SetUp calls this one first, and stops if list is nullptr. One that
	// overrides TearDown destroys its own objects, then calls this one.
	class DeviceTest : public LogTest {
	protected:
		void SetUp() override;
		void TearDown() override;

		[[nodiscard]] rhi::Backend backend() const { return GetParam(); }
		// A shader of the backend. Empty, and an error in the log, if it is missing.
		[[nodiscard]] rhi::ShaderBytecode load(std::string_view name, rhi::ShaderStage stage) const;

		// The messages of the validation layer with this text are not failures: the test does it on purpose.
		void allowMessage(std::string text) { _allowedMessages.push_back(std::move(text)); }

		std::unique_ptr<rhi::Device> device;
		std::unique_ptr<rhi::CommandList> list;		// closed
		// false: the tests look at errors by themselves, and may leave some.
		bool errorsAreFailures = true;
	private:
		std::unique_ptr<ValidationMessages> _messages;
		std::vector<std::string> _allowedMessages;
	};

	// The same with the swap chain of a hidden window.
	class SwapChainTest : public DeviceTest {
	protected:
		explicit SwapChainTest(std::uint32_t width = 320, std::uint32_t height = 200) : _width(width), _height(height) {}
		void SetUp() override;
		void TearDown() override;

		std::unique_ptr<platform::Window> window;
		std::unique_ptr<rhi::SwapChain> swapChain;
	private:
		std::uint32_t _width;
		std::uint32_t _height;
	};
}

#define LATTICE_TEST_ON_EACH_BACKEND(Fixture) \
	INSTANTIATE_TEST_SUITE_P(EachBackend, Fixture, testing::ValuesIn(lattice::tests::testedBackends()), lattice::tests::backendName)

// While the Vulkan backend is not finished (ADR-0027, section 12).
#define LATTICE_TEST_ON_STARTED_BACKENDS(Fixture) \
	INSTANTIATE_TEST_SUITE_P(EachBackend, Fixture, testing::ValuesIn(lattice::tests::startedBackends()), lattice::tests::backendName)

#include "Support/DeviceTest.h"

#include <Windows.h>

#include <algorithm>
#include <optional>
#include <utility>

#include <d3d12sdklayers.h>
#include <wrl/client.h>

#include "D3D12/Buffer.h"
#include "D3D12/Device.h"
#include "D3D12/Pipeline.h"
#include "D3D12RHI/ReadBuffer.h"
#ifdef LATTICE_HAS_VULKAN_RHI
#include "Vulkan/Buffer.h"
#include "Vulkan/CommandList.h"
#include "Vulkan/Device.h"
#include "Vulkan/Queue.h"
#endif

namespace lattice::tests {
	namespace {
		using logging::Level;

		class CaptureSink : public logging::Sink {
		public:
			CaptureSink(std::vector<std::string>& errors, std::vector<std::string>& warnings) : _errors(errors), _warnings(warnings) {}
			void write(Level level, logging::Category, std::string_view message, std::string_view) override
			{
				if (level >= Level::Error)
					_errors.emplace_back(message);
				else if (level == Level::Warn)
					_warnings.emplace_back(message);
			}
		private:
			std::vector<std::string>& _errors;
			std::vector<std::string>& _warnings;
		};

		class D3D12Messages : public ValidationMessages {
		public:
			explicit D3D12Messages(d3d12::Device& device)
			{
				// Missing without the debug layer.
				if (SUCCEEDED(device.nativeDevice().QueryInterface(IID_PPV_ARGS(&_queue))))
					_queue->ClearStoredMessages();
			}

			std::vector<std::string> take() override
			{
				std::vector<std::string> messages;
				if (!_queue)
					return messages;
				for (UINT64 i = 0; i < _queue->GetNumStoredMessages(); ++i) {
					SIZE_T length = 0;
					_queue->GetMessage(i, nullptr, &length);
					std::vector<std::byte> storage(length);
					auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
					if (FAILED(_queue->GetMessage(i, message, &length)))
						messages.emplace_back("a message of the debug layer could not be read");
					else if (message->Severity <= D3D12_MESSAGE_SEVERITY_WARNING)
						messages.emplace_back(message->pDescription);
				}
				_queue->ClearStoredMessages();
				return messages;
			}

		private:
			Microsoft::WRL::ComPtr<ID3D12InfoQueue> _queue;
		};

#ifdef LATTICE_HAS_VULKAN_RHI
		// The bytes of buffer, copied by a list made for the occasion. Empty on failure.
		std::vector<std::byte> readBuffer(vulkan::Device& device, const vulkan::Buffer& buffer)
		{
			const std::optional<vulkan::Buffer> copy = vulkan::makeBuffer(device.instance(), device.card(), device.logicalDevice(), device.memory(), buffer.size,
				VK_BUFFER_USAGE_TRANSFER_DST_BIT, vulkan::MemoryUse::Readback);
			const auto commands = vulkan::CommandList::create(device.instance(), device.logicalDevice(), device.card().families.graphics);
			const auto queue = vulkan::Queue::create(device.instance(), device.logicalDevice(), device.logicalDevice().graphicsQueue());
			if (!copy || commands == nullptr || queue == nullptr)
				return {};
			commands->begin();
			const VkBufferCopy region{ 0, 0, buffer.size };
			device.instance().functions().vkCmdCopyBuffer(commands->handle(), buffer.buffer, copy->buffer, 1, &region);
			commands->end();
			queue->wait(queue->execute(commands->handle()));
			std::vector<std::byte> bytes(copy->allocation.mapped, copy->allocation.mapped + buffer.size);
			vulkan::destroyBuffer(device.instance(), device.logicalDevice(), device.memory(), *copy);
			return bytes;
		}
#endif

		// device as the one of Direct3D 12; nullptr, and a failure, if it is of a backend this file does
		// not know yet.
		d3d12::Device* asD3D12(rhi::Device& device)
		{
			if (device.backend() == rhi::Backend::D3D12)
				return static_cast<d3d12::Device*>(&device);
			ADD_FAILURE() << "DeviceTest.cpp does not know this backend";
			return nullptr;
		}
	}

	std::vector<rhi::Backend> testedBackends()
	{
		std::vector<rhi::Backend> backends{ rhi::Backend::D3D12 };
#ifdef LATTICE_HAS_VULKAN_RHI
		backends.push_back(rhi::Backend::Vulkan);
#endif
		return backends;
	}

	std::string backendName(const testing::TestParamInfo<rhi::Backend>& info)
	{
		switch (info.param) {
		case rhi::Backend::D3D12:  return "D3D12";
		case rhi::Backend::Vulkan: return "Vulkan";
		case rhi::Backend::OpenGL: return "OpenGL";
		case rhi::Backend::Auto:   break;
		}
		return "Auto";
	}

	std::unique_ptr<rhi::Device> createDevice(rhi::Backend backend)
	{
		if (backend == rhi::Backend::D3D12)
			return d3d12::Device::create();
#ifdef LATTICE_HAS_VULKAN_RHI
		if (backend == rhi::Backend::Vulkan)
			return vulkan::Device::create();
#endif
		return nullptr;
	}

	bool canRun(rhi::Backend backend)
	{
		static std::vector<std::pair<rhi::Backend, bool>> known;
		for (const auto& [tried, works] : known)
			if (tried == backend)
				return works;
		return known.emplace_back(backend, createDevice(backend) != nullptr).second;
	}

	std::unique_ptr<ValidationMessages> ValidationMessages::watch(rhi::Device& device)
	{
		if (device.backend() == rhi::Backend::Vulkan)
			return nullptr;	// DeviceTest::TearDown() finds them in the log
		d3d12::Device* native = asD3D12(device);
		return native != nullptr ? std::make_unique<D3D12Messages>(*native) : nullptr;
	}

	bool exists(rhi::Device& device, rhi::BufferHandle buffer)
	{
#ifdef LATTICE_HAS_VULKAN_RHI
		if (device.backend() == rhi::Backend::Vulkan)
			return static_cast<vulkan::Device&>(device).buffer(buffer) != nullptr;
#endif
		d3d12::Device* native = asD3D12(device);
		return native != nullptr && native->buffer(buffer) != nullptr;
	}

	bool exists(rhi::Device& device, rhi::PipelineHandle pipeline)
	{
#ifdef LATTICE_HAS_VULKAN_RHI
		if (device.backend() == rhi::Backend::Vulkan)
			return static_cast<vulkan::Device&>(device).pipeline(pipeline) != nullptr;
#endif
		d3d12::Device* native = asD3D12(device);
		return native != nullptr && native->pipeline(pipeline) != nullptr;
	}

	std::vector<std::byte> bytesOf(rhi::Device& device, rhi::BufferHandle buffer)
	{
		if (!exists(device, buffer)) {
			ADD_FAILURE() << "bytesOf a buffer that does not exist";
			return {};
		}
#ifdef LATTICE_HAS_VULKAN_RHI
		if (device.backend() == rhi::Backend::Vulkan) {
			vulkan::Device& vulkan = static_cast<vulkan::Device&>(device);
			return readBuffer(vulkan, *vulkan.buffer(buffer));
		}
#endif
		d3d12::Device* native = asD3D12(device);
		return readBuffer(native->nativeDevice(), *native->buffer(buffer)->resource.Get());
	}

	void LogTest::SetUp()
	{
		Logger& logger = Logger::getInstance();
		_previousLevel = logger.getMinLevel();
		logger.clearSinks();
		logger.setMinLevel(Level::Debug);
		logger.addSink(std::make_unique<CaptureSink>(errors, warningsAreErrors ? errors : warnings));
	}

	void LogTest::TearDown()
	{
		Logger& logger = Logger::getInstance();
		logger.clearSinks();
		logger.setMinLevel(_previousLevel);
	}

	void DeviceTest::SetUp()
	{
		LogTest::SetUp();
		device = createDevice(backend());
		if (device == nullptr)
			GTEST_SKIP() << "this machine cannot run the backend";
		_messages = ValidationMessages::watch(*device);
		list = device->createCommandList();
		ASSERT_NE(list, nullptr);
	}

	void DeviceTest::TearDown()
	{
		if (device != nullptr) {
			// The GPU may still use what the test drew with.
			device->waitIdle();
			Logger::getInstance().flush();
			if (errorsAreFailures)
				for (const std::string& error : errors)
					ADD_FAILURE() << error;
			if (_messages != nullptr)
				for (const std::string& message : _messages->take())
					if (std::none_of(_allowedMessages.begin(), _allowedMessages.end(), [&](const std::string& text) { return message.find(text) != std::string::npos; }))
						ADD_FAILURE() << message;
		}
		_messages.reset();
		list.reset();
		device.reset();

		// Those of the end of the device too: what was not destroyed.
		Logger::getInstance().flush();
		for (const std::vector<std::string>* messages : { &errors, &warnings })
			for (const std::string& message : *messages)
				if (message.starts_with("Vulkan: ")
					&& std::none_of(_allowedMessages.begin(), _allowedMessages.end(), [&](const std::string& text) { return message.find(text) != std::string::npos; }))
					ADD_FAILURE() << message;
		LogTest::TearDown();
	}

	rhi::ShaderBytecode DeviceTest::load(std::string_view name, rhi::ShaderStage stage) const
	{
		std::optional<rhi::ShaderBytecode> shader = rhi::loadShader(backend(), name, stage);
		return shader ? std::move(*shader) : rhi::ShaderBytecode{};
	}

	void SwapChainTest::resize(std::uint32_t width, std::uint32_t height)
	{
		device->waitIdle();
		const HWND hwnd = static_cast<HWND>(window->nativeHandle().hwnd);
		RECT rect{ 0, 0, static_cast<LONG>(width), static_cast<LONG>(height) };
		AdjustWindowRectExForDpi(&rect, static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE)), FALSE,
			static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE)), GetDpiForWindow(hwnd));
		SetWindowPos(hwnd, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
		swapChain->resize(width, height);
	}

	void SwapChainTest::SetUp()
	{
		DeviceTest::SetUp();
		if (list == nullptr)
			return;
		platform::WindowDesc desc;
		desc.title = "Lattice test";
		desc.width = _width;
		desc.height = _height;
		desc.visible = false;
		window = platform::Window::create(desc);
		ASSERT_NE(window, nullptr);
		swapChain = device->createSwapChain(*window);
		ASSERT_NE(swapChain, nullptr);
	}

	void SwapChainTest::TearDown()
	{
		if (device != nullptr)
			device->waitIdle();
		swapChain.reset();
		DeviceTest::TearDown();
	}
}

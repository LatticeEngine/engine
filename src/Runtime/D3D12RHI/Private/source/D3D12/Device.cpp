#include "D3D12/Device.h"

#include <algorithm>
#include <bit>
#include <utility>
#include <vector>
#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>

#include "Logging/Logger.h"
#include "D3D12/CommandList.h"
#include "RHI/SwapChain.h"
#include "D3D12/SwapChain.h"
#include "Platform/Window.h"
#include "D3D12/Format.h"

namespace lattice::d3d12 {
	namespace {
		// UTF-8 to UTF-16, for the D3D12 functions that take wchar_t (SetName). The same as the one
		// in Win32Window.cpp: the first call measures, the second converts.
		std::wstring toWide(std::string_view utf8)
		{
			if (utf8.empty())
				return {};
			const int length = static_cast<int>(utf8.size());
			const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), length, nullptr, 0);
			std::wstring wide(static_cast<std::size_t>(size), L'\0');
			MultiByteToWideChar(CP_UTF8, 0, utf8.data(), length, wide.data(), size);
			return wide;
		}

		// For the error messages.
		const char* stageName(rhi::ShaderStage stage)
		{
			switch (stage)
			{
			case rhi::ShaderStage::Vertex:	return "vertex";
			case rhi::ShaderStage::Pixel:	return "pixel";
			case rhi::ShaderStage::Compute:	return "compute";
			}
			return "unknown";
		}

		// The D3D12 cull mode of an RHI one.
		D3D12_CULL_MODE toD3D12(rhi::CullMode mode)
		{
			switch (mode)
			{
			case rhi::CullMode::None:	return D3D12_CULL_MODE_NONE;
			case rhi::CullMode::Back:	return D3D12_CULL_MODE_BACK;
			case rhi::CullMode::Front:	return D3D12_CULL_MODE_FRONT;
			}
			return D3D12_CULL_MODE_NONE;
		}

		// The D3D12 comparison of an RHI one: of the new pixel with the one already there.
		D3D12_COMPARISON_FUNC toD3D12(rhi::DepthCompare compare)
		{
			switch (compare)
			{
			case rhi::DepthCompare::Greater:	return D3D12_COMPARISON_FUNC_GREATER;
			case rhi::DepthCompare::Equal:		return D3D12_COMPARISON_FUNC_EQUAL;
			case rhi::DepthCompare::Always:		return D3D12_COMPARISON_FUNC_ALWAYS;
			}
			return D3D12_COMPARISON_FUNC_GREATER;
		}

		// The D3D12 address mode of an RHI one.
		D3D12_TEXTURE_ADDRESS_MODE toD3D12(rhi::AddressMode mode)
		{
			switch (mode)
			{
			case rhi::AddressMode::Repeat:	return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
			case rhi::AddressMode::Clamp:	return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
			case rhi::AddressMode::Mirror:	return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
			}
			return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		}

		// The D3D12 filter of a sampler: one value for the pixels, the levels and the anisotropy.
		D3D12_FILTER toD3D12Filter(const rhi::SamplerDesc& desc)
		{
			if (desc.maxAnisotropy > 1)
				return D3D12_FILTER_ANISOTROPIC;

			const auto type = [](rhi::Filter filter) {
				return filter == rhi::Filter::Linear ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT;
			};
			return D3D12_ENCODE_BASIC_FILTER(type(desc.filter), type(desc.filter), type(desc.mipFilter), D3D12_FILTER_REDUCTION_TYPE_STANDARD);
		}
	}

	bool Device::enableDebugLayer() 
	{
#ifdef NDEBUG
		return true;
#else
		Microsoft::WRL::ComPtr<ID3D12Debug> debug;
		const HRESULT hr = D3D12GetDebugInterface(IID_PPV_ARGS(&debug));
		if (FAILED(hr))
		{
			LATTICE_LOG_WARN(Renderer, "D3D12 debug layer unavailable (HRESULT 0x{:08X}): install the Windows optional feature \"Graphics Tools\" to get its messages", static_cast<unsigned long>(hr));
			return true;
		}

		debug->EnableDebugLayer();
		LATTICE_LOG_INFO(Renderer, "D3D12 debug layer enabled");
		return true;
#endif // NDEBUG
	}

	bool Device::pickAdapter()
	{
		const HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&_factory));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the DXGI factory (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return false;
		}

		// The adapters from the most to the least powerful, until DXGI has no more of them.
		for (UINT index = 0; ; ++index) 
		{
			Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
			const HRESULT found = _factory->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter));
			if (found == DXGI_ERROR_NOT_FOUND) 
			{
				break;
			}

			DXGI_ADAPTER_DESC1 desc{};
			const HRESULT described = adapter->GetDesc1(&desc);
			if ((FAILED(described)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
				continue;

			const HRESULT supported = D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, __uuidof(ID3D12Device), nullptr);
			if (SUCCEEDED(supported))
			{
				_adapter = adapter;
				break;
			}
		}

		if (!_adapter)
		{
			LATTICE_LOG_ERROR(Renderer, "No GPU supports Direct3D 12 at feature level 12_0");
			return false;
		}

		DXGI_ADAPTER_DESC1 desc{};
		const HRESULT described = _adapter->GetDesc1(&desc);
		if (FAILED(described))
		{
			_adapterName = "Unknown adapter";
		}
		else
		{
			// UTF-16 (Windows) to UTF-8: a first call for the size, a second one for the text.
			const int size = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, nullptr, 0, nullptr, nullptr);
			if (size <= 0)
			{
				_adapterName = "Unknown adapter";
			}
			else
			{
				_adapterName.resize(static_cast<std::size_t>(size));
				WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, _adapterName.data(), size, nullptr, nullptr);
				_adapterName.resize(static_cast<std::size_t>(size) - 1);	// drop the final '\0'
			}
		}

		LATTICE_LOG_INFO(Renderer, "GPU: {}", _adapterName);
		return true;
	}

	bool Device::createDevice()
	{
		const HRESULT hr = D3D12CreateDevice(_adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&_device));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the D3D12 device (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return false;
		}

		_device->SetName(L"Lattice device");
		_constants.emplace(_device.Get());
		_uploader.emplace(_device.Get());
		return true;
	}

	bool Device::createQueue()
	{
		return _graphics.create(*_device.Get(), D3D12_COMMAND_LIST_TYPE_DIRECT, L"Lattice graphics queue")
			&& _compute.create(*_device.Get(), D3D12_COMMAND_LIST_TYPE_COMPUTE, L"Lattice compute queue");
	}

	bool Device::createTargetHeaps()
	{
		return createTargetHeap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, kMaxDepthTargets, _dsvHeap, _freeDsvs)
			&& createTargetHeap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kMaxRenderTargets, _rtvHeap, _freeRtvs);
	}

	bool Device::createTargetHeap(D3D12_DESCRIPTOR_HEAP_TYPE type, std::uint32_t count, Microsoft::WRL::ComPtr<ID3D12DescriptorHeap>& heap, std::vector<D3D12_CPU_DESCRIPTOR_HANDLE>& free)
	{
		D3D12_DESCRIPTOR_HEAP_DESC desc{};
		desc.Type = type;
		desc.NumDescriptors = count;

		const HRESULT hr = _device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the {} view heap (HRESULT 0x{:08X})", type == D3D12_DESCRIPTOR_HEAP_TYPE_DSV ? "depth-stencil" : "render target", static_cast<unsigned long>(hr));
			return false;
		}

		// The size of a view depends on the GPU. Every place of the heap starts free.
		const UINT viewSize = _device->GetDescriptorHandleIncrementSize(type);
		D3D12_CPU_DESCRIPTOR_HANDLE view = heap->GetCPUDescriptorHandleForHeapStart();
		for (std::uint32_t i = 0; i < count; ++i)
		{
			free.push_back(view);
			view.ptr += viewSize;
		}
		return true;
	}

	bool Device::createCommandSignatures()
	{
		// The structs of the RHI must be the ones D3D12 reads.
		static_assert(sizeof(rhi::DispatchArguments) == sizeof(D3D12_DISPATCH_ARGUMENTS));
		static_assert(sizeof(rhi::DrawIndexedArguments) == sizeof(D3D12_DRAW_INDEXED_ARGUMENTS));
		static_assert(offsetof(rhi::DrawIndexedArguments, instanceCount) == offsetof(D3D12_DRAW_INDEXED_ARGUMENTS, InstanceCount));
		static_assert(offsetof(rhi::DrawIndexedArguments, firstIndex) == offsetof(D3D12_DRAW_INDEXED_ARGUMENTS, StartIndexLocation));
		static_assert(offsetof(rhi::DrawIndexedArguments, baseVertex) == offsetof(D3D12_DRAW_INDEXED_ARGUMENTS, BaseVertexLocation));
		static_assert(offsetof(rhi::DrawIndexedArguments, firstInstance) == offsetof(D3D12_DRAW_INDEXED_ARGUMENTS, StartInstanceLocation));

		const auto create = [&](D3D12_INDIRECT_ARGUMENT_TYPE type, UINT stride, Microsoft::WRL::ComPtr<ID3D12CommandSignature>& signature) {
			D3D12_INDIRECT_ARGUMENT_DESC argument{};
			argument.Type = type;
			D3D12_COMMAND_SIGNATURE_DESC desc{};
			desc.ByteStride = stride;
			desc.NumArgumentDescs = 1;
			desc.pArgumentDescs = &argument;
			// No root signature: the buffer changes no binding.
			const HRESULT hr = _device->CreateCommandSignature(&desc, nullptr, IID_PPV_ARGS(&signature));
			if (FAILED(hr))
				LATTICE_LOG_ERROR(Renderer, "Could not create a command signature (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return SUCCEEDED(hr);
		};
		return create(D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH, sizeof(rhi::DispatchArguments), _dispatchSignature)
			&& create(D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED, sizeof(rhi::DrawIndexedArguments), _drawIndexedSignature);
	}

	ID3D12CommandSignature& Device::dispatchSignature() const noexcept
	{
		return *_dispatchSignature.Get();
	}

	ID3D12CommandSignature& Device::drawIndexedSignature() const noexcept
	{
		return *_drawIndexedSignature.Get();
	}

	void Device::waitIdle()
	{
		// Called by the destructor, even when create() stopped before the queues.
		if (!_graphics.isCreated() || !_compute.isCreated())
			return;

		flushUploads();
		if (!signalFrame())
			return;

		waitForFence(_fenceValue);
		releaseCompleted();	// the GPU is idle: everything pending goes
	}

	bool Device::signalFrame()
	{
		++_fenceValue;
		// Both, even if the first fails.
		const bool graphics = _graphics.endFrame(_fenceValue);
		const bool compute = _compute.endFrame(_fenceValue);
		return graphics && compute;
	}

	std::uint64_t Device::completedFrame() const
	{
		return std::min(_graphics.completedFrame(), _compute.completedFrame());
	}

	void Device::flushUploads()
	{
		ID3D12CommandList* list = _uploader->close();
		if (list == nullptr)
			return;

		// A call of its own: buffers go back to the COMMON state at the end of it.
		_lastUpload = _graphics.execute(*list);
		_uploader->retire(_fenceValue + 1);
	}

	void Device::waitForFence(std::uint64_t value)
	{
		_graphics.waitForFrame(value);
		_compute.waitForFrame(value);
	}

	Device::~Device()
	{
		waitIdle();
	}

	std::unique_ptr<Device> Device::create()
	{
		// Not std::make_unique: it cannot reach the private constructor.
		std::unique_ptr<Device> device(new Device());

		// The steps in order. The first failure stops everything: the half-built device is
		// destroyed with the unique_ptr, and the destructor copes with missing members.
		if (!device->enableDebugLayer() || !device->pickAdapter() || !device->createDevice() || !device->createQueue() || !device->createTargetHeaps() || !device->createCommandSignatures())
		{
			return nullptr;
		}

		device->_descriptors = DescriptorHeaps::create(*device->_device.Get());
		if (!device->_descriptors)
			return nullptr;

		return device;
	}

	rhi::Backend Device::backend() const noexcept
	{
		return rhi::Backend::D3D12;
	}

	std::string_view Device::adapterName() const noexcept
	{
		return _adapterName;
	}

	std::unique_ptr<rhi::SwapChain> Device::createSwapChain(platform::Window& window)
	{
		return SwapChain::create(*this, *_factory.Get(), _graphics.native(), static_cast<HWND>(window.nativeHandle().hwnd), window.width(), window.height());
	}

	rhi::TextureHandle Device::addTexture(Texture texture)
	{
		return _textures.add(std::move(texture));
	}

	void Device::removeTexture(rhi::TextureHandle handle)
	{
		// Its views go back to the free ones. Not the one of an image of the swap chain, which has its
		// own heap.
		const Texture* removed = texture(handle);
		if (removed != nullptr && removed->dsv.ptr != 0)
			_freeDsvs.push_back(removed->dsv);
		if (removed != nullptr && removed->rtv.ptr != 0 && removed->ownedByDevice)
			_freeRtvs.push_back(removed->rtv);
		if (removed != nullptr)
			removeShaderViews(*removed);

		_textures.remove(handle);
	}

	void Device::removeShaderViews(const Texture& texture)
	{
		if (texture.srv.ptr != 0)
			_descriptors->removeView(texture.srv);
		for (const D3D12_CPU_DESCRIPTOR_HANDLE view : texture.uavs)
			_descriptors->removeView(view);
	}

	Texture* Device::texture(rhi::TextureHandle handle)
	{
		return _textures.get(handle);
	}

	ID3D12Device& Device::nativeDevice() const noexcept
	{
		return *_device.Get();
	}

	std::unique_ptr<rhi::CommandList> Device::createCommandList(rhi::QueueType queue)
	{
		return CommandList::create(*this, queue);
	}

	Queue& Device::queue(rhi::QueueType type) noexcept
	{
		return type == rhi::QueueType::Compute ? _compute : _graphics;
	}

	void Device::beginFrame()
	{
		// 0 the first time round: the fence starts at 0, nothing to wait for.
		waitForFence(_frameFenceValues[_frameIndex]);
		releaseCompleted();
		_descriptors->beginFrame(_frameIndex);
	}

	rhi::SyncPoint Device::submit(rhi::CommandList& list, std::initializer_list<rhi::SyncPoint> after)
	{
		flushUploads();	// first: list may draw what they fill

		// This device created list: it is a d3d12::CommandList.
		const CommandList& d3dList = static_cast<CommandList&>(list);
		if constexpr (rhi::kChecksStates)
			_bufferStates.submit(d3dList.bufferStates());
		const rhi::QueueType type = d3dList.queue();
		Queue& target = queue(type);

		// The resources created so far are filled by the graphics queue.
		if (type == rhi::QueueType::Compute)
			target.waitForList(_graphics, _lastUpload);
		for (const rhi::SyncPoint& point : after)
		{
			if (point.value > queue(point.queue).lastList())
			{
				// Waiting for it would stop the queue for ever.
				LATTICE_LOG_ERROR(Renderer, "A command list cannot wait for list {} of the {} queue: only {} were submitted", point.value,
					point.queue == rhi::QueueType::Compute ? "compute" : "graphics", queue(point.queue).lastList());
				continue;
			}
			// The lists of the same queue already run in order.
			if (point.queue != type)
				target.waitForList(queue(point.queue), point.value);
		}

		const std::uint64_t value = target.execute(d3dList.native());

		// Its copies are done at the end of the frame, the first to follow this work.
		for (const rhi::ReadbackHandle handle : d3dList.readbacks())
		{
			if (Readback* readback = _readbacks.get(handle))
				readback->fenceValue = _fenceValue + 1;
		}
		return { type, value };
	}

	void Device::endFrame()
	{
		flushUploads();	// nothing left, unless resources were created since submit()
		(void)signalFrame();	// a failure is logged: see below
		_frameFenceValues[_frameIndex] = _fenceValue;
		_frameIndex = (_frameIndex + 1) % rhi::kFramesInFlight;

		// The frame's constants wait for the value just signalled. If the signal failed, the value
		// is never reached and the pages never come back: memory lost, but never overwritten while
		// the GPU reads it.
		_constants->retire(_fenceValue);
	}

	ConstantAllocator& Device::constants() noexcept
	{
		return *_constants;
	}

	DescriptorHeaps& Device::descriptors() noexcept
	{
		return *_descriptors;
	}

	std::uint32_t Device::frameIndex() const noexcept
	{
		return _frameIndex;
	}

	rhi::BufferHandle Device::createBuffer(const rhi::BufferDesc& desc)
	{
		if (desc.size == 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create buffer \"{}\": its size is 0", desc.name);
			return {};
		}

		if (desc.usage == rhi::BufferUsage::Index && desc.stride != 2 && desc.stride != 4)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create index buffer \"{}\": its stride is {} bytes, an index is 2 or 4", desc.name, desc.stride);
			return {};
		}

		const bool isStorage = desc.usage == rhi::BufferUsage::Storage;
		if (isStorage && (desc.stride == 0 || desc.stride % 4 != 0 || desc.stride > rhi::kMaxStorageStride))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create storage buffer \"{}\": its stride is {} bytes, it must be a multiple of 4, from 4 to {}", desc.name, desc.stride, rhi::kMaxStorageStride);
			return {};
		}
		if (isStorage && desc.size % desc.stride != 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create storage buffer \"{}\": {} bytes is not a whole number of elements of {} bytes", desc.name, desc.size, desc.stride);
			return {};
		}

		if (desc.size > UINT32_MAX)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create buffer \"{}\": {} bytes, more than the 4 GB a buffer view can address", desc.name, desc.size);
			return {};
		}

		D3D12_HEAP_PROPERTIES heap{};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;

		D3D12_RESOURCE_DESC resourceDesc{};
		resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		resourceDesc.Width = desc.size;
		resourceDesc.Height = 1;
		resourceDesc.DepthOrArraySize = 1;
		resourceDesc.MipLevels = 1;
		resourceDesc.Format = DXGI_FORMAT_UNKNOWN;
		resourceDesc.SampleDesc.Count = 1;
		resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		// Lets compute shaders write it. Only when needed: it can make the other uses slower.
		if (isStorage)
			resourceDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

		Buffer buffer;
		const HRESULT hr = _device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&buffer.resource));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create buffer \"{}\" of {} bytes (HRESULT 0x{:08X})", desc.name, desc.size, static_cast<unsigned long>(hr));
			return {};
		}

		if (!desc.name.empty())
			buffer.resource->SetName(toWide(desc.name).c_str());

		// Gives the views back, if the buffer cannot be created after all.
		const auto removeViews = [&] {
			if (buffer.srv.ptr != 0)
				_descriptors->removeView(buffer.srv);
			if (buffer.uav.ptr != 0)
				_descriptors->removeView(buffer.uav);
		};
		if (isStorage)
		{
			const std::uint32_t count = static_cast<std::uint32_t>(desc.size / desc.stride);
			buffer.srv = _descriptors->addBufferView(*buffer.resource.Get(), count, desc.stride);
			buffer.uav = _descriptors->addStorageView(*buffer.resource.Get(), count, desc.stride);
			if (buffer.srv.ptr == 0 || buffer.uav.ptr == 0)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create buffer \"{}\": the {} views of textures and buffers are all in use", desc.name, DescriptorHeaps::kMaxViews);
				removeViews();
				return {};
			}
		}

		// Last: once recorded, the copy needs the buffer to live until it is done.
		if (desc.initialData && !_uploader->upload(*buffer.resource.Get(), desc.initialData, desc.size))
		{
			removeViews();
			LATTICE_LOG_ERROR(Renderer, "Could not create buffer \"{}\": its data could not be copied", desc.name);
			return {};
		}

		buffer.size = static_cast<std::uint32_t>(desc.size);
		buffer.stride = desc.stride;
		buffer.usage = desc.usage;
		const rhi::BufferHandle handle = _buffers.add(std::move(buffer));
		if constexpr (rhi::kChecksStates)
		{
			if (isStorage)
				_bufferStates.add(handle, desc.name);
		}
		return handle;
	}

	void Device::removeBuffer(rhi::BufferHandle handle)
	{
		const Buffer* removed = _buffers.get(handle);
		if (removed != nullptr && removed->srv.ptr != 0)
			_descriptors->removeView(removed->srv);
		if (removed != nullptr && removed->uav.ptr != 0)
			_descriptors->removeView(removed->uav);
		_buffers.remove(handle);
		if constexpr (rhi::kChecksStates)
			_bufferStates.remove(handle);
	}

	bool Device::writeBuffer(rhi::BufferHandle handle, std::uint64_t offset, const void* data, std::uint64_t size)
	{
		const Buffer* target = buffer(handle);
		if (target == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Write into a null or destroyed buffer (slot {}, generation {})", handle.index, handle.generation);
			return false;
		}
		if (target->usage == rhi::BufferUsage::Storage)
		{
			LATTICE_LOG_ERROR(Renderer, "writeBuffer into a storage buffer (slot {}): use CommandList::updateBuffer", handle.index);
			return false;
		}
		if (size == 0)
			return true;
		// Without an addition, which could go past the largest number and come back to 0.
		if (size > target->size || offset > target->size - size)
		{
			LATTICE_LOG_ERROR(Renderer, "Write of {} bytes at {} in a buffer of {} bytes (slot {})", size, offset, target->size, handle.index);
			return false;
		}
		if (!_uploader->upload(*target->resource.Get(), data, size, offset))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not write {} bytes into a buffer (slot {})", size, handle.index);
			return false;
		}
		return true;
	}

	void Device::destroy(rhi::BufferHandle buffer)
	{
		// The GPU may still read it in a frame in flight. The next signal (endFrame or waitIdle)
		// comes after all the work submitted so far: once the fence reaches it, the buffer is free.
		if (!buffer.isNull())
			_pendingBuffers.push_back({ buffer, _fenceValue + 1 });
	}

	void Device::releaseCompleted()
	{
		// Read once: the GPU keeps moving, everything is checked against the same point.
		const std::uint64_t completed = completedFrame();
		releaseCompleted(_pendingPipelines, _pipelines, completed);
		releaseCompleted(_pendingComputePipelines, _computePipelines, completed);
		releaseCompleted(_pendingReadbacks, _readbacks, completed);
		_constants->releaseCompleted(completed);
		_uploader->releaseCompleted(completed);
		// Not the template: removeBuffer() and removeTexture() also free the views.
		std::erase_if(_pendingBuffers, [&](const Pending<rhi::BufferTag>& item) {
			if (item.fenceValue > completed)
				return false;
			removeBuffer(item.handle);
			return true;
		});
		std::erase_if(_pendingTextures, [&](const Pending<rhi::TextureTag>& item) {
			if (item.fenceValue > completed)
				return false;
			removeTexture(item.handle);
			return true;
		});
	}

	template<typename Tag, typename T>
	void Device::releaseCompleted(std::vector<Pending<Tag>>& pending, rhi::Pool<Tag, T>& pool, std::uint64_t completed)
	{
		std::erase_if(pending, [&](const Pending<Tag>& item) {
			if (item.fenceValue > completed)
				return false;
			pool.remove(item.handle);
			return true;
		});
	}

	Buffer* Device::buffer(rhi::BufferHandle handle)
	{
		return _buffers.get(handle);
	}

	bool Device::createBindings(std::span<const rhi::ShaderBytecode* const> shaders, std::string_view name, PipelineBindings& bindings)
	{
		// Which register a shader uses, by its letter: "t3".
		const auto registerName = [](const rhi::ShaderBinding& binding) {
			return rhi::registerLetter(binding.kind) + std::to_string(binding.slot);
		};
		// Notes the size a shader expects at a slot. False if a shader before it expects another one.
		const auto setSize = [&](std::uint32_t& size, const rhi::ShaderBinding& binding) {
			if (size != 0 && size != binding.size)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": slot {} is read as {} bytes by one shader and {} bytes by the other", name, registerName(binding), size, binding.size);
				return false;
			}
			size = binding.size;
			return true;
		};

		bool isCompute = false;
		std::uint32_t constantsRead = 0;	// bit N for bN
		std::uint32_t flatRead = 0;			// bit N for tN, read as a Texture2D
		for (const rhi::ShaderBytecode* shader : shaders)
		{
			isCompute = shader->stage == rhi::ShaderStage::Compute;
			for (const rhi::ShaderBinding& binding : shader->bindings)
			{
				if (binding.slot >= rhi::maxSlots(binding.kind))
				{
					LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": its {} shader reads slot {}, the last slot is {}{}", name, stageName(shader->stage), registerName(binding), rhi::registerLetter(binding.kind), rhi::maxSlots(binding.kind) - 1);
					return false;
				}

				const std::uint32_t bit = 1u << binding.slot;
				switch (binding.kind)
				{
				case rhi::ShaderBindingKind::ConstantBuffer:
					if (!setSize(bindings.constantSizes[binding.slot], binding))
						return false;
					constantsRead |= bit;
					break;
				case rhi::ShaderBindingKind::Texture:
					bindings.texturesRead |= bit;
					flatRead |= bit;
					break;
				case rhi::ShaderBindingKind::TextureCube:
					bindings.texturesRead |= bit;
					bindings.cubesRead |= bit;
					break;
				case rhi::ShaderBindingKind::Buffer:
					if (!setSize(bindings.bufferStrides[binding.slot], binding))
						return false;
					bindings.buffersRead |= bit;
					break;
				case rhi::ShaderBindingKind::Sampler:
					bindings.samplersRead |= bit;
					break;
				case rhi::ShaderBindingKind::StorageBuffer:
					bindings.storageStrides[binding.slot] = binding.size;
					bindings.storageBuffersUsed |= bit;
					break;
				case rhi::ShaderBindingKind::StorageTexture:
					bindings.storageTexturesUsed |= bit;
					break;
				case rhi::ShaderBindingKind::StorageTextureArray:
					bindings.storageTexturesUsed |= bit;
					bindings.cubesWritten |= bit;
					break;
				}
			}
		}

		const std::uint32_t storageUsed = bindings.storageBuffersUsed | bindings.storageTexturesUsed;
		if (storageUsed != 0 && !isCompute)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": it uses u{}, only a compute shader can write to a resource", name, std::countr_zero(storageUsed));
			return false;
		}
		// loadShader checks it inside a shader, not between two.
		if (const std::uint32_t both = bindings.texturesRead & bindings.buffersRead; both != 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": slot t{} is a texture for one shader and a buffer for the other", name, std::countr_zero(both));
			return false;
		}

		if (const std::uint32_t both = flatRead & bindings.cubesRead; both != 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": slot t{} is a cube for one shader and a flat texture for the other", name, std::countr_zero(both));
			return false;
		}

		// bit_width: the highest slot used + 1.
		bindings.constantSlots = slotTier(std::bit_width(constantsRead));
		bindings.textureSlots = std::min(slotTier(std::bit_width(bindings.texturesRead | bindings.buffersRead)), rhi::kMaxTextureSlots);	// 24 is not a power of two
		bindings.samplerSlots = slotTier(std::bit_width(bindings.samplersRead));
		bindings.storageSlots = slotTier(std::bit_width(storageUsed));
		bindings.rootSignature = rootSignature({ bindings.constantSlots, bindings.textureSlots, bindings.samplerSlots, bindings.storageSlots, isCompute });
		return bindings.rootSignature != nullptr;
	}

	rhi::PipelineHandle Device::createPipeline(const rhi::PipelineDesc& desc)
	{
		const bool hasDepth = desc.depthFormat != rhi::Format::Unknown;
		const bool hasColor = desc.renderTargetFormat != rhi::Format::Unknown;
		if (!hasColor && !hasDepth)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": renderTargetFormat is Unknown (SwapChain::format() for the back buffer), and so is depthFormat: it draws into nothing", desc.name);
			return {};
		}

		// Without a colour, the depth can be written without a pixel shader.
		if (!desc.vertexShader || (hasColor && !desc.pixelShader))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": it needs a vertex shader and a pixel shader", desc.name);
			return {};
		}

		if ((desc.pixelShader && desc.pixelShader->stage != rhi::ShaderStage::Pixel) || desc.vertexShader->stage != rhi::ShaderStage::Vertex)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": a shader is not of its stage (vertexShader must be a vertex shader, pixelShader a pixel shader)", desc.name);
			return {};
		}

		if (hasDepth && desc.depthFormat != rhi::Format::D32Float)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": depthFormat must be D32Float, or Unknown to draw without a depth target", desc.name);
			return {};
		}

		if (hasDepth && desc.depthWrite && !desc.depthTest)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": depthWrite needs depthTest, no depth is written when the test is off", desc.name);
			return {};
		}

		Pipeline pipeline;
		pipeline.renderTargetFormat = desc.renderTargetFormat;
		pipeline.depthFormat = desc.depthFormat;

		const std::array shaders{ desc.vertexShader, desc.pixelShader };
		if (!createBindings(std::span(shaders).first(desc.pixelShader ? 2 : 1), desc.name, pipeline))
			return {};

		std::vector<D3D12_INPUT_ELEMENT_DESC> elements;
		elements.reserve(desc.vertexAttributes.size());

		std::uint32_t locations = 0;	// bit N: location N is taken
		for (const rhi::VertexAttribute& attribute : desc.vertexAttributes)
		{
			if (attribute.location >= rhi::kMaxVertexAttributes)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": a vertex attribute has location {}, the last one is {}", desc.name, attribute.location, rhi::kMaxVertexAttributes - 1);
				return {};
			}
			if ((locations >> attribute.location & 1) != 0)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": two vertex attributes have location {}", desc.name, attribute.location);
				return {};
			}
			locations |= 1u << attribute.location;

			// ATTRIBUTE2 in HLSL is a name and a number for D3D12.
			D3D12_INPUT_ELEMENT_DESC element{};
			element.SemanticName = "ATTRIBUTE";
			element.SemanticIndex = attribute.location;
			element.Format = toDxgi(attribute.format);
			element.AlignedByteOffset = attribute.offset;
			element.InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
			if (attribute.perInstance)
			{
				if (desc.instanceStride == 0)
				{
					LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": attribute {} is read once per instance, and instanceStride is 0", desc.name, attribute.location);
					return {};
				}
				element.InputSlot = 1;				// the buffer of setInstanceBuffer
				element.InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA;
				element.InstanceDataStepRate = 1;	// another element for each instance
				pipeline.instanceStride = desc.instanceStride;
			}
			else
				pipeline.readsVertices = true;
			elements.push_back(element);
		}

		D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
		psoDesc.pRootSignature = pipeline.rootSignature.Get();
		psoDesc.VS = { desc.vertexShader->code.data(), desc.vertexShader->code.size() };
		if (desc.pixelShader)
			psoDesc.PS = { desc.pixelShader->code.data(), desc.pixelShader->code.size() };

		psoDesc.InputLayout = { elements.data(), static_cast<UINT>(elements.size()) };
		psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
		psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
		psoDesc.RasterizerState.CullMode = toD3D12(desc.cullMode);
		// A front face is clockwise in every backend (ADR-0010): not a setting.
		psoDesc.RasterizerState.FrontCounterClockwise = FALSE;
		psoDesc.RasterizerState.DepthClipEnable = TRUE;

		// Left at zero without a depth target: no test, no write, no format.
		if (hasDepth)
		{
			psoDesc.DepthStencilState.DepthEnable = desc.depthTest;
			psoDesc.DepthStencilState.DepthWriteMask = desc.depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
			psoDesc.DepthStencilState.DepthFunc = toD3D12(desc.depthCompare);
			psoDesc.DSVFormat = toDxgi(desc.depthFormat);
		}

		psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
		psoDesc.SampleMask = UINT_MAX;
		psoDesc.NumRenderTargets = hasColor ? 1 : 0;	// the format is then Unknown, as D3D12 wants
		psoDesc.RTVFormats[0] = toDxgi(desc.renderTargetFormat);
		psoDesc.SampleDesc.Count = 1;

		const HRESULT hr = _device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&pipeline.pipelineState));
		if (FAILED(hr)) {
			// The debug layer writes the exact reason to the debug output (an input of the
			// vertex shader that no attribute gives, a shader of the wrong model...).
			LATTICE_LOG_ERROR(Renderer, "Could not create the pipeline state of pipeline \"{}\" (HRESULT 0x{:08X}); the D3D12 debug output tells why", desc.name, static_cast<unsigned long>(hr));
			return {};
		}

		// The root signature is shared: it keeps the name of its tier, given by rootSignature().
		if (!desc.name.empty()) 
			pipeline.pipelineState->SetName(toWide(desc.name).c_str());

		pipeline.topology = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
		return _pipelines.add(std::move(pipeline));
	}

	rhi::TextureHandle Device::createTexture(const rhi::TextureDesc& desc)
	{
		if (desc.width == 0 || desc.height == 0 || desc.width > rhi::kMaxTextureSize || desc.height > rhi::kMaxTextureSize)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": its size is {}x{}, each side must be from 1 to {}", desc.name, desc.width, desc.height, rhi::kMaxTextureSize);
			return {};
		}

		if (desc.isCube && (desc.usage != rhi::TextureUsage::Storage || desc.width != desc.height))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": a cube must be a storage texture with square faces, not {}x{}", desc.name, desc.width, desc.height);
			return {};
		}

		switch (desc.usage)
		{
		case rhi::TextureUsage::DepthTarget:	return createDepthTarget(desc);
		case rhi::TextureUsage::Sampled:		return createSampledTexture(desc);
		case rhi::TextureUsage::RenderTarget:	return createRenderTarget(desc);
		case rhi::TextureUsage::Storage:		return createStorageTexture(desc);
		}
		LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": unknown usage {}", desc.name, static_cast<int>(desc.usage));
		return {};
	}

	rhi::TextureHandle Device::createSampledTexture(const rhi::TextureDesc& desc)
	{
		const std::uint32_t blockSize = rhi::blockSize(desc.format);	// 0: not compressed
		if (blockSize == 0 && desc.format != rhi::Format::RGBA8Unorm && desc.format != rhi::Format::RGBA8UnormSrgb)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the format of a sampled texture must be RGBA8Unorm, RGBA8UnormSrgb, BC5Unorm, BC7Unorm or BC7UnormSrgb", desc.name);
			return {};
		}

		// Only the full image: a smaller level can end inside a block.
		if (blockSize != 0 && (desc.width % 4 != 0 || desc.height % 4 != 0))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": its size is {}x{}, each side must be a multiple of 4 for a compressed format", desc.name, desc.width, desc.height);
			return {};
		}

		const std::uint32_t maxLevels = rhi::maxTextureLevels(desc.width, desc.height);
		if (desc.levels.empty() || desc.levels.size() > maxLevels)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": it has {} levels, {}x{} pixels take from 1 to {}", desc.name, desc.levels.size(), desc.width, desc.height, maxLevels);
			return {};
		}

		for (std::size_t level = 0; level < desc.levels.size(); ++level)
		{
			// A row of blocks if it is compressed: one that is only partly used is stored whole.
			const std::uint32_t levelWidth = std::max(1u, desc.width >> level);
			const std::uint32_t rowSize = blockSize != 0 ? (levelWidth + 3) / 4 * blockSize : levelWidth * rhi::bytesPerPixel(desc.format);
			const rhi::TextureLevel& pixels = desc.levels[level];
			if (pixels.data == nullptr || (pixels.rowPitch != 0 && pixels.rowPitch < rowSize))
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": level {} has {}", desc.name, level, pixels.data == nullptr ? "no data" : "a rowPitch smaller than a row");
				return {};
			}
		}

		D3D12_HEAP_PROPERTIES heap{};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;

		D3D12_RESOURCE_DESC resourceDesc{};
		resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		resourceDesc.Width = desc.width;
		resourceDesc.Height = desc.height;
		resourceDesc.DepthOrArraySize = 1;
		resourceDesc.MipLevels = static_cast<UINT16>(desc.levels.size());
		resourceDesc.Format = toDxgi(desc.format);
		resourceDesc.SampleDesc.Count = 1;
		resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;

		Texture texture;
		const HRESULT hr = _device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&texture.resource));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\" of {}x{} (HRESULT 0x{:08X})", desc.name, desc.width, desc.height, static_cast<unsigned long>(hr));
			return {};
		}

		if (!desc.name.empty())
			texture.resource->SetName(toWide(desc.name).c_str());

		texture.srv = _descriptors->addView(*texture.resource.Get());
		if (texture.srv.ptr == 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the {} views of textures and buffers are all in use", desc.name, DescriptorHeaps::kMaxViews);
			return {};
		}

		// Last, as for a buffer: once recorded, the copy needs the texture to live until it is done.
		if (!_uploader->upload(*texture.resource.Get(), desc.levels))
		{
			_descriptors->removeView(texture.srv);
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": its pixels could not be copied", desc.name);
			return {};
		}

		texture.format = desc.format;
		texture.ownedByDevice = true;
		return addTexture(std::move(texture));
	}

	rhi::TextureHandle Device::createDepthTarget(const rhi::TextureDesc& desc)
	{
		if (desc.format != rhi::Format::D32Float)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the format of a depth target must be D32Float", desc.name);
			return {};
		}

		if (!desc.levels.empty())
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": a depth target takes no levels, it is drawn into", desc.name);
			return {};
		}

		// The view is taken at the end, once nothing can fail; this only checks that there is one.
		if (_freeDsvs.empty())
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the {} depth targets of the device are all in use", desc.name, kMaxDepthTargets);
			return {};
		}

		// Default heap: video memory, which the CPU cannot reach and has no need to.
		D3D12_HEAP_PROPERTIES heap{};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;

		D3D12_RESOURCE_DESC resourceDesc{};
		resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		resourceDesc.Width = desc.width;
		resourceDesc.Height = desc.height;
		resourceDesc.DepthOrArraySize = 1;
		resourceDesc.MipLevels = 1;
		// 32 bits without a type: D3D12 refuses to let shaders read a D32_FLOAT texture. Each view says
		// what the bits are, a depth to draw with it, a float to read it.
		resourceDesc.Format = DXGI_FORMAT_R32_TYPELESS;
		resourceDesc.SampleDesc.Count = 1;
		resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
		resourceDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

		// The value clears will use, known in advance: faster clears. 0 is the farthest depth with
		// reversed-Z (ADR-0019, section 4).
		D3D12_CLEAR_VALUE clearValue{};
		clearValue.Format = toDxgi(desc.format);
		clearValue.DepthStencil.Depth = 0.0f;

		Texture texture;
		const HRESULT hr = _device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_RESOURCE_STATE_DEPTH_WRITE, &clearValue, IID_PPV_ARGS(&texture.resource));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\" of {}x{} (HRESULT 0x{:08X})", desc.name, desc.width, desc.height, static_cast<unsigned long>(hr));
			return {};
		}

		if (!desc.name.empty())
			texture.resource->SetName(toWide(desc.name).c_str());

		texture.srv = _descriptors->addView(*texture.resource.Get(), DXGI_FORMAT_R32_FLOAT);
		if (texture.srv.ptr == 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the {} views of textures and buffers are all in use", desc.name, DescriptorHeaps::kMaxViews);
			return {};
		}

		D3D12_DEPTH_STENCIL_VIEW_DESC viewDesc{};
		viewDesc.Format = toDxgi(desc.format);
		viewDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
		texture.dsv = _freeDsvs.back();
		_freeDsvs.pop_back();
		_device->CreateDepthStencilView(texture.resource.Get(), &viewDesc, texture.dsv);
		texture.format = desc.format;
		texture.ownedByDevice = true;
		return addTexture(std::move(texture));
	}

	rhi::TextureHandle Device::createRenderTarget(const rhi::TextureDesc& desc)
	{
		if (desc.format != rhi::Format::RGBA16Float && desc.format != rhi::Format::RG16Float && desc.format != rhi::Format::RGBA8Unorm && desc.format != rhi::Format::RGBA8UnormSrgb
			&& desc.format != rhi::Format::BGRA8UnormSrgb)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the format of a render target must be RGBA16Float, RG16Float, RGBA8Unorm, RGBA8UnormSrgb or BGRA8UnormSrgb", desc.name);
			return {};
		}

		if (!desc.levels.empty())
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": a render target takes no levels, it is drawn into", desc.name);
			return {};
		}

		// The view is taken at the end, once nothing can fail; this only checks that there is one.
		if (_freeRtvs.empty())
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the {} render targets of the device are all in use", desc.name, kMaxRenderTargets);
			return {};
		}

		D3D12_HEAP_PROPERTIES heap{};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;

		D3D12_RESOURCE_DESC resourceDesc{};
		resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		resourceDesc.Width = desc.width;
		resourceDesc.Height = desc.height;
		resourceDesc.DepthOrArraySize = 1;
		resourceDesc.MipLevels = 1;
		resourceDesc.Format = toDxgi(desc.format);
		resourceDesc.SampleDesc.Count = 1;
		resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
		resourceDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

		// The colour clears will use, known in advance: faster clears.
		D3D12_CLEAR_VALUE clearValue{};
		clearValue.Format = resourceDesc.Format;
		clearValue.Color[0] = desc.clearColor.x;
		clearValue.Color[1] = desc.clearColor.y;
		clearValue.Color[2] = desc.clearColor.z;
		clearValue.Color[3] = desc.clearColor.w;

		Texture texture;
		const HRESULT hr = _device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_RESOURCE_STATE_RENDER_TARGET, &clearValue, IID_PPV_ARGS(&texture.resource));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\" of {}x{} (HRESULT 0x{:08X})", desc.name, desc.width, desc.height, static_cast<unsigned long>(hr));
			return {};
		}

		if (!desc.name.empty())
			texture.resource->SetName(toWide(desc.name).c_str());

		texture.srv = _descriptors->addView(*texture.resource.Get());
		if (texture.srv.ptr == 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the {} views of textures and buffers are all in use", desc.name, DescriptorHeaps::kMaxViews);
			return {};
		}

		texture.rtv = _freeRtvs.back();
		_freeRtvs.pop_back();
		_device->CreateRenderTargetView(texture.resource.Get(), nullptr, texture.rtv);
		texture.format = desc.format;
		texture.ownedByDevice = true;
		return addTexture(std::move(texture));
	}

	rhi::TextureHandle Device::createStorageTexture(const rhi::TextureDesc& desc)
	{
		// Not RGBA8UnormSrgb: D3D12 cannot write it from a compute shader.
		if (desc.format != rhi::Format::RGBA8Unorm && desc.format != rhi::Format::RGBA16Float && desc.format != rhi::Format::R32Float && desc.format != rhi::Format::R32Uint)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the format of a storage texture must be RGBA8Unorm, RGBA16Float, R32Float or R32Uint", desc.name);
			return {};
		}

		if (!desc.levels.empty())
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": a storage texture takes no levels but a levelCount, compute shaders write it", desc.name);
			return {};
		}

		const std::uint32_t maxLevels = rhi::maxTextureLevels(desc.width, desc.height);
		if (desc.levelCount == 0 || desc.levelCount > maxLevels)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": its levelCount is {}, {}x{} pixels take from 1 to {}", desc.name, desc.levelCount, desc.width, desc.height, maxLevels);
			return {};
		}

		D3D12_HEAP_PROPERTIES heap{};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;

		D3D12_RESOURCE_DESC resourceDesc{};
		resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		resourceDesc.Width = desc.width;
		resourceDesc.Height = desc.height;
		resourceDesc.DepthOrArraySize = desc.isCube ? 6 : 1;
		resourceDesc.MipLevels = static_cast<UINT16>(desc.levelCount);
		resourceDesc.Format = toDxgi(desc.format);
		resourceDesc.SampleDesc.Count = 1;
		resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
		resourceDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

		// No clear value: only for the textures drawn into.
		Texture texture;
		const HRESULT hr = _device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&texture.resource));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\" of {}x{} (HRESULT 0x{:08X})", desc.name, desc.width, desc.height, static_cast<unsigned long>(hr));
			return {};
		}

		if (!desc.name.empty())
			texture.resource->SetName(toWide(desc.name).c_str());

		// One view to read every level, one to write each level.
		texture.isCube = desc.isCube;
		texture.srv = _descriptors->addView(*texture.resource.Get(), DXGI_FORMAT_UNKNOWN, desc.isCube);
		bool hasViews = texture.srv.ptr != 0;
		for (std::uint32_t level = 0; hasViews && level < desc.levelCount; ++level)
		{
			const D3D12_CPU_DESCRIPTOR_HANDLE view = _descriptors->addStorageTextureView(*texture.resource.Get(), level, desc.isCube);
			hasViews = view.ptr != 0;
			if (hasViews)
				texture.uavs.push_back(view);
		}
		if (!hasViews)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the {} views of textures and buffers are all in use", desc.name, DescriptorHeaps::kMaxViews);
			removeShaderViews(texture);	// the ones already taken
			return {};
		}

		texture.format = desc.format;
		texture.ownedByDevice = true;
		return addTexture(std::move(texture));
	}

	void Device::destroy(rhi::TextureHandle handle)
	{
		if (handle.isNull())
			return;

		const Texture* destroyed = texture(handle);
		if (destroyed == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Destroy of a texture already released (slot {}, generation {})", handle.index, handle.generation);
			return;
		}
		if (!destroyed->ownedByDevice)
		{
			LATTICE_LOG_ERROR(Renderer, "Destroy of an image of the swap chain (slot {}): only the swap chain can release it", handle.index);
			return;
		}

		// Same as for buffers: released once the GPU reaches the next signal.
		_pendingTextures.push_back({ handle, _fenceValue + 1 });
	}

	rhi::SamplerHandle Device::createSampler(const rhi::SamplerDesc& desc)
	{
		if (desc.maxAnisotropy < 1 || desc.maxAnisotropy > rhi::kMaxAnisotropy)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create a sampler: its maxAnisotropy is {}, it must be from 1 to {}", desc.maxAnisotropy, rhi::kMaxAnisotropy);
			return {};
		}
		if (desc.maxAnisotropy > 1 && (desc.filter != rhi::Filter::Linear || desc.mipFilter != rhi::Filter::Linear))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create a sampler: maxAnisotropy above 1 needs both filters to be Linear");
			return {};
		}

		// Written this way, what is not a number is refused too: never equal to itself, it would make a new
		// sampler at each call.
		if (!(desc.mipBias >= -rhi::kMaxMipBias && desc.mipBias <= rhi::kMaxMipBias))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create a sampler: its mipBias is {}, it must be from {} to {}", desc.mipBias, -rhi::kMaxMipBias, rhi::kMaxMipBias);
			return {};
		}

		// A few samplers at most: looking at each one is fast enough.
		for (const rhi::SamplerHandle handle : _samplerHandles)
		{
			if (_samplers.get(handle)->desc == desc)
				return handle;
		}

		Sampler sampler;
		sampler.desc = desc;
		sampler.native.Filter = toD3D12Filter(desc);
		sampler.native.AddressU = toD3D12(desc.addressU);
		sampler.native.AddressV = toD3D12(desc.addressV);
		sampler.native.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;	// for volumes only
		sampler.native.MipLODBias = desc.mipBias;
		sampler.native.MaxAnisotropy = desc.maxAnisotropy;
		sampler.native.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;	// not a comparison sampler
		sampler.native.MinLOD = 0.0f;
		sampler.native.MaxLOD = D3D12_FLOAT32_MAX;	// every level the texture has

		const rhi::SamplerHandle handle = _samplers.add(sampler);
		_samplerHandles.push_back(handle);
		return handle;
	}

	const rhi::SamplerDesc* Device::samplerDesc(rhi::SamplerHandle handle) const
	{
		const Sampler* found = _samplers.get(handle);
		return found != nullptr ? &found->desc : nullptr;
	}

	Sampler* Device::sampler(rhi::SamplerHandle handle)
	{
		return _samplers.get(handle);
	}

	rhi::ReadbackHandle Device::addReadback(Readback readback)
	{
		return _readbacks.add(std::move(readback));
	}

	std::optional<rhi::ReadbackData> Device::takeReadback(rhi::ReadbackHandle handle)
	{
		Readback* readback = _readbacks.get(handle);
		if (readback == nullptr || readback->destroyed)
		{
			LATTICE_LOG_ERROR(Renderer, "Take of a null, destroyed or already taken readback (slot {}, generation {})", handle.index, handle.generation);
			return std::nullopt;
		}

		// Not submitted yet, or the GPU has not reached it: not an error, the caller asks again.
		if (readback->fenceValue == 0 || completedFrame() < readback->fenceValue)
			return std::nullopt;

		// Unknown: the bytes of a buffer, in one row.
		const std::size_t pixelSize = readback->format == rhi::Format::Unknown ? 1 : rhi::bytesPerPixel(readback->format);
		const std::size_t rowSize = readback->width * pixelSize;
		const D3D12_RANGE readRange{ 0, static_cast<std::size_t>(readback->rowPitch) * (readback->height - 1) + rowSize };
		void* mapped = nullptr;
		const HRESULT hr = readback->resource->Map(0, &readRange, &mapped);
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not map a readback buffer (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			_readbacks.remove(handle);
			return std::nullopt;
		}

		rhi::ReadbackData data;
		data.format = readback->format;
		data.width = readback->width;
		data.height = readback->height;
		data.pixels.resize(rowSize * readback->height);

		// Row by row: the ones of the buffer are padded, the ones of data are not.
		const std::byte* source = static_cast<const std::byte*>(mapped);
		for (std::uint32_t y = 0; y < readback->height; ++y)
			std::memcpy(data.pixels.data() + y * rowSize, source + static_cast<std::size_t>(y) * readback->rowPitch, rowSize);

		const D3D12_RANGE nothingWritten{ 0, 0 };
		readback->resource->Unmap(0, &nothingWritten);

		// The GPU is done with it: no need to wait to release it.
		_readbacks.remove(handle);
		return data;
	}

	void Device::destroy(rhi::ReadbackHandle handle)
	{
		Readback* readback = _readbacks.get(handle);
		if (readback == nullptr || readback->destroyed)
			return;

		// Same as for buffers: the GPU may still be writing it.
		readback->destroyed = true;
		_pendingReadbacks.push_back({ handle, _fenceValue + 1 });
	}

	std::uint32_t Device::slotTier(std::uint32_t slotsUsed) noexcept
	{
		return slotsUsed == 0 ? 0 : std::bit_ceil(slotsUsed);	// the next power of two
	}

	ID3D12RootSignature* Device::rootSignature(const RootSignatureKey& key)
	{
		Microsoft::WRL::ComPtr<ID3D12RootSignature>& cached = _rootSignatures[key];
		if (cached)
			return cached.Get();

		// Parameter i is a root CBV at register bi: setConstants(i, ...) fills it before a draw.
		std::array<D3D12_ROOT_PARAMETER, rhi::kMaxConstantBufferSlots + 3> parameters{};
		std::uint32_t count = 0;
		for (; count < key.constants; ++count)
		{
			parameters[count].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
			parameters[count].Descriptor.ShaderRegister = count;
			parameters[count].Descriptor.RegisterSpace = 0;
			parameters[count].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
		}

		// Then a table from t0, one from s0 and one from u0, in the order PipelineBindings expects. D3D12
		// does not mix samplers with the others.
		std::array<D3D12_DESCRIPTOR_RANGE, 3> ranges{};
		ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
		ranges[0].NumDescriptors = key.textures;
		ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
		ranges[1].NumDescriptors = key.samplers;
		ranges[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
		ranges[2].NumDescriptors = key.storage;
		for (const D3D12_DESCRIPTOR_RANGE& range : ranges)
		{
			if (range.NumDescriptors == 0)
				continue;
			parameters[count].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			parameters[count].DescriptorTable.NumDescriptorRanges = 1;
			parameters[count].DescriptorTable.pDescriptorRanges = &range;
			parameters[count].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
			++count;
		}

		D3D12_ROOT_SIGNATURE_DESC rootDesc{};
		rootDesc.NumParameters = count;
		rootDesc.pParameters = count > 0 ? parameters.data() : nullptr;
		// A dispatch has no vertices.
		rootDesc.Flags = key.isCompute ? D3D12_ROOT_SIGNATURE_FLAG_NONE : D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

		Microsoft::WRL::ComPtr<ID3DBlob> blob;
		Microsoft::WRL::ComPtr<ID3DBlob> errors;
		HRESULT hr = D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors);
		if (FAILED(hr))
		{
			// errors holds D3D12's explanation, as text, when it has one.
			const std::string_view reason = errors ? std::string_view(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize()) : std::string_view{};
			LATTICE_LOG_ERROR(Renderer, "Could not serialize the root signature of {} constant buffers, {} textures, {} samplers and {} storage slots (HRESULT 0x{:08X}) {}", key.constants, key.textures, key.samplers, key.storage, static_cast<unsigned long>(hr), reason);
			return nullptr;
		}

		hr = _device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&cached));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the root signature of {} constant buffers, {} textures, {} samplers and {} storage slots (HRESULT 0x{:08X})", key.constants, key.textures, key.samplers, key.storage, static_cast<unsigned long>(hr));
			return nullptr;
		}

		const std::wstring name = std::wstring(key.isCompute ? L"Lattice compute" : L"Lattice") + L" root signature, " + std::to_wstring(key.constants) + L" CBVs, " + std::to_wstring(key.textures) + L" textures, " + std::to_wstring(key.samplers) + L" samplers, " + std::to_wstring(key.storage) + L" UAVs";
		cached->SetName(name.c_str());
		return cached.Get();
	}

	void Device::destroy(rhi::PipelineHandle pipeline)
	{
		// Same as for buffers: released once the GPU reaches the next signal.
		if (!pipeline.isNull())
			_pendingPipelines.push_back({ pipeline, _fenceValue + 1 });
	}

	Pipeline* Device::pipeline(rhi::PipelineHandle handle)
	{
		return _pipelines.get(handle);
	}

	rhi::ComputePipelineHandle Device::createComputePipeline(const rhi::ComputePipelineDesc& desc)
	{
		if (!desc.computeShader || desc.computeShader->stage != rhi::ShaderStage::Compute)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create compute pipeline \"{}\": it needs a compute shader", desc.name);
			return {};
		}

		ComputePipeline pipeline;
		const std::array shaders{ desc.computeShader };
		if (!createBindings(shaders, desc.name, pipeline))
			return {};

		D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc{};
		psoDesc.pRootSignature = pipeline.rootSignature.Get();
		psoDesc.CS = { desc.computeShader->code.data(), desc.computeShader->code.size() };

		const HRESULT hr = _device->CreateComputePipelineState(&psoDesc, IID_PPV_ARGS(&pipeline.pipelineState));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the pipeline state of compute pipeline \"{}\" (HRESULT 0x{:08X}); the D3D12 debug output tells why", desc.name, static_cast<unsigned long>(hr));
			return {};
		}

		if (!desc.name.empty())
			pipeline.pipelineState->SetName(toWide(desc.name).c_str());
		return _computePipelines.add(std::move(pipeline));
	}

	void Device::destroy(rhi::ComputePipelineHandle pipeline)
	{
		// Same as for buffers: released once the GPU reaches the next signal.
		if (!pipeline.isNull())
			_pendingComputePipelines.push_back({ pipeline, _fenceValue + 1 });
	}

	ComputePipeline* Device::computePipeline(rhi::ComputePipelineHandle handle)
	{
		return _computePipelines.get(handle);
	}
}

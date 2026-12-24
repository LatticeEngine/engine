#include "D3D12/Device.h"

#include <algorithm>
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
		return true;
	}

	bool Device::createQueue() 
	{
		D3D12_COMMAND_QUEUE_DESC desc{};
		desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;

		const HRESULT hr = _device->CreateCommandQueue(&desc, IID_PPV_ARGS(&_queue));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the D3D12 graphics queue (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return false;
		}

		_queue->SetName(L"Lattice graphics queue");
		return true;
	}

	bool Device::createFence()
	{
		const HRESULT hr = _device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&_fence));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the D3D12 fence (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return false;
		}

		_fence->SetName(L"Lattice fence");
		_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		if (!_fenceEvent)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the fence event (Windows error {})", GetLastError());
			return false;
		}

		return true;
	}

	bool Device::createDsvHeap()
	{
		D3D12_DESCRIPTOR_HEAP_DESC desc{};
		desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
		desc.NumDescriptors = kMaxDepthTargets;

		const HRESULT hr = _device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&_dsvHeap));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the depth-stencil view heap (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return false;
		}

		// The size of a view depends on the GPU. Every place of the heap starts free.
		const UINT dsvSize = _device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
		D3D12_CPU_DESCRIPTOR_HANDLE dsv = _dsvHeap->GetCPUDescriptorHandleForHeapStart();
		for (std::uint32_t i = 0; i < kMaxDepthTargets; ++i)
		{
			_freeDsvs.push_back(dsv);
			dsv.ptr += dsvSize;
		}
		return true;
	}

	void Device::waitIdle()
	{
		if (!_queue || !_fence || !_fenceEvent)
			return;

		++_fenceValue;
		const HRESULT hr = _queue->Signal(_fence.Get(), _fenceValue);
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not signal the fence, the GPU is not waited for (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return;
		}

		waitForFence(_fenceValue);
		releaseCompleted();	// the GPU is idle: everything pending goes
	}

	void Device::waitForFence(std::uint64_t value)
	{
		if (_fence->GetCompletedValue() < value)
		{
			// If the event cannot be armed, it never fires: waiting on it would block forever.
			const HRESULT waited = _fence->SetEventOnCompletion(value, _fenceEvent);
			if (FAILED(waited))
			{
				LATTICE_LOG_ERROR(Renderer, "Could not wait for the fence, the GPU is not waited for (HRESULT 0x{:08X})", static_cast<unsigned long>(waited));
				return;
			}
			WaitForSingleObject(_fenceEvent, INFINITE);
		}
	}

	Device::~Device()
	{
		waitIdle();
		if (_fenceEvent)
			CloseHandle(_fenceEvent);
	}

	std::unique_ptr<Device> Device::create()
	{
		// Not std::make_unique: it cannot reach the private constructor.
		std::unique_ptr<Device> device(new Device());

		// The steps in order. The first failure stops everything: the half-built device is
		// destroyed with the unique_ptr, and the destructor copes with missing members.
		if (!device->enableDebugLayer() || !device->pickAdapter() || !device->createDevice() || !device->createQueue() || !device->createFence() || !device->createDsvHeap())
		{
			return nullptr;
		}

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
		return SwapChain::create(*this, *_factory.Get(), *_queue.Get(), static_cast<HWND>(window.nativeHandle().hwnd), window.width(), window.height());
	}

	rhi::TextureHandle Device::addTexture(Texture texture)
	{
		return _textures.add(std::move(texture));
	}

	void Device::removeTexture(rhi::TextureHandle handle)
	{
		// Its view goes back to the free ones. An image of the swap chain has none.
		const Texture* removed = texture(handle);
		if (removed != nullptr && removed->dsv.ptr != 0)
			_freeDsvs.push_back(removed->dsv);

		_textures.remove(handle);
	}

	Texture* Device::texture(rhi::TextureHandle handle)
	{
		return _textures.get(handle);
	}

	ID3D12Device& Device::nativeDevice() const noexcept
	{
		return *_device.Get();
	}

	std::unique_ptr<rhi::CommandList> Device::createCommandList()
	{
		return CommandList::create(*this);
	}

	void Device::beginFrame()
	{
		// 0 the first time round: the fence starts at 0, nothing to wait for.
		waitForFence(_frameFenceValues[_frameIndex]);
		releaseCompleted();
	}

	void Device::submit(rhi::CommandList& list)
	{
		// This device created list: it is a d3d12::CommandList.
		ID3D12CommandList* lists[] = { &static_cast<CommandList&>(list).native() };
		_queue->ExecuteCommandLists(1, lists);
	}

	void Device::endFrame()
	{
		++_fenceValue;
		const HRESULT hr = _queue->Signal(_fence.Get(), _fenceValue);
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not signal the end of the frame (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
		}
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

		if (desc.size > UINT32_MAX)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create buffer \"{}\": {} bytes, more than the 4 GB a buffer view can address", desc.name, desc.size);
			return {};
		}

		D3D12_HEAP_PROPERTIES heap{};
		heap.Type = D3D12_HEAP_TYPE_UPLOAD;

		D3D12_RESOURCE_DESC resourceDesc{};
		resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		resourceDesc.Width = desc.size;
		resourceDesc.Height = 1;
		resourceDesc.DepthOrArraySize = 1;
		resourceDesc.MipLevels = 1;
		resourceDesc.Format = DXGI_FORMAT_UNKNOWN;
		resourceDesc.SampleDesc.Count = 1;
		resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

		Buffer buffer;
		const HRESULT hr = _device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buffer.resource));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create buffer \"{}\" of {} bytes (HRESULT 0x{:08X})", desc.name, desc.size, static_cast<unsigned long>(hr));
			return {};
		}
		
		// Upload heap: the CPU can write the buffer directly. readRange {0, 0}: it reads nothing back.
		if (desc.initialData)
		{
			D3D12_RANGE readRange{ 0, 0 };
			void* mapped = nullptr;
			const HRESULT mapResult = buffer.resource->Map(0, &readRange, &mapped);
			if (FAILED(mapResult))
			{
				LATTICE_LOG_ERROR(Renderer, "Could not map buffer \"{}\" to copy its data (HRESULT 0x{:08X})", desc.name, static_cast<unsigned long>(mapResult));
				return {};
			}
			std::memcpy(mapped, desc.initialData, desc.size);
			buffer.resource->Unmap(0, nullptr);
		}

		if (!desc.name.empty())
			buffer.resource->SetName(toWide(desc.name).c_str());

		buffer.size = static_cast<std::uint32_t>(desc.size);
		buffer.stride = desc.stride;
		buffer.usage = desc.usage;
		return _buffers.add(std::move(buffer));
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
		const std::uint64_t completed = _fence->GetCompletedValue();
		releaseCompleted(_pendingBuffers, _buffers, completed);
		releaseCompleted(_pendingPipelines, _pipelines, completed);
		_constants->releaseCompleted(completed);
		// Not the template: removeTexture() also frees the view.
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

	rhi::PipelineHandle Device::createPipeline(const rhi::PipelineDesc& desc)
	{
		if (!desc.pixelShader || !desc.vertexShader)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": it needs a vertex shader and a pixel shader", desc.name);
			return {};
		}

		if (desc.pixelShader->stage != rhi::ShaderStage::Pixel || desc.vertexShader->stage != rhi::ShaderStage::Vertex)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": a shader is not of its stage (vertexShader must be a vertex shader, pixelShader a pixel shader)", desc.name);
			return {};
		}

		if (desc.renderTargetFormat == rhi::Format::Unknown)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": renderTargetFormat is Unknown (SwapChain::format() for the back buffer)", desc.name);
			return {};
		}

		const bool hasDepth = desc.depthFormat != rhi::Format::Unknown;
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
		pipeline.depthFormat = desc.depthFormat;

		// The constant buffers of both shaders, slot by slot: a slot both read must have one size.
		std::uint32_t slotsUsed = 0;	// highest slot + 1
		for (const rhi::ShaderBytecode* shader : { desc.vertexShader, desc.pixelShader })
		{
			const char* stageName = shader == desc.vertexShader ? "vertex" : "pixel";
			for (const rhi::ShaderBinding& binding : shader->bindings)
			{
				if (binding.slot >= rhi::kMaxConstantBufferSlots)
				{
					LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": its {} shader reads slot b{}, the last slot is b{}", desc.name, stageName, binding.slot, rhi::kMaxConstantBufferSlots - 1);
					return {};
				}
				std::uint32_t& size = pipeline.constantSizes[binding.slot];
				if (size != 0 && size != binding.size)
				{
					LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": slot b{} is read as {} bytes by the vertex shader and {} bytes by the pixel shader", desc.name, binding.slot, size, binding.size);
					return {};
				}
				size = binding.size;
				slotsUsed = std::max(slotsUsed, binding.slot + 1u);
			}
		}

		pipeline.constantSlots = constantTier(slotsUsed);
		pipeline.rootSignature = rootSignature(pipeline.constantSlots);
		if (!pipeline.rootSignature)
			return {};

		std::vector<std::string> semantics;
		semantics.reserve(desc.vertexAttributes.size());
		std::vector<D3D12_INPUT_ELEMENT_DESC> elements;
		elements.reserve(desc.vertexAttributes.size());

		for (const rhi::VertexAttribute& attribute : desc.vertexAttributes) 
		{
			semantics.emplace_back(attribute.semantic);
			D3D12_INPUT_ELEMENT_DESC element{};
			element.SemanticName = semantics.back().c_str();
			element.Format = toDxgi(attribute.format);
			element.AlignedByteOffset = attribute.offset;
			element.InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
			elements.push_back(element);
		}

		D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
		psoDesc.pRootSignature = pipeline.rootSignature.Get();
		psoDesc.VS = { desc.vertexShader->code.data(), desc.vertexShader->code.size() };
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
			// Reversed-Z: the greater depth is the closer one (ADR-0019, section 4).
			psoDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_GREATER;
			psoDesc.DSVFormat = toDxgi(desc.depthFormat);
		}

		psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
		psoDesc.SampleMask = UINT_MAX;
		psoDesc.NumRenderTargets = 1;
		psoDesc.RTVFormats[0] = toDxgi(desc.renderTargetFormat);
		psoDesc.SampleDesc.Count = 1;

		const HRESULT hr = _device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&pipeline.pipelineState));
		if (FAILED(hr)) {
			// The debug layer writes the exact reason to the debug output (an input layout semantic
			// the vertex shader does not read, a shader of the wrong model...).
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
		if (desc.format != rhi::Format::D32Float)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the format of a depth target must be D32Float", desc.name);
			return {};
		}

		if (desc.width == 0 || desc.height == 0 || desc.width > rhi::kMaxTextureSize || desc.height > rhi::kMaxTextureSize)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": its size is {}x{}, each side must be from 1 to {}", desc.name, desc.width, desc.height, rhi::kMaxTextureSize);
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
		resourceDesc.Format = toDxgi(desc.format);
		resourceDesc.SampleDesc.Count = 1;
		resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
		resourceDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

		// The value clears will use, known in advance: faster clears. 0 is the farthest depth with
		// reversed-Z (ADR-0019, section 4).
		D3D12_CLEAR_VALUE clearValue{};
		clearValue.Format = resourceDesc.Format;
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

		texture.dsv = _freeDsvs.back();
		_freeDsvs.pop_back();
		_device->CreateDepthStencilView(texture.resource.Get(), nullptr, texture.dsv);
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

	std::uint32_t Device::constantTier(std::uint32_t slotsUsed) noexcept
	{
		if (slotsUsed <= 2)
			return slotsUsed;	// 0, 1, 2
		if (slotsUsed <= 4)
			return 4;
		return rhi::kMaxConstantBufferSlots;	// 8
	}

	ID3D12RootSignature* Device::rootSignature(std::uint32_t tier)
	{
		Microsoft::WRL::ComPtr<ID3D12RootSignature>& cached = _rootSignatures[tier];
		if (cached)
			return cached.Get();

		// Parameter i is a root CBV at register bi: setConstants(i, ...) fills it before a draw.
		std::array<D3D12_ROOT_PARAMETER, rhi::kMaxConstantBufferSlots> parameters{};
		for (std::uint32_t i = 0; i < tier; ++i)
		{
			parameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
			parameters[i].Descriptor.ShaderRegister = i;
			parameters[i].Descriptor.RegisterSpace = 0;
			parameters[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
		}

		D3D12_ROOT_SIGNATURE_DESC rootDesc{};
		rootDesc.NumParameters = tier;
		rootDesc.pParameters = tier > 0 ? parameters.data() : nullptr;
		rootDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

		Microsoft::WRL::ComPtr<ID3DBlob> blob;
		Microsoft::WRL::ComPtr<ID3DBlob> errors;
		HRESULT hr = D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors);
		if (FAILED(hr))
		{
			// errors holds D3D12's explanation, as text, when it has one.
			const std::string_view reason = errors ? std::string_view(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize()) : std::string_view{};
			LATTICE_LOG_ERROR(Renderer, "Could not serialize the root signature of {} constant buffers (HRESULT 0x{:08X}) {}", tier, static_cast<unsigned long>(hr), reason);
			return nullptr;
		}

		hr = _device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&cached));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the root signature of {} constant buffers (HRESULT 0x{:08X})", tier, static_cast<unsigned long>(hr));
			return nullptr;
		}

		const std::wstring name = L"Lattice root signature, " + std::to_wstring(tier) + L" CBVs";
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
}

#include "Renderer/ShadowPool.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <optional>

#include "LatticeAssert.h"
#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"
#include "Renderer/FillBuffer.h"
#include "Renderer/Material.h"
#include "Renderer/Mesh.h"
#include "Renderer/ShadowPages.h"
#include "Renderer/SurfaceConstants.h"

namespace lattice::renderer {
	namespace {
		constexpr std::uint32_t kMinSide = 1024;
		constexpr std::uint32_t kFirstCount = 2;	// the counts of the blocks come after two others

		rhi::BufferHandle createStorage(rhi::Device& device, std::uint32_t count, std::uint32_t stride, const char* name)
		{
			rhi::BufferDesc desc;
			desc.usage = rhi::BufferUsage::Storage;
			desc.size = std::uint64_t{ count } * stride;
			desc.stride = stride;
			desc.name = name;
			return device.createBuffer(desc);
		}
	}

	rhi::PipelineHandle createShadowPipeline(rhi::Device& device, const rhi::ShaderBytecode& vertex, const rhi::ShaderBytecode* pixel, std::string_view name)
	{
		constexpr std::array<rhi::VertexAttribute, 7> kLayout{ {
			{ .location = 0, .format = rhi::Format::RGB32Float, .offset = offsetof(Vertex, position) },
			{ .location = 1, .format = rhi::Format::RGBA32Float, .offset = offsetof(ShadowInstance, toX), .perInstance = true },
			{ .location = 2, .format = rhi::Format::RGBA32Float, .offset = offsetof(ShadowInstance, toY), .perInstance = true },
			{ .location = 3, .format = rhi::Format::RGBA32Float, .offset = offsetof(ShadowInstance, toZ), .perInstance = true },
			{ .location = 4, .format = rhi::Format::RGBA32Float, .offset = offsetof(ShadowInstance, toW), .perInstance = true },
			{ .location = 5, .format = rhi::Format::R32Uint, .offset = offsetof(ShadowInstance, place), .perInstance = true },
			{ .location = 6, .format = rhi::Format::RG32Float, .offset = offsetof(Vertex, uv) },	// last: only a pixel shader needs it
		} };
		rhi::PipelineDesc desc;
		desc.vertexShader = &vertex;
		desc.pixelShader = pixel;
		desc.vertexAttributes = std::span(kLayout).first(pixel != nullptr ? kLayout.size() : kLayout.size() - 1);
		desc.vertexStride = sizeof(Vertex);
		desc.instanceStride = sizeof(ShadowInstance);
		desc.depthFormat = rhi::Format::D32Float;
		desc.cullMode = rhi::CullMode::None;	// a floor hides the light from below as well
		desc.name = name;
		return device.createPipeline(desc);
	}

	std::unique_ptr<ShadowPool> ShadowPool::create(rhi::Device& device)
	{
		const std::optional<rhi::ShaderBytecode> choose = rhi::loadShader(device.backend(), "LatticeShadowChoose", rhi::ShaderStage::Compute);
		const std::optional<rhi::ShaderBytecode> vertex = rhi::loadShader(device.backend(), "LatticeShadow", rhi::ShaderStage::Vertex);
		const std::optional<rhi::ShaderBytecode> clear = rhi::loadShader(device.backend(), "LatticeShadowClear", rhi::ShaderStage::Vertex);
		if (!choose || !vertex || !clear)
			return nullptr;

		// Not std::make_unique: it cannot reach the private constructor.
		std::unique_ptr<ShadowPool> pool(new ShadowPool(device));
		pool->_instances = createStorage(device, kMaxInstances, sizeof(ShadowInstance), "Shadow instances");
		pool->_arguments = createStorage(device, kMaxInstances, sizeof(rhi::DrawIndexedArguments), "Shadow draws");

		rhi::ComputePipelineDesc compute;
		compute.computeShader = &*choose;
		compute.name = "Shadow choice";
		pool->_choose = device.createComputePipeline(compute);

		pool->_pipeline = createShadowPipeline(device, *vertex, nullptr, "Shadows");

		rhi::PipelineDesc clearDesc;
		clearDesc.vertexShader = &*clear;
		clearDesc.depthFormat = rhi::Format::D32Float;
		clearDesc.depthCompare = rhi::DepthCompare::Always;
		clearDesc.cullMode = rhi::CullMode::None;
		clearDesc.name = "Shadow clear";
		pool->_clear = device.createPipeline(clearDesc);

		if (pool->_clear.isNull() || pool->_instances.isNull() || pool->_arguments.isNull() || pool->_choose.isNull() || pool->_pipeline.isNull())
			return nullptr;
		return pool;
	}

	ShadowPool::~ShadowPool()
	{
		_device.destroy(_texture);
		_device.destroy(_objects.buffer);
		_device.destroy(_counts.buffer);
		_device.destroy(_instances);
		_device.destroy(_arguments);
		_device.destroy(_choose);
		_device.destroy(_clear);
		_device.destroy(_pipeline);
		for (const rhi::ReadbackHandle readback : _lost)
			_device.destroy(readback);
	}

	std::uint32_t ShadowPool::resize(std::uint32_t side)
	{
		if (side == _askedSide)
			return _side;
		_askedSide = side;
		_side = 0;
		_device.destroy(_texture);	// once no frame uses it. A null handle is ignored
		_texture = {};
		for (std::uint32_t tried = side; tried >= kMinSide && _side == 0; tried /= 2) {
			rhi::TextureDesc desc;
			desc.usage = rhi::TextureUsage::DepthTarget;
			desc.format = rhi::Format::D32Float;
			desc.width = tried;
			desc.height = tried;
			desc.name = "Shadow pool";
			_texture = _device.createTexture(desc);
			if (!_texture.isNull())
			{
				_side = tried;
				_isNew = true;
			}
		}
		if (_side != 0 && _side != side)
			LATTICE_LOG_WARN(Renderer, "No memory for a shadow pool of {0} x {0}: it has {1} x {1} texels", side, _side);
		return _side;
	}

	bool ShadowPool::reserve(List& list, std::uint32_t count, std::uint32_t stride, const char* name)
	{
		if (count <= list.capacity)
			return true;
		const std::uint32_t capacity = std::max({ count, list.capacity * 2, 256u });
		const rhi::BufferHandle larger = createStorage(_device, capacity, stride, name);
		if (larger.isNull())
			return false;
		_device.destroy(list.buffer);
		list = { larger, capacity };
		return true;
	}

	void ShadowPool::draw(rhi::CommandList& commandList, const ShadowPages& pages, const FrameConstants& frame, std::span<ShadowObjectConstants> objects, std::span<const ShadowBlock> blocks)
	{
		LATTICE_ASSERT(!_texture.isNull(), Renderer, "ShadowPool: draw() before resize()");
		const ShadowDrawConstants constants{ .poolPages = _side / kShadowPageSize, .frame = pages.frame() };
		const auto drawIntoPool = [&](rhi::PipelineHandle pipeline) {
			commandList.setRenderTarget({}, _texture);
			commandList.setViewport({ 0.0f, 0.0f, static_cast<float>(_side), static_cast<float>(_side) });
			commandList.setScissor({ 0, 0, _side, _side });
			commandList.setPipeline(pipeline);
			commandList.setConstants(0, constants);
		};

		// 1. Only the pages to draw are cleared: two triangles for each, and nothing for the others.
		if (_isNew)
			commandList.clearDepth(_texture);
		_isNew = false;
		drawIntoPool(_clear);
		commandList.setBuffer(0, pages.places());
		commandList.draw(6 * constants.poolPages * constants.poolPages);

		const std::uint32_t objectCount = static_cast<std::uint32_t>(objects.size());
		const std::uint32_t countCount = kFirstCount + static_cast<std::uint32_t>(blocks.size());
		const bool canDraw = objectCount > 0 && reserve(_objects, objectCount, sizeof(ShadowObjectConstants), "Shadow objects")
			&& reserve(_counts, countCount, sizeof(std::uint32_t), "Shadow counts");
		if (!canDraw) {
			_isIncomplete = objectCount > 0;
			commandList.barrier(_texture, rhi::ResourceState::DepthWrite, rhi::ResourceState::ShaderRead);
			return;
		}

		// Each block has a part of the list of draws, as large as its part of the objects: one draw per object and per map
		// if there is room. Some drivers go through all the draws there could be: no more than needed.
		const std::uint64_t maxDraws = std::min<std::uint64_t>(kMaxInstances, std::uint64_t{ objectCount } * pages.mapCount());
		std::vector<std::uint32_t> firstDraws(blocks.size() + 1, 0u);
		std::uint64_t before = 0;
		for (std::size_t i = 0; i < blocks.size(); ++i) {
			before += blocks[i].objectCount;
			firstDraws[i + 1] = static_cast<std::uint32_t>(before * maxDraws / objectCount);
		}
		for (ShadowObjectConstants& object : objects) {
			object.firstDraw = firstDraws[object.block];
			object.maxDraws = firstDraws[object.block + 1] - object.firstDraw;
		}
		_zeros.assign(countCount, 0u);
		fillBuffer(commandList, _objects.buffer, objects.data(), static_cast<std::uint32_t>(objects.size_bytes()));
		fillBuffer(commandList, _counts.buffer, _zeros.data(), countCount * static_cast<std::uint32_t>(sizeof(std::uint32_t)), rhi::ResourceState::ShaderWrite);
		commandList.barrier(_instances, rhi::ResourceState::ShaderRead, rhi::ResourceState::ShaderWrite);
		commandList.barrier(_arguments, rhi::ResourceState::ShaderRead, rhi::ResourceState::ShaderWrite);

		// 2. The pages each object touches, in each map.
		ShadowChooseConstants choose;
		choose.objectCount = objectCount;
		choose.mapCount = pages.mapCount();
		choose.maxInstances = kMaxInstances;
		commandList.setComputePipeline(_choose);
		commandList.setConstants(0, choose);
		commandList.setBuffer(0, _objects.buffer);
		commandList.setBuffer(1, pages.maps());
		commandList.setBuffer(2, pages.table());
		commandList.setStorageBuffer(0, _instances);
		commandList.setStorageBuffer(1, _arguments);
		commandList.setStorageBuffer(2, _counts.buffer);
		commandList.dispatch((objectCount + 7) / 8, (choose.mapCount + 7) / 8);	// groups of 8 objects and 8 maps
		commandList.barrier(_instances, rhi::ResourceState::ShaderWrite, rhi::ResourceState::ShaderRead);
		commandList.barrier(_arguments, rhi::ResourceState::ShaderWrite, rhi::ResourceState::IndirectArgument);
		commandList.barrier(_counts.buffer, rhi::ResourceState::ShaderWrite, rhi::ResourceState::IndirectArgument);

		// 3. All of them, in the pool.
		drawIntoPool(_pipeline);
		commandList.setInstanceBuffer(_instances);
		const auto drawBlock = [&](std::size_t i) {
			commandList.setVertexBuffer(blocks[i].vertices);
			commandList.setIndexBuffer(blocks[i].indices);
			commandList.drawIndexedIndirect(_arguments, firstDraws[i] * static_cast<std::uint32_t>(sizeof(rhi::DrawIndexedArguments)), firstDraws[i + 1] - firstDraws[i],
				_counts.buffer, (kFirstCount + static_cast<std::uint32_t>(i)) * static_cast<std::uint32_t>(sizeof(std::uint32_t)));
		};
		for (std::size_t i = 0; i < blocks.size(); ++i)
			if (blocks[i].mask == nullptr)
				drawBlock(i);

		// Those with holes come last: what the others hide costs less.
		rhi::PipelineHandle pipeline;
		for (std::size_t i = 0; i < blocks.size(); ++i) {
			const Material* mask = blocks[i].mask;
			if (mask == nullptr)
				continue;
			if (pipeline.isNull()) {
				commandList.setConstants(kFrameSlot, frame);
				commandList.setConstants(2, constants);	// as in LatticeShadowMask.vs.hlsl
			}
			if (mask->shadowPipeline() != pipeline) {
				pipeline = mask->shadowPipeline();
				commandList.setPipeline(pipeline);
			}
			ObjectConstants object;	// a draw has many objects: only the cutoff is known
			object.alphaCutoff = mask->alphaCutoff();
			commandList.setConstants(kObjectSlot, object);
			mask->bind(commandList);
			drawBlock(i);
		}
		commandList.barrier(_texture, rhi::ResourceState::DepthWrite, rhi::ResourceState::ShaderRead);
		commandList.barrier(_arguments, rhi::ResourceState::IndirectArgument, rhi::ResourceState::ShaderRead);

		// 4. Whether there was room for all, which the CPU reads a few frames later.
		commandList.barrier(_counts.buffer, rhi::ResourceState::IndirectArgument, rhi::ResourceState::CopySource);
		if (_lost.size() > rhi::kFramesInFlight + 1) {	// lists that were never submitted
			_device.destroy(_lost.front());
			_lost.erase(_lost.begin());
		}
		const rhi::ReadbackHandle readback = commandList.readBuffer(_counts.buffer, 0, kFirstCount * static_cast<std::uint32_t>(sizeof(std::uint32_t)));
		if (!readback.isNull())
			_lost.push_back(readback);
		commandList.barrier(_counts.buffer, rhi::ResourceState::CopySource, rhi::ResourceState::ShaderRead);
	}

	void ShadowPool::finish(rhi::CommandList& commandList)
	{
		commandList.barrier(_texture, rhi::ResourceState::ShaderRead, rhi::ResourceState::DepthWrite);
	}

	bool ShadowPool::hasLostPages()
	{
		checkLost();
		const bool hasLost = _isNew || _isIncomplete;
		_isIncomplete = false;
		return hasLost;
	}

	void ShadowPool::checkLost()
	{
		std::erase_if(_lost, [this](rhi::ReadbackHandle readback) {
			const std::optional<rhi::ReadbackData> data = _device.takeReadback(readback);
			if (!data)
				return false;	// not there yet
			std::array<std::uint32_t, kFirstCount> counts{};
			std::memcpy(counts.data(), data->pixels.data(), std::min(sizeof(counts), data->pixels.size()));
			_isIncomplete = _isIncomplete || counts[1] > 0;
			if (counts[1] > 0 && !_lostLogged) {
				_lostLogged = true;
				LATTICE_LOG_ERROR(Renderer, "Shadows are missing: {} objects in pages of the shadow maps, only {} can be drawn", counts[0], kMaxInstances);
			}
			return true;
		});
	}
}

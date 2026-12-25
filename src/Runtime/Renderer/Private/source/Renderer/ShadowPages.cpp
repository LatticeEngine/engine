#include "Renderer/ShadowPages.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <string_view>
#include <vector>

#include "LatticeAssert.h"
#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"

namespace lattice::renderer {
	namespace {
		constexpr std::uint32_t kUsageSize = (std::max(kShadowUsedCounter, kShadowCoarserCounter) + 1) * sizeof(std::uint32_t);	// what the CPU reads of the counters
		constexpr std::uint32_t kMaxPlaces = (16384 / kShadowPageSize) * (16384 / kShadowPageSize);	// of the largest pool

		rhi::BufferHandle createStorage(rhi::Device& device, std::uint32_t count, std::uint32_t stride, std::string_view name, const void* data = nullptr)
		{
			rhi::BufferDesc desc;
			desc.usage = rhi::BufferUsage::Storage;
			desc.size = std::uint64_t{ count } * stride;
			desc.stride = stride;
			desc.initialData = data;
			desc.name = name;
			return device.createBuffer(desc);
		}

		rhi::ComputePipelineHandle createPipeline(rhi::Device& device, std::string_view name)
		{
			const std::optional<rhi::ShaderBytecode> shader = rhi::loadShader(device.backend(), name, rhi::ShaderStage::Compute);
			if (!shader)
				return {};
			rhi::ComputePipelineDesc desc;
			desc.computeShader = &*shader;
			desc.name = name;
			return device.createComputePipeline(desc);
		}
	}

	std::unique_ptr<ShadowPages> ShadowPages::create(rhi::Device& device)
	{
		// Not std::make_unique: it cannot reach the private constructor.
		std::unique_ptr<ShadowPages> pages(new ShadowPages(device));
		pages->_maps = createStorage(device, kMaxSunMaps + kMaxLocalMaps, sizeof(ShadowMapConstants), "Shadow maps");
		pages->_lights = createStorage(device, kMaxLocalMaps, sizeof(ShadowLightConstants), "Shadow lights");
		// The shader reads an element before it writes it: it must not find anything there by chance.
		const std::vector<std::uint32_t> empty(kMaxShadowPages + 1, 0u);
		for (rhi::BufferHandle& table : pages->_tables)
			table = createStorage(device, kMaxShadowPages + 1, sizeof(std::uint32_t), "Shadow page table", empty.data());
		const std::vector<ShadowPlace> places(kMaxPlaces);
		pages->_places = createStorage(device, kMaxPlaces, sizeof(ShadowPlace), "Shadow places", places.data());
		pages->_available = createStorage(device, kMaxPlaces, sizeof(std::uint32_t), "Shadow places to take");
		pages->_counters = createStorage(device, kShadowCounters, sizeof(std::uint32_t), "Shadow counters");
		pages->_ask = createPipeline(device, "LatticeShadowAsk");
		pages->_keep = createPipeline(device, "LatticeShadowKeep");
		pages->_coarsen = createPipeline(device, "LatticeShadowCoarsen");
		pages->_forget = createPipeline(device, "LatticeShadowForget");
		pages->_claim = createPipeline(device, "LatticeShadowClaim");
		pages->_sort = createPipeline(device, "LatticeShadowSort");
		pages->_give = createPipeline(device, "LatticeShadowGive");
		for (const rhi::BufferHandle buffer : { pages->_maps, pages->_lights, pages->_tables[0], pages->_tables[1], pages->_places, pages->_available, pages->_counters })
			if (buffer.isNull())
				return nullptr;
		for (const rhi::ComputePipelineHandle pipeline : { pages->_ask, pages->_keep, pages->_coarsen, pages->_forget, pages->_claim, pages->_sort, pages->_give })
			if (pipeline.isNull())
				return nullptr;
		return pages;
	}

	ShadowPages::~ShadowPages()
	{
		_device.destroy(_maps);
		_device.destroy(_lights);
		for (const rhi::BufferHandle table : _tables)
			_device.destroy(table);
		_device.destroy(_places);
		_device.destroy(_available);
		_device.destroy(_counters);
		_device.destroy(_changes);	// a null handle is ignored
		_device.destroy(_ask);
		_device.destroy(_keep);
		_device.destroy(_coarsen);
		_device.destroy(_forget);
		_device.destroy(_claim);
		_device.destroy(_sort);
		_device.destroy(_give);
		for (const rhi::ReadbackHandle readback : _usages)
			_device.destroy(readback);
	}

	void ShadowPages::linkMaps(const ShadowView& view)
	{
		std::vector<bool> isTaken(_previousClipmaps.size(), false);	// two lights never share a page
		std::uint32_t first = 0;
		for (const Clipmap& clipmap : view.clipmaps) {
			const std::span<ShadowMapConstants> maps(_mapConstants.data() + first, clipmap.levelCount);
			for (std::size_t i = 0; i < _previousClipmaps.size(); ++i) {
				const std::uint32_t firstPage = static_cast<std::uint32_t>(i) * _previousClipmaps[i].levelCount * kPagesPerMap;
				if (!isTaken[i] && linkClipmap(clipmap, _previousClipmaps[i], firstPage, maps)) {
					isTaken[i] = true;
					break;
				}
			}
			first += clipmap.levelCount;
		}
		const std::size_t firstBefore = _previousClipmaps.empty() ? 0 : _previousClipmaps.size() * _previousClipmaps.front().levelCount;
		linkLocalMaps(std::span(_mapConstants).subspan(first), std::span(_previousMaps).subspan(firstBefore));
	}

	bool ShadowPages::reserveChanges(std::uint32_t count)
	{
		if (count <= _changeCapacity)
			return true;
		_device.destroy(_changes);	// once no frame uses it
		_changeCapacity = std::max(count, 2 * _changeCapacity);
		_changes = createStorage(_device, _changeCapacity, sizeof(ShadowChange), "Shadow changes");
		if (_changes.isNull())
			_changeCapacity = 0;
		return !_changes.isNull();
	}

	void ShadowPages::update(rhi::CommandList& commandList, const ShadowView& view)
	{
		LATTICE_ASSERT(view.clipmaps.size() <= Light::kMaxDirectional && view.localMaps.size() <= kMaxLocalMaps, Renderer, "ShadowPages: too many maps");
		const std::uint32_t levelCount = view.clipmaps.empty() ? 0 : view.clipmaps.front().levelCount;

		_mapConstants.clear();
		std::uint32_t pageCount = 0;
		for (const Clipmap& clipmap : view.clipmaps) {
			LATTICE_ASSERT(clipmap.levelCount == levelCount, Renderer, "ShadowPages: the clipmaps must have as many levels");
			for (std::uint32_t i = 0; i < levelCount; ++i) {
				ShadowMapConstants& map = _mapConstants.emplace_back(ShadowMapConstants{ clipmap.levels[i].viewProjection, clipmap.levels[i].pageWidth, pageCount, kClipmapPages, 1 });
				map.centerX = clipmap.levels[i].centerX;
				map.centerY = clipmap.levels[i].centerY;
				pageCount += kPagesPerMap;
			}
		}
		const std::uint32_t firstLocalMap = static_cast<std::uint32_t>(_mapConstants.size());
		for (const LocalShadowMap& map : view.localMaps) {
			_mapConstants.push_back({ map.viewProjection, map.width / static_cast<float>(kLocalMapPages), pageCount, kLocalMapPages, kLocalMapLevels });
			pageCount += kPagesPerLocalMap;
		}
		_mapCount = static_cast<std::uint32_t>(_mapConstants.size());
		_lightConstants.assign(view.lights.begin(), view.lights.end());
		for (ShadowLightConstants& light : _lightConstants)
			light.firstMap += firstLocalMap;

		const std::uint32_t changeCount = static_cast<std::uint32_t>(view.changes.size());
		if (view.keepsPages && reserveChanges(changeCount))
			linkMaps(view);
		_previousClipmaps.assign(view.clipmaps.begin(), view.clipmaps.end());
		_previousMaps = _mapConstants;
		const rhi::BufferHandle previousTable = _tables[_current];
		_current = 1 - _current;
		const rhi::BufferHandle table = _tables[_current];
		++_frame;

		constexpr std::array<std::uint32_t, kShadowCounters> kZeros{};
		commandList.updateBuffer(_maps, 0, _mapConstants.data(), _mapCount * static_cast<std::uint32_t>(sizeof(ShadowMapConstants)));
		if (!_lightConstants.empty())
			commandList.updateBuffer(_lights, 0, _lightConstants.data(), static_cast<std::uint32_t>(_lightConstants.size() * sizeof(ShadowLightConstants)));
		commandList.updateBuffer(_counters, 0, kZeros.data(), sizeof(kZeros));

		// 1. Each pixel asks for its pages.
		ShadowAskConstants ask;
		ask.clipToWorld = view.viewProjection.inverse();
		ask.eye = view.eye;
		ask.distance = view.distance;
		ask.width = view.width;
		ask.height = view.height;
		ask.pixelSize = view.pixelSize;
		ask.clipmapCount = static_cast<std::uint32_t>(view.clipmaps.size());
		ask.levelCount = levelCount;
		for (std::size_t i = 0; i < view.clipmaps.size(); ++i)
			ask.sourceSizes[i] = view.clipmaps[i].sourceSize;
		ask.lightCount = static_cast<std::uint32_t>(_lightConstants.size());
		commandList.setComputePipeline(_ask);
		commandList.setConstants(0, ask);
		commandList.setTexture(0, view.depth);
		commandList.setBuffer(1, _maps);
		commandList.setBuffer(2, _lights);
		commandList.setStorageBuffer(0, table);
		commandList.dispatch((view.width + 7) / 8, (view.height + 7) / 8);	// groups of 8 x 8 pixels
		const auto isWritten = [&](rhi::BufferHandle buffer) { commandList.barrier(buffer, rhi::ResourceState::ShaderWrite, rhi::ResourceState::ShaderWrite); };
		isWritten(table);

		ShadowGiveConstants give;
		give.pageCount = pageCount;
		give.poolPages = view.poolSize / kShadowPageSize;
		give.sunMapCount = firstLocalMap;
		give.mapCount = _mapCount;
		give.frame = _frame;
		give.previousFrame = _frame - 1;
		give.changeCount = changeCount;
		give.sunLevelCount = levelCount;
		const std::uint32_t pageGroups = (pageCount + 63) / 64;
		const std::uint32_t placeGroups = (give.poolPages * give.poolPages + 63) / 64;

		// 2. Each page that is still the same has its place again.
		commandList.barrier(previousTable, rhi::ResourceState::Common, rhi::ResourceState::ShaderRead);
		commandList.setComputePipeline(_keep);
		commandList.setConstants(0, give);
		commandList.setBuffer(0, _maps);
		commandList.setBuffer(1, previousTable);
		commandList.dispatch(pageGroups);
		isWritten(table);
		commandList.barrier(previousTable, rhi::ResourceState::ShaderRead, rhi::ResourceState::Common);

		// 3. The pages needed for each precision.
		commandList.setComputePipeline(_coarsen);
		commandList.setConstants(0, give);
		commandList.setStorageBuffer(1, _counters);
		commandList.dispatch(pageGroups);
		isWritten(table);
		isWritten(_counters);

		// 4. Those where something changed are marked.
		const bool hasChanges = view.keepsPages && changeCount > 0 && !_changes.isNull();
		if (hasChanges) {
			commandList.updateBuffer(_changes, 0, view.changes.data(), static_cast<std::uint32_t>(view.changes.size_bytes()));
			commandList.setComputePipeline(_forget);
			commandList.setConstants(0, give);
			commandList.setBuffer(0, _changes);
			commandList.setBuffer(1, _maps);
			commandList.dispatch((changeCount + 7) / 8, (_mapCount + 7) / 8);	// groups of 8 changes and 8 maps
			isWritten(table);
			commandList.barrier(_changes, rhi::ResourceState::ShaderRead, rhi::ResourceState::Common);
		}

		// 5. The precision, and the places taken.
		commandList.setComputePipeline(_claim);
		commandList.setConstants(0, give);
		commandList.setStorageBuffer(2, _places);
		commandList.dispatch(pageGroups);
		isWritten(table);
		isWritten(_counters);
		isWritten(_places);

		// 6. The others, the first to take first.
		commandList.setComputePipeline(_sort);
		commandList.setStorageBuffer(3, _available);
		for (const std::uint32_t isSorting : { 0u, 1u }) {
			give.isSorting = isSorting;
			commandList.setConstants(0, give);
			commandList.dispatch(placeGroups);
			isWritten(_counters);
		}
		commandList.barrier(_available, rhi::ResourceState::ShaderWrite, rhi::ResourceState::ShaderRead);

		// 7. Each page needed that has none gets one.
		commandList.setComputePipeline(_give);
		commandList.setConstants(0, give);
		commandList.setBuffer(0, _available);
		commandList.dispatch(pageGroups);
		commandList.barrier(table, rhi::ResourceState::ShaderWrite, rhi::ResourceState::ShaderRead);
		commandList.barrier(_places, rhi::ResourceState::ShaderWrite, rhi::ResourceState::ShaderRead);
		commandList.barrier(_counters, rhi::ResourceState::ShaderWrite, rhi::ResourceState::ShaderRead);
		commandList.barrier(_available, rhi::ResourceState::ShaderRead, rhi::ResourceState::Common);
	}

	void ShadowPages::finish(rhi::CommandList& commandList)
	{
		commandList.barrier(_maps, rhi::ResourceState::ShaderRead, rhi::ResourceState::Common);
		commandList.barrier(_lights, rhi::ResourceState::ShaderRead, rhi::ResourceState::Common);
		commandList.barrier(table(), rhi::ResourceState::ShaderRead, rhi::ResourceState::Common);
		commandList.barrier(_places, rhi::ResourceState::ShaderRead, rhi::ResourceState::Common);

		commandList.barrier(_counters, rhi::ResourceState::ShaderRead, rhi::ResourceState::CopySource);
		if (_usages.size() > rhi::kFramesInFlight + 1) {	// lists that were never submitted
			_device.destroy(_usages.front());
			_usages.erase(_usages.begin());
		}
		const rhi::ReadbackHandle readback = commandList.readBuffer(_counters, 0, kUsageSize);
		if (!readback.isNull())
			_usages.push_back(readback);
		commandList.barrier(_counters, rhi::ResourceState::CopySource, rhi::ResourceState::Common);
	}

	ShadowUsage ShadowPages::usage()
	{
		std::erase_if(_usages, [this](rhi::ReadbackHandle readback) {
			const std::optional<rhi::ReadbackData> data = _device.takeReadback(readback);
			if (!data)
				return false;	// not there yet
			std::array<std::uint32_t, kUsageSize / sizeof(std::uint32_t)> counts{};
			std::memcpy(counts.data(), data->pixels.data(), std::min(sizeof(counts), data->pixels.size()));
			_usage = { counts[kShadowUsedCounter], counts[kShadowCoarserCounter] };
			return true;
		});
		return _usage;
	}
}

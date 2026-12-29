#include "Renderer/GeometryBuffers.h"

#include <algorithm>
#include <optional>

#include "LatticeAssert.h"
#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "RHI/Device.h"

namespace lattice::renderer {
	GeometryBuffers::GeometryBuffers(rhi::Device& device, const GeometryBlockSize& blockSize)
		: _device(device)
		, _blockSize(blockSize)
	{
	}

	GeometryBuffers::~GeometryBuffers()
	{
		for (const std::unique_ptr<Block>& block : _blocks)
			destroy(*block);
	}

	bool GeometryBuffers::add(const MeshData& data, std::string_view name, Mesh& mesh)
	{
		releaseCompleted();

		Place place{};
		place.vertexCount = static_cast<std::uint32_t>(data.vertices.size());
		place.indexCount = static_cast<std::uint32_t>(data.indices.size());
		const auto found = std::find_if(_blocks.begin(), _blocks.end(), [&](const std::unique_ptr<Block>& block) { return findPlace(*block, place); });
		Block* block = found != _blocks.end() ? found->get() : nullptr;
		if (block == nullptr) {
			block = createBlock(place.vertexCount, place.indexCount);
			if (block == nullptr || !findPlace(*block, place)) {
				LATTICE_LOG_ERROR(Renderer, "Could not create mesh \"{}\": no memory for its {} vertices and {} indices", name, place.vertexCount, place.indexCount);
				return false;
			}
		}

		++block->meshCount;
		Mesh placed = mesh;
		placed.vertices = block->vertices;
		placed.indices = block->indices;
		placed.firstVertex = place.firstVertex;
		placed.vertexCount = place.vertexCount;
		placed.firstIndex = place.firstIndex;
		placed.indexCount = place.indexCount;
		if (!_device.writeBuffer(block->vertices, std::uint64_t{ place.firstVertex } * sizeof(Vertex), data.vertices.data(), data.vertices.size() * sizeof(Vertex))
			|| !_device.writeBuffer(block->indices, std::uint64_t{ place.firstIndex } * sizeof(std::uint32_t), data.indices.data(), data.indices.size() * sizeof(std::uint32_t))) {
			LATTICE_LOG_ERROR(Renderer, "Could not create mesh \"{}\": its data could not be copied", name);
			remove(placed);
			return false;
		}
		mesh = placed;
		return true;
	}

	void GeometryBuffers::remove(const Mesh& mesh)
	{
		const auto found = std::find_if(_blocks.begin(), _blocks.end(), [&](const std::unique_ptr<Block>& block) { return block->vertices == mesh.vertices; });
		LATTICE_ASSERT(found != _blocks.end(), Renderer, "GeometryBuffers: a mesh that is not in a block");
		if (found == _blocks.end())
			return;
		Block& block = **found;
		--block.meshCount;
		// Too large to wait for another mesh. The device keeps its buffers until no frame reads them.
		if (block.isLarge && block.meshCount == 0) {
			destroy(block);
			_blocks.erase(found);
			return;
		}
		block.pending.push_back({ { mesh.firstVertex, mesh.vertexCount, mesh.firstIndex, mesh.indexCount }, _device.currentFrame() });
	}

	void GeometryBuffers::releaseCompleted()
	{
		const std::uint64_t completed = _device.completedFrame();
		for (const std::unique_ptr<Block>& block : _blocks) {
			std::erase_if(block->pending, [&](const Pending& pending) {
				if (pending.frame > completed)
					return false;
				block->freeVertices.release(pending.place.firstVertex, pending.place.vertexCount);
				block->freeIndices.release(pending.place.firstIndex, pending.place.indexCount);
				return true;
			});
		}
	}

	bool GeometryBuffers::findPlace(Block& block, Place& place)
	{
		const std::optional<std::uint32_t> vertices = block.freeVertices.allocate(place.vertexCount);
		if (!vertices)
			return false;
		const std::optional<std::uint32_t> indices = block.freeIndices.allocate(place.indexCount);
		if (!indices) {
			block.freeVertices.release(*vertices, place.vertexCount);
			return false;
		}
		place.firstVertex = *vertices;
		place.firstIndex = *indices;
		return true;
	}

	GeometryBuffers::Block* GeometryBuffers::createBlock(std::uint32_t vertexCount, std::uint32_t indexCount)
	{
		const std::uint32_t vertices = std::max(vertexCount, _blockSize.vertices);
		const std::uint32_t indices = std::max(indexCount, _blockSize.indices);

		rhi::BufferDesc desc;
		desc.usage = rhi::BufferUsage::Vertex;
		desc.size = std::uint64_t{ vertices } * sizeof(Vertex);
		desc.stride = sizeof(Vertex);
		desc.name = "Geometry vertices";
		const rhi::BufferHandle vertexBuffer = _device.createBuffer(desc);

		desc.usage = rhi::BufferUsage::Index;
		desc.size = std::uint64_t{ indices } * sizeof(std::uint32_t);
		desc.stride = sizeof(std::uint32_t);
		desc.name = "Geometry indices";
		const rhi::BufferHandle indexBuffer = _device.createBuffer(desc);
		if (vertexBuffer.isNull() || indexBuffer.isNull()) {
			_device.destroy(vertexBuffer);	// a null handle is ignored
			_device.destroy(indexBuffer);
			return nullptr;
		}

		const bool isLarge = vertices > _blockSize.vertices || indices > _blockSize.indices;
		_blocks.push_back(std::make_unique<Block>(Block{ vertexBuffer, indexBuffer, memory::RangeAllocator(vertices), memory::RangeAllocator(indices), {}, 0, isLarge }));
		return _blocks.back().get();
	}

	void GeometryBuffers::destroy(const Block& block)
	{
		_device.destroy(block.vertices);
		_device.destroy(block.indices);
	}
}

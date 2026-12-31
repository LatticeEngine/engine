#include "UI/Painter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>

#include "Logging/Logger.h"
#include "Math/Vector.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Pipeline.h"
#include "RHI/Sampler.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"
#include "UI/DrawList.h"
#include "UI/GlyphAtlas.h"

namespace lattice::ui {
	namespace {
		// A ui::Vertex, as LatticeInterface.vs.hlsl reads it.
		constexpr std::array kVertexLayout{
			rhi::VertexAttribute{ .location = 0, .format = rhi::Format::RG32Float, .offset = offsetof(Vertex, position) },
			rhi::VertexAttribute{ .location = 1, .format = rhi::Format::RGBA32Float, .offset = offsetof(Vertex, color) },
			rhi::VertexAttribute{ .location = 2, .format = rhi::Format::RG32Float, .offset = offsetof(Vertex, imagePosition) },
		};

		// The pixels inside clip. Rounded as the GPU does for a triangle: a pixel is in if its centre is.
		rhi::Rect toScissor(const Rect& clip)
		{
			const auto left = static_cast<std::int32_t>(std::lround(clip.x));
			const auto top = static_cast<std::int32_t>(std::lround(clip.y));
			const auto right = static_cast<std::int32_t>(std::lround(clip.x + clip.width));
			const auto bottom = static_cast<std::int32_t>(std::lround(clip.y + clip.height));
			return { left, top, static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top) };
		}
	}

	Painter::Painter(rhi::Device& device, rhi::Format targetFormat) noexcept
		: _device(device), _targetFormat(targetFormat)
	{
	}

	Painter::~Painter()
	{
		_device.destroy(_pipeline);
		_device.destroy(_imagePipeline);
		_device.destroy(_image);
		for (const Buffers& buffers : _buffers)
		{
			_device.destroy(buffers.vertices);
			_device.destroy(buffers.indices);
		}
	}

	bool Painter::createPipelines()
	{
		if (_failed)
			return false;
		if (!_pipeline.isNull())
			return true;

		const std::optional<rhi::ShaderBytecode> vertex = rhi::loadShader(_device.backend(), "LatticeInterface", rhi::ShaderStage::Vertex);
		const std::optional<rhi::ShaderBytecode> pixel = rhi::loadShader(_device.backend(), "LatticeInterface", rhi::ShaderStage::Pixel);
		const std::optional<rhi::ShaderBytecode> image = rhi::loadShader(_device.backend(), "LatticeInterfaceImage", rhi::ShaderStage::Pixel);
		if (vertex && pixel && image)
		{
			rhi::PipelineDesc desc;
			desc.vertexShader = &*vertex;
			desc.pixelShader = &*pixel;
			desc.vertexAttributes = kVertexLayout;
			desc.vertexStride = sizeof(Vertex);
			desc.renderTargetFormat = _targetFormat;
			desc.blendMode = rhi::BlendMode::Premultiplied;
			desc.name = "Interface";
			_pipeline = _device.createPipeline(desc);
			desc.pixelShader = &*image;
			desc.name = "Interface image";
			_imagePipeline = _device.createPipeline(desc);

			rhi::SamplerDesc sampler;
			sampler.addressU = rhi::AddressMode::Clamp;	// the left side does not show the colours of the right one
			sampler.addressV = rhi::AddressMode::Clamp;
			_sampler = _device.createSampler(sampler);
		}
		if (_pipeline.isNull() || _imagePipeline.isNull() || _sampler.isNull())
		{
			LATTICE_LOG_ERROR(Renderer, "The interface is not drawn: its pipelines could not be created. Does the program call lattice_add_surfaces?");
			_failed = true;
			return false;
		}
		return true;
	}

	bool Painter::sendImage(const GlyphAtlas& atlas)
	{
		if (_imageVersion == atlas.version())
			return true;

		const rhi::TextureLevel level{ .data = atlas.coverage().data() };
		rhi::TextureDesc desc;
		desc.usage = rhi::TextureUsage::Sampled;
		desc.format = rhi::Format::R8Unorm;
		desc.width = atlas.size();
		desc.height = atlas.size();
		desc.levels = { &level, 1 };
		desc.name = "Letters";
		const rhi::TextureHandle image = _device.createTexture(desc);
		if (image.isNull())
			return false;	// logged

		_device.destroy(_image);	// null the first time: ignored. A frame in flight can still read it.
		_image = image;
		_imageVersion = atlas.version();
		return true;
	}

	bool Painter::grow(rhi::BufferHandle& buffer, std::uint32_t& capacity, std::uint32_t count, rhi::BufferUsage usage, std::uint32_t stride)
	{
		if (count <= capacity)
			return true;

		// Twice as large, or more: an interface that grows a little each frame does not make a buffer each time.
		const std::uint32_t larger = std::max({ count, capacity * 2, 1024u });
		_device.destroy(buffer);	// null the first time: ignored
		capacity = 0;
		buffer = _device.createBuffer({ .usage = usage, .size = std::uint64_t{ larger } * stride, .stride = stride, .name = "Interface" });
		if (buffer.isNull())
			return false;	// logged
		capacity = larger;
		return true;
	}

	bool Painter::fill(Buffers& buffers, const DrawList& list)
	{
		const auto vertexCount = static_cast<std::uint32_t>(list.vertices().size());
		const auto indexCount = static_cast<std::uint32_t>(list.indices().size());
		return grow(buffers.vertices, buffers.vertexCapacity, vertexCount, rhi::BufferUsage::Vertex, sizeof(Vertex))
			&& grow(buffers.indices, buffers.indexCapacity, indexCount, rhi::BufferUsage::Index, sizeof(std::uint32_t))
			&& _device.writeBuffer(buffers.vertices, 0, list.vertices().data(), std::uint64_t{ vertexCount } * sizeof(Vertex))
			&& _device.writeBuffer(buffers.indices, 0, list.indices().data(), std::uint64_t{ indexCount } * sizeof(std::uint32_t));
	}

	void Painter::draw(rhi::CommandList& commandList, rhi::TextureHandle target, std::uint32_t width, std::uint32_t height, const DrawList& list,
		const GlyphAtlas& atlas)
	{
		if (list.commands().empty() || !createPipelines())
			return;
		Buffers& buffers = _buffers[_device.currentFrame() % rhi::kFramesInFlight];
		if (!sendImage(atlas) || !fill(buffers, list))
			return;

		const math::Vec4 size(static_cast<float>(width), static_cast<float>(height), 0.0f, 0.0f);
		commandList.setRenderTarget(target);
		commandList.setViewport({ 0.0f, 0.0f, size.x, size.y });
		commandList.setVertexBuffer(buffers.vertices);
		commandList.setIndexBuffer(buffers.indices);
		commandList.setConstants(0, size);
		commandList.setSampler(0, _sampler);
		const DrawCommand* previous = nullptr;
		for (const DrawCommand& command : list.commands())
		{
			if (previous == nullptr || !(previous->image == command.image))
			{
				commandList.setPipeline(command.image.isNull() ? _pipeline : _imagePipeline);
				commandList.setTexture(0, command.image.isNull() ? _image : command.image);
			}
			previous = &command;
			commandList.setScissor(toScissor(command.clip));
			commandList.drawIndexed(command.indexCount, command.firstIndex);
		}
	}
}

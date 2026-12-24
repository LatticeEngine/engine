#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numbers>
#include <optional>
#include <variant>

#include "Engine/Application.h"
#include "Engine/ImageTexture.h"
#include "Image/Image.h"
#include "Math/Color.h"
#include "Math/MathsGeneral.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Platform/Event.h"
#include "Platform/Platform.h"
#include "RHI/Buffer.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Sampler.h"
#include "RHI/Shader.h"
#include "Scene/Component.h"
#include "Scene/Node.h"

namespace
{
	// Counts the fixed steps the scene runs, so the title can show them per second.
	class StepCounter final : public lattice::scene::Component
	{
	public:
		int fixedSteps = 0;

		void fixedUpdate(float /*fixedDeltaTime*/) override { ++fixedSteps; }
	};

	// One vertex of the cube: the same fields, in the same order, as VertexInput in
	// Shaders/Cube.vs.hlsl.
	struct Vertex
	{
		float position[3];	// in the cube's own space, y up; the matrices place it on screen
		float uv[2];		// where in the image: (0, 0) is its top left corner, (1, 1) its bottom right one
	};

	// A cube of side 1 around the origin. Each face shows the whole image, so a corner has a
	// different uv on each of its 3 faces: 4 vertices per face, 24 in all. Those of a face go clockwise
	// seen from outside, from its top left corner, or culling would hide it (ADR-0019, section 5).
	constexpr std::array<Vertex, 24> kVertices{ {
		// Front.
		{ { -0.5f,  0.5f, -0.5f }, { 0.0f, 0.0f } },
		{ {  0.5f,  0.5f, -0.5f }, { 1.0f, 0.0f } },
		{ {  0.5f, -0.5f, -0.5f }, { 1.0f, 1.0f } },
		{ { -0.5f, -0.5f, -0.5f }, { 0.0f, 1.0f } },
		// Back.
		{ {  0.5f,  0.5f,  0.5f }, { 0.0f, 0.0f } },
		{ { -0.5f,  0.5f,  0.5f }, { 1.0f, 0.0f } },
		{ { -0.5f, -0.5f,  0.5f }, { 1.0f, 1.0f } },
		{ {  0.5f, -0.5f,  0.5f }, { 0.0f, 1.0f } },
		// Right.
		{ {  0.5f,  0.5f, -0.5f }, { 0.0f, 0.0f } },
		{ {  0.5f,  0.5f,  0.5f }, { 1.0f, 0.0f } },
		{ {  0.5f, -0.5f,  0.5f }, { 1.0f, 1.0f } },
		{ {  0.5f, -0.5f, -0.5f }, { 0.0f, 1.0f } },
		// Left.
		{ { -0.5f,  0.5f,  0.5f }, { 0.0f, 0.0f } },
		{ { -0.5f,  0.5f, -0.5f }, { 1.0f, 0.0f } },
		{ { -0.5f, -0.5f, -0.5f }, { 1.0f, 1.0f } },
		{ { -0.5f, -0.5f,  0.5f }, { 0.0f, 1.0f } },
		// Top.
		{ { -0.5f,  0.5f,  0.5f }, { 0.0f, 0.0f } },
		{ {  0.5f,  0.5f,  0.5f }, { 1.0f, 0.0f } },
		{ {  0.5f,  0.5f, -0.5f }, { 1.0f, 1.0f } },
		{ { -0.5f,  0.5f, -0.5f }, { 0.0f, 1.0f } },
		// Bottom.
		{ { -0.5f, -0.5f, -0.5f }, { 0.0f, 0.0f } },
		{ {  0.5f, -0.5f, -0.5f }, { 1.0f, 0.0f } },
		{ {  0.5f, -0.5f,  0.5f }, { 1.0f, 1.0f } },
		{ { -0.5f, -0.5f,  0.5f }, { 0.0f, 1.0f } },
	} };

	// One face per line: its two triangles share two vertices.
	constexpr std::array<std::uint16_t, 36> kIndices{
		 0,  1,  2,  0,  2,  3,
		 4,  5,  6,  4,  6,  7,
		 8,  9, 10,  8, 10, 11,
		12, 13, 14, 12, 14, 15,
		16, 17, 18, 16, 18, 19,
		20, 21, 22, 20, 22, 23,
	};

	// Each cbuffer of Shaders/Cube.vs.hlsl holds a float4x4: the 64 bytes of a Mat4.
	static_assert(sizeof(lattice::math::Mat4) == 64);

	// A quarter turn per second: one whole turn in four seconds.
	constexpr float kTurnsPerSecond = 0.25f;

	// How the pipeline reads a Vertex: each field, its type, and where it starts in the struct.
	constexpr std::array<lattice::rhi::VertexAttribute, 2> kLayout{ {
		{ "POSITION", lattice::rhi::Format::RGB32Float, offsetof(Vertex, position) },
		{ "TEXCOORD", lattice::rhi::Format::RG32Float,  offsetof(Vertex, uv) },
	} };

	class SandboxApp final : public lattice::engine::Application
	{
	public:
		explicit SandboxApp(const lattice::engine::ApplicationDesc& desc)
			: Application(desc)
		{
		}

	protected:
		void onStartup() override
		{
			_counter = &scene().createNode("stats").addComponent<StepCounter>();

			// The cube (ADR-0019, step 6). The shaders are only needed to build the pipeline:
			// the driver keeps its own copy.
			using lattice::rhi::ShaderStage;
			const auto vertexShader = lattice::rhi::loadShader(device().backend(), "Cube", ShaderStage::Vertex);
			const auto pixelShader = lattice::rhi::loadShader(device().backend(), "Cube", ShaderStage::Pixel);
			if (!vertexShader || !pixelShader)
			{
				requestQuit();	// loadShader logged which file is missing
				return;
			}

			lattice::rhi::PipelineDesc pipelineDesc;
			pipelineDesc.vertexShader = &*vertexShader;
			pipelineDesc.pixelShader = &*pixelShader;
			pipelineDesc.vertexAttributes = kLayout;
			pipelineDesc.vertexStride = sizeof(Vertex);
			pipelineDesc.renderTargetFormat = swapChain().format();
			pipelineDesc.depthFormat = depthFormat();
			pipelineDesc.name = "Cube";
			_pipeline = device().createPipeline(pipelineDesc);

			lattice::rhi::BufferDesc bufferDesc;
			bufferDesc.size = sizeof(kVertices);
			bufferDesc.stride = sizeof(Vertex);
			bufferDesc.initialData = kVertices.data();
			bufferDesc.name = "Cube vertices";
			_vertices = device().createBuffer(bufferDesc);

			lattice::rhi::BufferDesc indexDesc;
			indexDesc.usage = lattice::rhi::BufferUsage::Index;
			indexDesc.size = sizeof(kIndices);
			indexDesc.stride = sizeof(kIndices[0]);	// 2 bytes: 16-bit indices
			indexDesc.initialData = kIndices.data();
			indexDesc.name = "Cube indices";
			_indices = device().createBuffer(indexDesc);

			// The image on the faces (ADR-0020, step 9). The device copies the pixels: image can go.
			std::optional<lattice::image::Image> image = lattice::image::loadImage(
				lattice::platform::executableDirectory() / "assets" / "Crate.png", lattice::image::ColorSpace::Srgb);
			if (!image)
			{
				requestQuit();	// loadImage logged why
				return;
			}
			lattice::image::generateMips(*image);
			_texture = lattice::engine::createTexture(device(), *image, "Crate");

			lattice::rhi::SamplerDesc samplerDesc;
			samplerDesc.addressU = lattice::rhi::AddressMode::Clamp;	// one image per face: no tiles
			samplerDesc.addressV = lattice::rhi::AddressMode::Clamp;
			samplerDesc.maxAnisotropy = 8;	// keeps the top face, seen at a grazing angle, sharp
			_sampler = device().createSampler(samplerDesc);
		}

		void onShutdown() override
		{
			device().destroy(_texture);	// the sampler belongs to the device
			device().destroy(_indices);
			device().destroy(_vertices);
			device().destroy(_pipeline);
		}

		void onEvent(const lattice::platform::Event& event) override
		{
			if (const auto* key = std::get_if<lattice::platform::KeyPressed>(&event);
				key && key->key == lattice::platform::Key::Escape)
			{
				requestQuit();
			}
		}

		void onRender(float /*alpha*/) override
		{
			// The back buffer and the depth buffer are already set, with a viewport over the whole window.
			using lattice::math::Mat4;
			using lattice::math::Vec3;
			const float angle = static_cast<float>(time().elapsed) * kTurnsPerSecond * 2.0f * std::numbers::pi_v<float>;

			// The camera, once per frame: a little above the cube, looking at its center. The aspect
			// follows the window, so the cube keeps its proportions when it is resized.
			const float aspect = static_cast<float>(swapChain().width()) / static_cast<float>(swapChain().height());
			const Mat4 view = Mat4::lookAt(Vec3(0.0f, 1.5f, -3.0f), Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f));
			const Mat4 projection = Mat4::perspective(lattice::math::toRadians(45.0f), aspect, 0.1f, 100.0f);
			commandList().setConstants(0, projection * view);

			// The cube: its place in the world, then its 36 indices.
			commandList().setPipeline(_pipeline);
			commandList().setVertexBuffer(_vertices);
			commandList().setIndexBuffer(_indices);
			commandList().setTexture(0, _texture);
			commandList().setSampler(0, _sampler);
			commandList().setConstants(1, Mat4::rotationY(angle));
			commandList().drawIndexed(static_cast<std::uint32_t>(kIndices.size()));

			++_frames;

			// Refresh the title once per second, not every frame.
			const double sinceLast = time().elapsed - _lastTitleUpdate;
			if (sinceLast < 1.0)
				return;

			const double fps = _frames / sinceLast;
			const double stepsPerSecond = _counter->fixedSteps / sinceLast;
			window().setTitle(std::format("Lattice Sandbox | {:.0f} FPS | {:.0f} fixed steps/s", fps, stepsPerSecond));

			_frames = 0;
			_counter->fixedSteps = 0;
			_lastTitleUpdate = time().elapsed;
		}

	private:
		StepCounter* _counter = nullptr;
		lattice::rhi::PipelineHandle _pipeline;
		lattice::rhi::BufferHandle _vertices;
		lattice::rhi::BufferHandle _indices;
		lattice::rhi::TextureHandle _texture;
		lattice::rhi::SamplerHandle _sampler;
		int _frames = 0;
		double _lastTitleUpdate = 0.0;
	};
}

int main()
{
	lattice::engine::ApplicationDesc desc;
	desc.window.title = "Lattice Sandbox";
	// A blue background, chosen as seen on screen: the engine expects linear colours (ADR-0020).
	desc.clearColor = lattice::math::srgbToLinear(lattice::math::Vec4(0.1f, 0.2f, 0.6f, 1.0f));

	SandboxApp app(desc);
	return app.run();
}

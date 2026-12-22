#include <array>
#include <cstddef>
#include <format>
#include <numbers>
#include <variant>

#include "Engine/Application.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Platform/Event.h"
#include "RHI/Buffer.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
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

	// One vertex of the triangle: the same fields, in the same order, as VertexInput in
	// Shaders/Triangle.vs.hlsl.
	struct Vertex
	{
		float position[3];	// clip space: x and y in [-1, 1], y up
		float color[3];		// red, green, blue in [0, 1]
	};

	// Red at the top, green bottom right, blue bottom left: the rasterizer blends them in between.
	constexpr std::array<Vertex, 3> kTriangle{ {
		{ {  0.0f,  0.5f, 0.0f }, { 1.0f, 0.0f, 0.0f } },
		{ {  0.5f, -0.5f, 0.0f }, { 0.0f, 1.0f, 0.0f } },
		{ { -0.5f, -0.5f, 0.0f }, { 0.0f, 0.0f, 1.0f } },
	} };

	// The cbuffer Transform of Shaders/Triangle.vs.hlsl reads a float4x4: the 64 bytes of a Mat4.
	static_assert(sizeof(lattice::math::Mat4) == 64);

	// A quarter turn per second: one whole turn in four seconds.
	constexpr float kTurnsPerSecond = 0.25f;

	// How the pipeline reads a Vertex: each field, its type, and where it starts in the struct.
	constexpr std::array<lattice::rhi::VertexAttribute, 2> kLayout{ {
		{ "POSITION", lattice::rhi::Format::RGB32Float, offsetof(Vertex, position) },
		{ "COLOR",    lattice::rhi::Format::RGB32Float, offsetof(Vertex, color) },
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

			// The triangle (ADR-0016, step 5). The shaders are only needed to build the pipeline:
			// the driver keeps its own copy.
			using lattice::rhi::ShaderStage;
			const auto vertexShader = lattice::rhi::loadShader(device().backend(), "Triangle", ShaderStage::Vertex);
			const auto pixelShader = lattice::rhi::loadShader(device().backend(), "Triangle", ShaderStage::Pixel);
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
			pipelineDesc.name = "Triangle";
			_pipeline = device().createPipeline(pipelineDesc);

			lattice::rhi::BufferDesc bufferDesc;
			bufferDesc.size = sizeof(kTriangle);
			bufferDesc.stride = sizeof(Vertex);
			bufferDesc.initialData = kTriangle.data();
			bufferDesc.name = "Triangle";
			_vertices = device().createBuffer(bufferDesc);
		}

		void onShutdown() override
		{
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
			// The back buffer is already the render target, with a viewport over the whole window.
			using lattice::math::Mat4;
			const float angle = static_cast<float>(time().elapsed) * kTurnsPerSecond * 2.0f * std::numbers::pi_v<float>;

			// Clip space spans [-1, 1] on both axes of a window that is not square: without this, the
			// triangle stretches as it turns. A camera's projection will do it later.
			const float aspect = static_cast<float>(swapChain().height()) / static_cast<float>(swapChain().width());
			const Mat4 world = Mat4::scaling(lattice::math::Vec3(aspect, 1.0f, 1.0f)) * Mat4::rotationZ(angle);

			commandList().setConstants(0, world);
			commandList().setPipeline(_pipeline);
			commandList().setVertexBuffer(_vertices);
			commandList().draw(3);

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
		int _frames = 0;
		double _lastTitleUpdate = 0.0;
	};
}

int main()
{
	lattice::engine::ApplicationDesc desc;
	desc.window.title = "Lattice Sandbox";
	desc.clearColor = { 0.1f, 0.2f, 0.6f, 1.0f };	// a blue background (ADR-0016, step 3)

	SandboxApp app(desc);
	return app.run();
}

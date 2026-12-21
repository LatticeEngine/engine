#include <format>
#include <variant>

#include "Engine/Application.h"
#include "Platform/Event.h"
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

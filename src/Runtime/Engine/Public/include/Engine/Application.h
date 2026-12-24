#pragma once

/// @file
/// Application: the window, the GPU, the main loop and the scene, put together (ADR-0013, step 4;
/// ADR-0016, section 6).

#include <memory>

#include "Math/Vector.h"
#include "Platform/Event.h"
#include "Platform/Input.h"
#include "Platform/Window.h"
#include "Scene/Scene.h"
#include "Time/Clock.h"
#include "Time/FixedStepper.h"
#include "Time/Time.h"

#include "RHI/Backend.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Handle.h"
#include "RHI/SwapChain.h"

namespace lattice::engine {
	/// How an Application starts: its window and the settings of its main loop.
	struct ApplicationDesc 
	{
		platform::WindowDesc window;		///< the main window
		double fixedTimeStep = 1.0 / 50.0;	///< seconds of one fixed step (50 Hz)
		int maxFixedStepsPerFrame = 5;		///< fixed steps run at most per frame; the time left over is dropped
		double maxFrameTime = 0.25;		///< seconds; a longer frame (breakpoint, window drag) counts as this
		int targetFrameRate = 0;		///< frames per second the loop sleeps to keep; 0 for no limit
		rhi::Backend backend = rhi::Backend::Auto;	///< the graphics API; Auto: the OS's default
		math::Vec4 clearColor{ 0.0f, 0.0f, 0.0f, 1.0f };	///< the background: red, green, blue, alpha, from 0 to 1; linear, math::srgbToLinear converts a colour picked in an image editor (ADR-0020)
	};

	/// The base of a game: derive from it, override the hooks, call run().
	///
	/// Each frame: events, time, fixed steps, update, render, then the frame limiter.
	/// Not copyable nor movable: it owns the window and the scene, which cannot move.
	class Application {
	public:
		/// Creates the window, then the device, the swap chain of the window, the depth buffer and
		/// the command list of the frames. If one fails, an error is logged and run() returns 1.
		explicit Application(const ApplicationDesc& desc);
		/// Waits for the GPU, then destroys the command list, the swap chain, the device and the
		/// window, in this order.
		virtual ~Application();

		Application(const Application&) = delete;
		Application& operator=(const Application&) = delete;
		Application(Application&&) = delete;
		Application& operator=(Application&&) = delete;

		/// Runs onStartup, the frames until a quit is requested, then onShutdown.
		/// @return 0, or 1 when the window or the GPU could not be set up (no hook is called then).
		int run();
		/// Ends the loop after the current frame. Closing the window requests it too.
		void requestQuit() noexcept;

		/// The main window. Only valid when the window was created (see run()).
		[[nodiscard]] platform::Window& window() noexcept;
		/// This frame's keyboard and mouse.
		[[nodiscard]] const platform::Input& input() const noexcept;
		/// This frame's time.
		[[nodiscard]] const core::Time& time() const noexcept;
		/// The scene the loop updates.
		[[nodiscard]] scene::Scene& scene() noexcept;

		/// The GPU, to create resources. Only valid when run() can start (see run()).
		[[nodiscard]] rhi::Device& device() noexcept;
		/// The command list of the frame. Open during onRender(): the back buffer and the depth
		/// buffer are then set and cleared, to clearColor and to the farthest depth. Record into it, do
		/// not begin() nor end() it.
		[[nodiscard]] rhi::CommandList& commandList() noexcept;
		/// The window's swap chain: its format() is the renderTargetFormat of the pipelines that
		/// draw on screen. Only valid when run() can start (see run()).
		[[nodiscard]] rhi::SwapChain& swapChain() noexcept;
		/// The format of the depth buffer: the depthFormat of every pipeline used in onRender(), even
		/// one that does not test depth, or its draws are skipped (ADR-0019, section 6).
		[[nodiscard]] rhi::Format depthFormat() const noexcept;

	protected:
		/// After the window and the scene exist, before the first frame: build the level.
		virtual void onStartup() {}
		/// After the last frame, before the window and the scene are destroyed.
		virtual void onShutdown() {}
		/// Every event of the frame, after the input took it into account.
		virtual void onEvent([[maybe_unused]] const platform::Event& event) {}
		/// Draws the frame into commandList(). The back buffer and the depth buffer are already
		/// set, and the viewport and scissor cover the whole window: set a pipeline made with
		/// swapChain().format() and depthFormat(), and vertices, then draw.
		/// alpha: position between the last two fixed steps, in [0, 1). Not called while the
		/// window is minimized, nor while there is no depth buffer (a resize failed).
		virtual void onRender([[maybe_unused]] float alpha) {}

	private:
		void runFrame();
		// Creates the depth buffer at the size of the swap chain, in place of the old one if there is
		// one. false on failure: _depthBuffer is then null.
		bool createDepthBuffer();
		// Step 5 of a frame: beginFrame, clear, set the target, viewport and scissor, onRender,
		// submit, present, endFrame.
		void renderFrame();

		ApplicationDesc _desc;
		// Destroyed in reverse: the list, the swap chain, the device, then the window they use.
		std::unique_ptr<platform::Window> _window;
		std::unique_ptr<rhi::Device> _device;
		std::unique_ptr<rhi::SwapChain> _swapChain;
		// One is enough for all the frames in flight: the CPU never writes to it, and the GPU runs the
		// frames one after the other. The device releases it when it goes.
		rhi::TextureHandle _depthBuffer;
		std::unique_ptr<rhi::CommandList> _commandList;
		platform::Input _input;
		core::Time _time;
		core::Clock _clock;
		core::FixedStepper _stepper;
		scene::Scene _scene;
		bool _quitRequested = false;
		double _nextDropWarning = 0.0;	// elapsed time before which dropped time is not logged again
	};
}
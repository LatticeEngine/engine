#pragma once

/// @file
/// Application: the window, the GPU, the main loop, the scene and its renderer, put together
/// (ADR-0013, step 4; ADR-0016, section 6; ADR-0021, section 10).

#include <memory>
#include <optional>
#include <string>

#include "Asset/AssetManager.h"
#include "Math/Vector.h"
#include "Platform/Event.h"
#include "Platform/Input.h"
#include "Platform/Window.h"
#include "Scene/Scene.h"
#include "UI/DrawList.h"
#include "UI/Font.h"
#include "UI/GlyphAtlas.h"
#include "UI/Interface.h"
#include "UI/Painter.h"
#include "Time/Clock.h"
#include "Time/FixedStepper.h"
#include "Time/Time.h"

#include "RHI/Backend.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Handle.h"
#include "RHI/SwapChain.h"
#include "Renderer/Renderer.h"

namespace lattice::engine {
	/// How an Application starts: its window and the settings of its main loop.
	struct ApplicationDesc 
	{
		/// The name of the log of this run, in ASCII: "lattice_app" gives log/lattice_app_<date>_<time>.log, next to the executable, or in
		/// platform::userDataDirectory if its folder is protected (ADR-0029, section 11). Empty: no file.
		std::string logName;
		platform::WindowDesc window;		///< the main window
		double fixedTimeStep = 1.0 / 50.0;	///< seconds of one fixed step (50 Hz)
		int maxFixedStepsPerFrame = 5;		///< fixed steps run at most per frame; the time left over is dropped
		double maxFrameTime = 0.25;		///< seconds; a longer frame (breakpoint, window drag) counts as this
		int targetFrameRate = 0;		///< frames per second the loop sleeps to keep; 0 for no limit
		rhi::Backend backend = rhi::Backend::Auto;	///< the graphics API; Auto: the OS's default
		math::Vec4 clearColor{ 0.0f, 0.0f, 0.0f, 1.0f };	///< the background: red, green, blue, alpha, from 0 to 1; linear, math::srgbToLinear converts a colour picked in an image editor (ADR-0020). With a camera, the tone mapping darkens it a little, as the rest of the scene (ADR-0021)
		bool keepsTriangles = false;	///< renderer::RendererDesc::keepsTriangles, for an editor
	};

	/// The base of a game: derive from it, override the hooks, call run().
	///
	/// Each frame: events, time, fixed steps, update, render, then the frame limiter.
	///
	/// The objects of the scene are drawn by themselves: a game adds a renderer::Camera and
	/// renderer::MeshComponents to its nodes, and writes no drawing code.
	/// Not copyable nor movable: it owns the window and the scene, which cannot move.
	class Application {
	public:
		/// Creates the window, opens the log file, then creates the device, the swap chain of the window, the depth buffer, the
		/// command list of the frames and the renderer, a system of the scene. If one fails, an error is logged and run() returns 1.
		explicit Application(const ApplicationDesc& desc);
		/// Waits for the GPU, then destroys the scene, the assets, the renderer, the command list, the swap chain,
		/// the device and the window, in this order.
		virtual ~Application();

		Application(const Application&) = delete;
		Application& operator=(const Application&) = delete;
		Application(Application&&) = delete;
		Application& operator=(Application&&) = delete;

		/// Runs onStartup, the frames until a quit is requested, then onShutdown.
		/// @return 0, or 1 when the window, the GPU or the font could not be set up (no hook is called then).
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

		/// Whether the components of the scene run, as in a game: true at the start.
		///
		/// If not, their onStart(), update() and fixedUpdate() are not called: the scene stays as it is, is still drawn, and can still be
		/// changed. For an editor.
		void setSceneRunning(bool running) noexcept { _isSceneRunning = running; }
		[[nodiscard]] bool isSceneRunning() const noexcept { return _isSceneRunning; }
		/// Draws the scene: makes the meshes and the materials its MeshComponents use. Only valid when
		/// run() can start (see run()).
		[[nodiscard]] renderer::Renderer& renderer() noexcept;
		/// Loads the models of assets/, next to the executable (ADR-0026). Only valid when run() can start
		/// (see run()).
		[[nodiscard]] asset::AssetManager& assets() noexcept;
		/// The root of the widgets, over the scene and over ui(). As large as the window: Pinned puts a Panel in a corner.
		///
		/// The widgets stay from one frame to the next: add them in onStartup(). They have the mouse first. When one takes a button, onEvent()
		/// and input() do not hear of it.
		[[nodiscard]] ui::Widget& widgets() noexcept;
		/// The rectangles and the texts drawn over the scene, in pixels of the window. Empty at the start of each frame, after its events: a
		/// component adds its own in update(), a game in onRender().
		[[nodiscard]] ui::DrawList& ui() noexcept;
		/// The letters of ui(), for DrawList::addText: ui().addText(glyphs(), font(), "60 FPS", ...).
		[[nodiscard]] ui::GlyphAtlas& glyphs() noexcept;
		/// The font of the engine, Roboto. Only valid when run() can start (see run()).
		[[nodiscard]] const ui::Font& font() const noexcept;
		/// The GPU, to create resources. Only valid when run() can start (see run()).
		[[nodiscard]] rhi::Device& device() noexcept;
		/// The command list of the frame. Open during onRender(): the back buffer and the depth
		/// buffer are then set and hold the scene drawn over clearColor. Record into it, do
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
		/// The user wants to close the window. Here: true.
		/// @return Whether the program ends after this frame. If not, it goes on: requestQuit() closes it later.
		virtual bool onCloseRequested() { return true; }
		/// Once per frame, after the events and before the scene moves. No component runs and nothing is being drawn: the scene can be
		/// replaced, and a window of the system can wait for the user.
		virtual void onUpdate([[maybe_unused]] float deltaTime) {}
		/// Draws the scene, before onRender(), into commandList(). Here: Renderer::render, with the camera of the scene, in the whole window.
		///
		/// An editor changes it to draw the scene somewhere else. It must then clear window.color.
		/// @param window the back buffer and the depth buffer.
		virtual void onRenderScene(const renderer::RenderTargets& window);
		/// Draws on top of the scene, into commandList(); nothing to do for the scene itself. The back buffer and the depth buffer are already
		/// set and hold the scene, and the viewport and scissor cover the whole window: set a pipeline made with
		/// swapChain().format() and depthFormat(), and vertices, then draw.
		/// alpha: position between the last two fixed steps, in [0, 1). Not called while the
		/// window is minimized, nor while there is no depth buffer (a resize failed).
		virtual void onRender([[maybe_unused]] float alpha) {}

	private:
		void runFrame();
		// Creates the depth buffer at the size of the swap chain, in place of the old one if there is
		// one. false on failure: _depthBuffer is then null.
		bool createDepthBuffer();
		// Step 5 of a frame: beginFrame, the scene, set the target, viewport and scissor, onRender,
		// submit, present, endFrame.
		void renderFrame();

		ApplicationDesc _desc;
		// Destroyed in reverse: the scene, the assets it shows, the renderer its components use, the list, the swap chain, the device, then the window they use.
		std::unique_ptr<platform::Window> _window;
		std::unique_ptr<rhi::Device> _device;
		std::unique_ptr<rhi::SwapChain> _swapChain;
		// One is enough for all the frames in flight: the CPU never writes to it, and the GPU runs the
		// frames one after the other. The device releases it when it goes.
		rhi::TextureHandle _depthBuffer;
		std::unique_ptr<rhi::CommandList> _commandList;
		std::unique_ptr<renderer::Renderer> _renderer;	// before _scene, which must go first
		std::unique_ptr<asset::AssetManager> _assets;	// the same
		std::unique_ptr<ui::Painter> _painter;
		ui::DrawList _ui;	// made again each frame
		std::optional<ui::Font> _font;
		ui::GlyphAtlas _glyphs;
		ui::Interface _interface;	// after _font, which its texts use
		platform::Input _input;
		core::Time _time;
		core::Clock _clock;
		core::FixedStepper _stepper;
		scene::Scene _scene;
		bool _isSceneRunning = true;
		bool _quitRequested = false;
		double _nextDropWarning = 0.0;	// elapsed time before which dropped time is not logged again
	};
}
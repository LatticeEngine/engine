#pragma once

/// @file
/// Viewport: the panel that shows the scene (ADR-0029, section 8).

#include <cstdint>
#include <optional>

#include "Handles.h"
#include "Math/Vector.h"
#include "RHI/Format.h"
#include "RHI/Handle.h"
#include "UI/Widget.h"
#include "ViewportView.h"

namespace lattice::platform {
	class Input;
}

namespace lattice::renderer {
	class Renderer;
}

namespace lattice::rhi {
	class CommandList;
	class Device;
}

namespace lattice::scene {
	class Node;
}

namespace lattice::editor {
	class EditorCamera;
	class SceneEditor;

	/// Shows the scene, drawn into a texture as large as the widget.
	///
	/// While the right button of the mouse is down, moving it turns the camera, and the keys at the place of W, A, S, D, E and Q move it
	/// (Z, Q, S, D, E and A on AZERTY), faster with Shift. The wheel moves it forwards and backwards.
	///
	/// The left button selects the object under the mouse, or drags one of the handles of the selected node. A light and a camera have no
	/// triangle: they are shown by a small sign.
	class Viewport final : public ui::Widget {
	public:
		/// @param device must outlive it, as the three others.
		/// @param format of the texture: RendererDesc::targetFormat.
		Viewport(rhi::Device& device, rhi::Format format, renderer::Renderer& renderer, EditorCamera& camera, SceneEditor& editor) noexcept;
		/// Destroys the texture, once the GPU is done with it.
		~Viewport() override;

		/// Moves the camera with the keys that are down, if the right button is. Once per frame.
		/// @param deltaTime in seconds.
		void fly(const platform::Input& input, float deltaTime);

		/// Draws the scene into the texture, at the size that the widget had in the last frame. Before the widgets are drawn.
		/// @param commandList open.
		/// @param alpha between the last two fixed steps: Time::fixedAlpha.
		/// @param deltaTime for the automatic exposure.
		void render(rhi::CommandList& commandList, float alpha, float deltaTime);

		/// Whether the scene runs. It is then seen by its own camera, without signs nor handles, and the mouse is for the game: the widget
		/// does not take it. Without a camera in the scene, nothing changes.
		void setPlaying(bool isPlaying) noexcept { _isPlaying = isPlaying; }

		[[nodiscard]] Handles& handles() noexcept { return _handles; }
		/// The node under a pixel of the window. Null if there is none.
		[[nodiscard]] scene::Node* nodeAt(const math::Vec2& pixel) const;
		/// The place under a pixel of the window: on an object, or on the ground (y = 0), or else a few metres ahead.
		[[nodiscard]] math::Vec3 placeAt(const math::Vec2& pixel) const;
		/// Moves the camera to see the selected node.
		void showSelected();

		/// The scene, in the ShaderRead state. Null before the first render(), or if it could not be created.
		[[nodiscard]] rhi::TextureHandle texture() const noexcept { return _texture; }
		[[nodiscard]] std::uint32_t width() const noexcept { return _width; }
		[[nodiscard]] std::uint32_t height() const noexcept { return _height; }

	protected:
		void onDraw(const ui::Canvas& canvas) override;
		bool onMousePressed(platform::MouseButton button, const math::Vec2& position) override;
		void onMouseReleased(platform::MouseButton button, const math::Vec2& position) override;
		void onMouseDragged(const math::Vec2& position) override;
		void onMouseMoved(const math::Vec2& position) override;
		bool onMouseWheel(float notches) override;

	private:
		// Whether the camera of the scene is used.
		[[nodiscard]] bool showsGame() const;
		// Gives the texture the size of the widget. Whether there is one.
		bool resize();
		// The camera and the selected node can change at any time: before each use.
		void placeHandles();
		void applyHandles(const math::Vec2& position, bool isDone);

		rhi::Device& _device;
		rhi::Format _format;
		renderer::Renderer& _renderer;
		EditorCamera& _camera;
		SceneEditor& _editor;
		Handles _handles;
		ViewportView _view;	// of the last placeHandles()
		rhi::TextureHandle _texture;
		std::uint32_t _width{ 0 };		// also when its creation failed: tried again at another size only
		std::uint32_t _height{ 0 };
		bool _isNew{ false };			// it was never drawn into: still in the RenderTarget state
		math::Vec2 _mouse{};			// at the last move, while the button is down
		bool _isPlaying{ false };
		bool _isFlying{ false };		// that button is the right one
	};
}

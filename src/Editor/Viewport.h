#pragma once

/// @file
/// Viewport: the panel that shows the scene (ADR-0029, section 8).

#include <cstdint>

#include "Math/Vector.h"
#include "RHI/Format.h"
#include "RHI/Handle.h"
#include "UI/Widget.h"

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

namespace lattice::editor {
	class EditorCamera;

	/// Shows the scene, drawn into a texture as large as the widget.
	///
	/// While the right button of the mouse is down, moving it turns the camera, and the keys at the place of W, A, S, D, E and Q move it
	/// (Z, Q, S, D, E and A on AZERTY), faster with Shift. The wheel moves it forwards and backwards.
	class Viewport final : public ui::Widget {
	public:
		/// @param device must outlive it, as camera.
		/// @param format of the texture: RendererDesc::targetFormat.
		Viewport(rhi::Device& device, rhi::Format format, EditorCamera& camera) noexcept;
		/// Destroys the texture, once the GPU is done with it.
		~Viewport() override;

		/// Moves the camera with the keys that are down, if the right button is. Once per frame.
		/// @param deltaTime in seconds.
		void fly(const platform::Input& input, float deltaTime);

		/// Draws the scene into the texture, at the size that the widget had in the last frame. Before the widgets are drawn.
		/// @param commandList open.
		/// @param deltaTime for the automatic exposure.
		void render(rhi::CommandList& commandList, renderer::Renderer& renderer, float deltaTime);

		/// The scene, in the ShaderRead state. Null before the first render(), or if it could not be created.
		[[nodiscard]] rhi::TextureHandle texture() const noexcept { return _texture; }
		[[nodiscard]] std::uint32_t width() const noexcept { return _width; }
		[[nodiscard]] std::uint32_t height() const noexcept { return _height; }

	protected:
		void onDraw(const ui::Canvas& canvas) override;
		bool onMousePressed(platform::MouseButton button, const math::Vec2& position) override;
		void onMouseDragged(const math::Vec2& position) override;
		bool onMouseWheel(float notches) override;

	private:
		// Gives the texture the size of the widget. Whether there is one.
		bool resize();

		rhi::Device& _device;
		rhi::Format _format;
		EditorCamera& _camera;
		rhi::TextureHandle _texture;
		std::uint32_t _width{ 0 };		// also when its creation failed: tried again at another size only
		std::uint32_t _height{ 0 };
		bool _isNew{ false };			// it was never drawn into: still in the RenderTarget state
		math::Vec2 _mouse{};			// at the last move, while the button is down
	};
}

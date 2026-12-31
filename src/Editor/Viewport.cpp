#include "Viewport.h"

#include <cmath>

#include "EditorCamera.h"
#include "Platform/Input.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Texture.h"
#include "Renderer/Renderer.h"
#include "UI/Canvas.h"
#include "UI/DrawList.h"

namespace lattice::editor {
	namespace {
		constexpr float kSpeed = 4.0f;			// in metres per second
		constexpr float kFaster = 4.0f;			// times, with Shift
		constexpr float kMetresPerNotch = 0.6f;	// of the wheel
	}

	Viewport::Viewport(rhi::Device& device, rhi::Format format, EditorCamera& camera) noexcept
		: _device(device), _format(format), _camera(camera)
	{
	}

	Viewport::~Viewport()
	{
		_device.destroy(_texture);
	}

	void Viewport::fly(const platform::Input& input, float deltaTime)
	{
		using platform::Key;
		if (!isPressed())
			return;
		// 1, 0 or -1 for two keys that go against each other.
		const auto axis = [&input](Key more, Key less) {
			return (input.isKeyDown(more) ? 1.0f : 0.0f) - (input.isKeyDown(less) ? 1.0f : 0.0f);
		};
		const float distance = kSpeed * deltaTime * (input.isKeyDown(Key::LeftShift) ? kFaster : 1.0f);
		_camera.move(math::Vec3(axis(Key::D, Key::A), axis(Key::E, Key::Q), axis(Key::W, Key::S)) * distance);
	}

	bool Viewport::resize()
	{
		const auto width = static_cast<std::uint32_t>(std::lround(rect().width));
		const auto height = static_cast<std::uint32_t>(std::lround(rect().height));
		if (width == _width && height == _height)
			return !_texture.isNull();

		_device.destroy(_texture);	// null the first time: ignored. A frame in flight can still read it.
		_texture = {};
		_width = width;
		_height = height;
		if (width == 0 || height == 0)
			return false;	// before the first frame, or without room

		rhi::TextureDesc desc;
		desc.usage = rhi::TextureUsage::RenderTarget;
		desc.format = _format;
		desc.width = width;
		desc.height = height;
		desc.name = "Viewport";
		_texture = _device.createTexture(desc);	// logs why it fails
		_isNew = true;
		return !_texture.isNull();
	}

	void Viewport::render(rhi::CommandList& commandList, renderer::Renderer& renderer, float deltaTime)
	{
		if (!resize())
			return;
		if (!_isNew)
			commandList.barrier(_texture, rhi::ResourceState::ShaderRead, rhi::ResourceState::RenderTarget);
		_isNew = false;
		renderer.render(commandList, { .color = _texture, .width = _width, .height = _height }, 1.0f, deltaTime, &_camera.camera());
		commandList.barrier(_texture, rhi::ResourceState::RenderTarget, rhi::ResourceState::ShaderRead);
	}

	void Viewport::onDraw(const ui::Canvas& canvas)
	{
		canvas.list.addImage(rect(), _texture);
	}

	bool Viewport::onMousePressed(platform::MouseButton button, const math::Vec2& position)
	{
		_mouse = position;
		return button == platform::MouseButton::Right;
	}

	void Viewport::onMouseDragged(const math::Vec2& position)
	{
		_camera.turn({ position.x - _mouse.x, position.y - _mouse.y });
		_mouse = position;
	}

	bool Viewport::onMouseWheel(float notches)
	{
		_camera.move({ 0.0f, 0.0f, notches * kMetresPerNotch });
		return true;
	}
}

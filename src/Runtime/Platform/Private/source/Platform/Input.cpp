#include "Platform/Input.h"

#include <variant>

#include "LatticeAssert.h"

namespace lattice::platform {

	namespace {
		// Builds one visitor from several lambdas: std::visit calls the one that takes the type
		// held by the variant.
		template<typename... Fs>
		struct Overloaded : Fs... {
			using Fs::operator()...;
		};
		template<typename... Fs>
		Overloaded(Fs...) -> Overloaded<Fs...>;

		// An enum class does not convert to an index by itself: on purpose, so it is explicit.
		std::size_t index(Key key) noexcept
		{
			LATTICE_ASSERT(key < Key::Count, Core, "Key::Count is not a key");
			return static_cast<std::size_t>(key);
		}

		std::size_t index(MouseButton button) noexcept
		{
			LATTICE_ASSERT(button < MouseButton::Count, Core, "MouseButton::Count is not a button");
			return static_cast<std::size_t>(button);
		}
	}

	void Input::beginFrame() noexcept
	{
		// Only what is "this frame": held keys, held buttons and the position stay.
		_keysPressed.fill(false);
		_keysReleased.fill(false);
		_buttonsPressed.fill(false);
		_buttonsReleased.fill(false);
		_mouseDelta = {};
		_wheelDelta = 0.0f;
	}

	void Input::apply(const Event& event) noexcept
	{
		std::visit(Overloaded{
			[this](const KeyPressed& pressed) {
				if (pressed.key == Key::Unknown)
					return;
				const std::size_t i = index(pressed.key);
				// A repeat is never a press; nor is a press of a key already down.
				if (!pressed.repeat && !_keysDown[i])
					_keysPressed[i] = true;
				_keysDown[i] = true;
			},
			[this](const KeyReleased& released) {
				if (released.key == Key::Unknown)
					return;
				const std::size_t i = index(released.key);
				// Releasing a key that is not down is ignored (it was already released by a focus loss).
				if (_keysDown[i]) {
					_keysDown[i] = false;
					_keysReleased[i] = true;
				}
			},
			[this](const MouseButtonPressed& pressed) {
				const std::size_t i = index(pressed.button);
				if (!_buttonsDown[i])
					_buttonsPressed[i] = true;
				_buttonsDown[i] = true;
			},
			[this](const MouseButtonReleased& released) {
				const std::size_t i = index(released.button);
				if (_buttonsDown[i]) {
					_buttonsDown[i] = false;
					_buttonsReleased[i] = true;
				}
			},
			[this](const MouseMoved& moved) {
				const math::Vec2 position{moved.x, moved.y};
				// The first move only sets the position: a delta from an unknown position would jerk.
				if (_mousePositionKnown) {
					_mouseDelta.x += position.x - _mousePosition.x;
					_mouseDelta.y += position.y - _mousePosition.y;
				}
				_mousePosition = position;
				_mousePositionKnown = true;
			},
			[this](const MouseWheel& wheel) {
				_wheelDelta += wheel.delta;
			},
			[this](const WindowFocusChanged& focus) {
				if (focus.focused)
					return;
				// Otherwise a key held during an Alt+Tab would stay down forever.
				for (std::size_t i = 0; i < keyCount; ++i) {
					if (_keysDown[i]) {
						_keysDown[i] = false;
						_keysReleased[i] = true;
					}
				}
				for (std::size_t i = 0; i < mouseButtonCount; ++i) {
					if (_buttonsDown[i]) {
						_buttonsDown[i] = false;
						_buttonsReleased[i] = true;
					}
				}
				// The cursor will come back somewhere else.
				_mousePositionKnown = false;
			},
			// Window, DPI and text events: not input state.
			[](const auto&) {},
		}, event);
	}

	bool Input::isKeyDown(Key key) const noexcept
	{
		return _keysDown[index(key)];
	}

	bool Input::wasKeyPressed(Key key) const noexcept
	{
		return _keysPressed[index(key)];
	}

	bool Input::wasKeyReleased(Key key) const noexcept
	{
		return _keysReleased[index(key)];
	}

	bool Input::isMouseButtonDown(MouseButton button) const noexcept
	{
		return _buttonsDown[index(button)];
	}

	bool Input::wasMouseButtonPressed(MouseButton button) const noexcept
	{
		return _buttonsPressed[index(button)];
	}

	bool Input::wasMouseButtonReleased(MouseButton button) const noexcept
	{
		return _buttonsReleased[index(button)];
	}

	math::Vec2 Input::mousePosition() const noexcept
	{
		return _mousePosition;
	}

	math::Vec2 Input::mouseDelta() const noexcept
	{
		return _mouseDelta;
	}

	float Input::wheelDelta() const noexcept
	{
		return _wheelDelta;
	}

}

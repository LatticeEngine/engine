#include "UI/Interface.h"

#include <variant>

namespace lattice::ui {
	bool Interface::handle(const platform::Event& event)
	{
		if (const auto* moved = std::get_if<platform::MouseMoved>(&event))
		{
			_mouse = { moved->x, moved->y };
			updateHovered();
			if (_pressed != nullptr)
				_pressed->onMouseDragged(_mouse);
			return false;
		}
		if (const auto* pressed = std::get_if<platform::MouseButtonPressed>(&event))
			return press(pressed->button);
		if (const auto* released = std::get_if<platform::MouseButtonReleased>(&event))
		{
			if (_pressed == nullptr || released->button != _button)
				return false;	// it went down on the scene
			release();
			return true;
		}
		if (const auto* wheel = std::get_if<platform::MouseWheel>(&event))
			return turnWheel(wheel->delta);

		if (const auto* down = std::get_if<platform::KeyPressed>(&event))
		{
			keepModifier(down->key, true);
			return pressKey(down->key);
		}
		if (const auto* up = std::get_if<platform::KeyReleased>(&event))
		{
			keepModifier(up->key, false);
			return false;	// the game may have heard it go down, before a click gave the keyboard to a widget
		}
		if (const auto* typed = std::get_if<platform::TextInput>(&event))
		{
			checkFocus();
			return _focused != nullptr && _focused->onTextInput(typed->codepoint);
		}

		if (const auto* window = std::get_if<platform::WindowFocusChanged>(&event); window != nullptr && !window->focused)
		{
			forgetMouse();
			_control = _shift = _alt = false;	// they can go up in another window
		}
		return false;
	}

	void Interface::arrange(const math::Vec2& size)
	{
		_root.measure();
		_root.arrange({ 0.0f, 0.0f, size.x, size.y });
		updateHovered();
		checkFocus();
	}

	platform::Cursor Interface::cursor() const noexcept
	{
		const Widget* const widget = _pressed != nullptr ? _pressed : _hovered;
		return widget != nullptr ? widget->cursor() : platform::Cursor::Arrow;
	}

	bool Interface::turnWheel(float notches)
	{
		for (Widget* widget = _hovered; widget != nullptr; widget = widget->parent())
			if (widget->onMouseWheel(notches))
				return true;
		return false;
	}

	bool Interface::pressKey(platform::Key key)
	{
		checkFocus();
		if (_focused == nullptr || !_focused->onKeyPressed(key, { .control = _control && !_alt, .shift = _shift }))
			return false;
		if (key == platform::Key::Escape)
			focus(nullptr);
		return true;
	}

	void Interface::keepModifier(platform::Key key, bool isDown) noexcept
	{
		using platform::Key;
		if (key == Key::LeftControl || key == Key::RightControl)
			_control = isDown;
		else if (key == Key::LeftShift || key == Key::RightShift)
			_shift = isDown;
		else if (key == Key::LeftAlt || key == Key::RightAlt)
			_alt = isDown;
	}

	void Interface::focus(Widget* widget) noexcept
	{
		if (_focused != nullptr)
			_focused->_focused = false;
		_focused = widget;
		if (_focused != nullptr)
			_focused->_focused = true;
	}

	void Interface::checkFocus() noexcept
	{
		for (const Widget* widget = _focused; widget != nullptr; widget = widget->parent())
			if (!widget->isVisible())
			{
				focus(nullptr);
				return;
			}
	}

	void Interface::forgetMouse()
	{
		if (_pressed != nullptr)
			_pressed->_pressed = false;
		_pressed = nullptr;
		_mouse = kNowhere;
		updateHovered();
	}

	void Interface::updateHovered()
	{
		Widget* hovered = _root.widgetAt(_mouse);
		if (_pressed != nullptr)
			hovered = _pressed->rect().contains(_mouse) ? _pressed : nullptr;

		setHovered(_hovered, false);
		_hovered = hovered;
		setHovered(_hovered, true);
	}

	void Interface::setHovered(Widget* widget, bool hovered) noexcept
	{
		for (; widget != nullptr; widget = widget->parent())
			widget->_hovered = hovered;
	}

	bool Interface::press(platform::MouseButton button)
	{
		if (_pressed != nullptr)
			return true;	// one button at a time: the others do nothing

		for (Widget* widget = _hovered; widget != nullptr; widget = widget->parent())
			if (widget->onMousePressed(button, _mouse))
			{
				_pressed = widget;
				_pressed->_pressed = true;
				_button = button;
				focus(widget->wantsKeyboard() ? widget : nullptr);
				updateHovered();
				return true;
			}
		focus(nullptr);	// the click is for the game: the keys are too
		return false;
	}

	void Interface::release()
	{
		Widget* const widget = _pressed;
		widget->_pressed = false;
		_pressed = nullptr;	// before the widget hears of it: what it does can change everything
		updateHovered();
		widget->onMouseReleased(_button, _mouse);
	}
}

#include "UI/Interface.h"

#include <variant>

namespace lattice::ui {
	bool Interface::handle(const platform::Event& event)
	{
		if (const auto* moved = std::get_if<platform::MouseMoved>(&event))
		{
			_mouse = { moved->x, moved->y };
			updateHovered();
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
		if (const auto* focus = std::get_if<platform::WindowFocusChanged>(&event); focus != nullptr && !focus->focused)
			forgetMouse();
		return false;
	}

	void Interface::arrange(const math::Vec2& size)
	{
		_root.measure();
		_root.arrange({ 0.0f, 0.0f, size.x, size.y });
		updateHovered();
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
				updateHovered();
				return true;
			}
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

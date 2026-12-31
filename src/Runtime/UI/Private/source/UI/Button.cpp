#include "UI/Button.h"

#include "UI/Canvas.h"
#include "UI/DrawList.h"
#include "UI/Stack.h"

namespace lattice::ui {
	Button::Button(const Font& font, std::string text, std::function<void()> onClick, const ButtonStyle& style)
		: _onClick(std::move(onClick)), _style(style)
	{
		// The row only gives its padding.
		_text = &addChild<Row>(StackSpace{ .padding = style.padding }).addChild<Text>(font, std::move(text), style.text);
	}

	void Button::onDraw(const Canvas& canvas)
	{
		math::Vec4 color = _on ? _style.on : _style.color;
		if (isHovered())
			color = isPressed() ? _style.pressed : _style.hovered;
		canvas.list.addRect(rect(), color);
	}

	bool Button::onMousePressed(platform::MouseButton button, const math::Vec2& /*position*/)
	{
		return button == platform::MouseButton::Left;
	}

	void Button::onMouseReleased(platform::MouseButton /*button*/, const math::Vec2& position)
	{
		if (!rect().contains(position) || !_onClick)
			return;
		const std::function<void()> onClick = _onClick;	// a copy: it can call setOnClick
		onClick();
	}
}

#include "Tabs.h"

#include <utility>

#include "EditorStyle.h"
#include "UI/Button.h"
#include "UI/Panel.h"

namespace lattice::editor {
	Tabs::Tabs(const ui::Font& font)
		: _font(font), _titles(&addChild<ui::Panel>(grey(0.155f)).addChild<ui::Row>(ui::StackSpace{ .padding = 2.0f, .between = 2.0f })), _place(&addChild<ui::Widget>())
	{
		_place->setFilling(true);
	}

	ui::Widget& Tabs::add(std::string title)
	{
		const std::size_t tab = _buttons.size();
		ui::ButtonStyle style = buttonStyle();
		style.color = grey(0.155f);
		_buttons.push_back(&_titles->addChild<ui::Button>(_font, std::move(title), [this, tab] { show(tab); }, style));
		ui::Widget& panel = _place->addChild<ui::Widget>();
		show(_shown);
		return panel;
	}

	void Tabs::show(std::size_t tab)
	{
		_shown = tab;
		for (std::size_t i = 0; i < _buttons.size(); ++i)
		{
			_buttons[i]->setOn(i == tab);
			_place->children()[i]->setVisible(i == tab);
		}
	}

	bool isShown(const ui::Widget& widget) noexcept
	{
		for (const ui::Widget* each = &widget; each != nullptr; each = each->parent())
			if (!each->isVisible())
				return false;
		return true;
	}
}

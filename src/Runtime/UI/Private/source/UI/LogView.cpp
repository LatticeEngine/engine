#include "UI/LogView.h"

#include <cstddef>
#include <string>
#include <utility>

#include "UI/Button.h"
#include "UI/Stack.h"
#include "UI/TextField.h"

namespace lattice::ui {
	namespace {
		constexpr std::array<const char*, 4> kLevelNames{ "Debug", "Info", "Warnings", "Errors" };
		constexpr auto kLastCategory = logging::Category::Asset;
	}

	LogView::LogView(const Font& font, std::shared_ptr<const logging::LogHistory> history, const LogStyle& style)
	{
		ButtonStyle button;
		button.text.size = style.size;
		button.padding = 4.0f;
		TextFieldStyle field;
		field.text.size = style.size;
		field.padding = 4.0f;

		auto& column = addChild<Column>(StackSpace{ .padding = 6.0f, .between = 6.0f });
		auto& filters = column.addChild<Row>(StackSpace{ .between = 4.0f });
		for (std::size_t i = 0; i < kLevelButtons; ++i)
			_levels[i] = &filters.addChild<Button>(font, kLevelNames[i], [this, i] { toggleLevel(i); }, button);
		_category = &filters.addChild<Button>(font, "", [this] { nextCategory(); }, button);
		_text = &filters.addChild<TextField>(font, "Search", [this](const std::string& text) {
			LogFilter filter = _lines->filter();
			filter.text = text;
			_lines->setFilter(std::move(filter));
		}, field);
		_text->setFilling(true);
		_lines = &column.addChild<LogLines>(font, std::move(history), style);
		_lines->setFilling(true);
		updateButtons();
	}

	void LogView::toggleLevel(std::size_t button)
	{
		LogFilter filter = _lines->filter();
		const bool shown = !filter.levels[button];
		filter.levels[button] = shown;
		if (button == kLevelButtons - 1)
			filter.levels[button + 1] = shown;	// Critical, with the errors
		_lines->setFilter(std::move(filter));
		updateButtons();
	}

	void LogView::nextCategory()
	{
		LogFilter filter = _lines->filter();
		if (!filter.category)
			filter.category = logging::Category{};
		else if (*filter.category == kLastCategory)
			filter.category.reset();
		else
			filter.category = static_cast<logging::Category>(static_cast<int>(*filter.category) + 1);
		_lines->setFilter(std::move(filter));
		updateButtons();
	}

	void LogView::updateButtons()
	{
		const LogFilter& filter = _lines->filter();
		for (std::size_t i = 0; i < kLevelButtons; ++i)
			_levels[i]->setOn(filter.levels[i]);
		_category->setText(filter.category ? std::string(toString(*filter.category)) : "All categories");
		_category->setOn(filter.category.has_value());
	}
}

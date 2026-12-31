#include "Inspector.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

#include "Asset/SceneConversion.h"
#include "EditorStyle.h"
#include "Math/MathsGeneral.h"
#include "Math/Quaternion.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "SceneEditor.h"
#include "UI/Button.h"
#include "UI/CheckBox.h"
#include "UI/Menu.h"
#include "UI/NumberField.h"
#include "UI/Panel.h"
#include "UI/ScrollArea.h"
#include "UI/Stack.h"
#include "UI/Text.h"
#include "UI/TextField.h"

namespace lattice::editor {
	namespace {
		constexpr float kLabelWidth = 112.0f;

		// The name of a field: all of them have the same width, so that the values are under each other.
		class Label final : public ui::Text {
		public:
			Label(const ui::Font& font, std::string text) : Text(font, std::move(text), textStyle(0.68f)) { setClipped(true); }

		protected:
			math::Vec2 onMeasure() override { return { kLabelWidth, Text::onMeasure().y }; }
		};

		// A square of the colour that a field holds.
		class Swatch final : public ui::Widget {
		public:
			explicit Swatch(ui::Panel*& panel) { panel = &addChild<ui::Panel>(math::Vec4(0.0f, 0.0f, 0.0f, 1.0f)); }

		protected:
			math::Vec2 onMeasure() override
			{
				Widget::onMeasure();
				return { 20.0f, 20.0f };
			}
		};

		// How many numbers a value has, 0 if it is not made of numbers.
		std::size_t numberCount(const scene::FieldValue& value)
		{
			return std::visit([](const auto& held) -> std::size_t {
				using V = std::remove_cvref_t<decltype(held)>;
				if constexpr (std::is_same_v<V, std::int32_t> || std::is_same_v<V, std::uint32_t> || std::is_same_v<V, float>)
					return 1;
				else if constexpr (std::is_same_v<V, math::Vec2> || std::is_same_v<V, math::Vec3> || std::is_same_v<V, math::Vec4>)
					return V::dims;
				else
					return 0;
			}, value);
		}

		double numberAt(const scene::FieldValue& value, std::size_t index)
		{
			return std::visit([index](const auto& held) -> double {
				using V = std::remove_cvref_t<decltype(held)>;
				if constexpr (std::is_same_v<V, std::int32_t> || std::is_same_v<V, std::uint32_t> || std::is_same_v<V, float>)
					return static_cast<double>(held);
				else if constexpr (std::is_same_v<V, math::Vec2> || std::is_same_v<V, math::Vec3> || std::is_same_v<V, math::Vec4>)
					return static_cast<double>(held[index]);
				else
					return 0.0;
			}, value);
		}

		// The same value with another number at this place.
		scene::FieldValue withNumber(scene::FieldValue value, std::size_t index, double number)
		{
			std::visit([index, number](auto& held) {
				using V = std::remove_cvref_t<decltype(held)>;
				if constexpr (std::is_same_v<V, std::int32_t> || std::is_same_v<V, std::uint32_t> || std::is_same_v<V, float>)
					held = static_cast<V>(number);
				else if constexpr (std::is_same_v<V, math::Vec2> || std::is_same_v<V, math::Vec3> || std::is_same_v<V, math::Vec4>)
					held[index] = static_cast<float>(number);
			}, value);
			return value;
		}

		// Whether two rotations are the same, up to rounding.
		bool isSame(const math::Quat& a, const math::Quat& b)
		{
			return std::abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w) > 0.9999995f;
		}
	}

	Inspector::Inspector(const ui::Font& font, SceneEditor& editor, ui::Menu& menu, AssetNames assetNames)
		: _font(font), _editor(editor), _menu(menu), _assetNames(std::move(assetNames)), _area(&addChild<ui::ScrollArea>())
	{
	}

	std::string Inspector::label(std::string_view name)
	{
		std::string text;
		for (const char character : name)
		{
			const auto letter = static_cast<unsigned char>(character);
			if (text.empty())
				text += static_cast<char>(std::toupper(letter));
			else if (std::isupper(letter))
			{
				text += ' ';
				text += static_cast<char>(std::tolower(letter));
			}
			else
				text += character;
		}
		return text;
	}

	ui::Widget* Inspector::row(std::size_t component, std::string_view field) noexcept
	{
		for (const Row& each : _rows)
			if (each.component == component && each.field == field)
				return each.widget;
		return nullptr;
	}

	void Inspector::set(std::size_t component, const std::string& field, const scene::FieldValue& value, bool isDone)
	{
		_editor.setField(_shown, component, field, value, isDone);
	}

	void Inspector::update()
	{
		if (_version != _editor.version() || _shown != _editor.selected())
			rebuild();
		scene::Node* const node = _editor.scene().findById(_shown);
		if (node == nullptr)
			return;

		// The values change too: an undo, the mouse in the viewport, a setter that changes two of them.
		const std::vector<scene::Component*> components = SceneEditor::componentsOf(*node);
		std::optional<std::size_t> described;
		scene::Fields fields;
		for (const Row& each : _rows)
		{
			if (each.component >= components.size())
				continue;
			if (described != each.component)
			{
				fields = {};
				components[each.component]->describe(fields);
				described = each.component;
			}
			if (const scene::Field* const field = fields.find(each.field))
				each.show(*field);
		}
	}

	void Inspector::rebuild()
	{
		if (_shown != _editor.selected())
			_area->scrollToTop();
		_version = _editor.version();
		_shown = _editor.selected();
		_rows.clear();
		_area->content().removeChildren();
		scene::Node* const node = _editor.selectedNode();
		auto& column = _area->content().addChild<ui::Column>(ui::StackSpace{ .padding = 8.0f, .between = 4.0f });
		if (node == nullptr)
		{
			column.addChild<ui::Text>(_font, "Select a node", textStyle(0.45f));
			return;
		}

		addHeader(column);
		const std::size_t count = SceneEditor::componentsOf(*node).size();
		for (std::size_t i = 0; i < count; ++i)
			addComponent(column, i);
		column.addChild<ui::Button>(_font, "Add a component", [this] { openComponentMenu(); }, buttonStyle());
	}

	void Inspector::addHeader(ui::Column& column)
	{
		scene::Node& node = *_editor.selectedNode();
		auto& row = column.addChild<ui::Row>(ui::StackSpace{ .between = 8.0f });
		row.addChild<ui::CheckBox>(node.activeSelf(), [this](bool on) { _editor.setActive(_shown, on); });
		auto& name = row.addChild<ui::TextField>(_font, "Name", nullptr, fieldStyle());
		name.setFilling(true);
		name.setText(node.name());
		name.setOnDone([this, id = _shown](const std::string& text) { _editor.rename(id, text); });
	}

	void Inspector::addComponent(ui::Column& column, std::size_t index)
	{
		scene::Component& component = *SceneEditor::componentsOf(*_editor.selectedNode())[index];
		const scene::ComponentType* const type = _editor.types().find(component);
		const auto* const unknown = dynamic_cast<const asset::UnknownComponent*>(&component);
		const std::string name = type != nullptr ? type->name : unknown != nullptr ? unknown->data().type : "Component";

		auto& title = column.addChild<ui::Panel>(grey(0.17f)).addChild<ui::Row>(ui::StackSpace{ .padding = 2.0f });
		title.addChild<ui::Row>(ui::StackSpace{ .padding = 4.0f }).addChild<ui::Text>(_font, name, ui::TextStyle{ .size = 14.0f });
		title.addChild<ui::Widget>().setFilling(true);
		title.addChild<ui::Button>(_font, "Remove", [this, index] { _editor.removeComponent(_shown, index); }, buttonStyle());

		if (unknown != nullptr)
		{
			column.addChild<ui::Text>(_font, "Its code is not loaded: kept as it is", textStyle(0.45f));
			return;
		}
		scene::Fields fields;
		component.describe(fields);
		for (const scene::Field& field : fields.all())
			addField(column, index, field);
	}

	void Inspector::addField(ui::Column& column, std::size_t component, const scene::Field& field)
	{
		auto& row = column.addChild<ui::Row>(ui::StackSpace{ .between = 4.0f });
		row.addChild<Label>(_font, label(field.name()));

		std::function<void(const scene::Field&)> show;
		if (std::holds_alternative<bool>(field.value()))
		{
			auto& box = row.addChild<ui::CheckBox>(false, [this, component, name = field.name()](bool on) { set(component, name, on); });
			box.setFilling(true);
			show = [&box](const scene::Field& shown) { box.setOn(std::get<bool>(shown.value())); };
		}
		else if (std::holds_alternative<math::Quat>(field.value()))
			show = addRotation(row, component, field);
		else if (std::holds_alternative<std::string>(field.value()))
			show = addText(row, component, field);
		else
			show = addNumbers(row, component, field);
		show(field);
		_rows.push_back({ component, field.name(), &row, std::move(show) });
	}

	std::function<void(const scene::Field&)> Inspector::addNumbers(ui::Widget& row, std::size_t component, const scene::Field& field)
	{
		const bool isAngle = field.isAngle();
		const bool isWhole = std::holds_alternative<std::int32_t>(field.value()) || std::holds_alternative<std::uint32_t>(field.value());
		const auto toShown = [isAngle](double value) { return isAngle ? math::toDegrees(value) : value; };
		const auto toKept = [isAngle](double value) { return isAngle ? math::toRadians(value) : value; };

		ui::NumberRange range;
		range.isWhole = isWhole;
		range.step = isAngle ? 0.5 : isWhole ? 0.1 : 0.01;
		if (std::holds_alternative<std::int32_t>(field.value()))
		{
			range.min = std::numeric_limits<std::int32_t>::min();
			range.max = std::numeric_limits<std::int32_t>::max();
		}
		else if (std::holds_alternative<std::uint32_t>(field.value()))
		{
			range.min = 0.0;
			range.max = std::numeric_limits<std::uint32_t>::max();
		}
		range.min = std::max(range.min, toShown(field.lowest()));
		range.max = std::min(range.max, toShown(field.highest()));
		if (range.max - range.min <= 2.0 && !isWhole)
			range.step = 0.004;	// the whole range in a few hundred pixels

		// What the numbers are changed from: the last value shown.
		const auto current = std::make_shared<scene::FieldValue>(field.value());
		std::vector<ui::NumberField*> numbers;
		for (std::size_t i = 0; i < numberCount(field.value()); ++i)
		{
			auto& number = row.addChild<ui::NumberField>(_font, 0.0, range, [this, component, name = field.name(), current, toKept, i](double value, bool isDone) {
				*current = withNumber(*current, i, toKept(value));
				set(component, name, *current, isDone);
			}, fieldStyle());
			number.setFilling(true);
			numbers.push_back(&number);
		}

		ui::Panel* swatch = nullptr;
		if (field.isColor())
			row.addChild<Swatch>(swatch);
		return [numbers, current, toShown, swatch](const scene::Field& shown) {
			*current = shown.value();
			for (std::size_t i = 0; i < numbers.size(); ++i)
				numbers[i]->setValue(toShown(numberAt(shown.value(), i)));
			if (swatch != nullptr)
				swatch->setColor(math::Vec4(static_cast<float>(numberAt(shown.value(), 0)), static_cast<float>(numberAt(shown.value(), 1)),
					static_cast<float>(numberAt(shown.value(), 2)), 1.0f));
		};
	}

	std::function<void(const scene::Field&)> Inspector::addRotation(ui::Widget& row, std::size_t component, const scene::Field& field)
	{
		// The angles as they are shown, in degrees. Several ones make the same rotation: they stay as the user left them while they still
		// make the one of the component.
		const auto angles = std::make_shared<std::array<double, 3>>();
		const auto rotation = [](const std::array<double, 3>& degrees) {
			return math::Quat::fromEuler(static_cast<float>(math::toRadians(degrees[0])), static_cast<float>(math::toRadians(degrees[1])),
				static_cast<float>(math::toRadians(degrees[2])));
		};
		std::array<ui::NumberField*, 3> numbers{};
		for (std::size_t i = 0; i < 3; ++i)
		{
			numbers[i] = &row.addChild<ui::NumberField>(_font, 0.0, ui::NumberRange{ .step = 0.5 }, [this, component, name = field.name(), angles, rotation, i](double value, bool isDone) {
				(*angles)[i] = value;
				set(component, name, rotation(*angles), isDone);
			}, fieldStyle());
			numbers[i]->setFilling(true);
		}
		return [numbers, angles, rotation](const scene::Field& shown) {
			const math::Quat& kept = std::get<math::Quat>(shown.value());
			if (!isSame(rotation(*angles), kept))
			{
				const math::Vec3 euler = kept.toEuler();
				for (std::size_t i = 0; i < 3; ++i)
					(*angles)[i] = math::toDegrees(static_cast<double>(euler[i]));
			}
			for (std::size_t i = 0; i < 3; ++i)
				numbers[i]->setValue((*angles)[i]);
		};
	}

	std::function<void(const scene::Field&)> Inspector::addText(ui::Widget& row, std::size_t component, const scene::Field& field)
	{
		if (!field.choices().empty())
		{
			auto& button = row.addChild<ui::Button>(_font, "", nullptr, buttonStyle());
			button.setFilling(true);
			button.setOnClick([this, &button, component, name = field.name(), choices = field.choices()] {
				_menu.open({ button.rect().x, button.rect().y + button.rect().height }, choices, [this, component, name, choices](std::size_t line) {
					set(component, name, choices[line]);
				});
			});
			return [&button](const scene::Field& shown) { button.setText(std::get<std::string>(shown.value())); };
		}

		auto& text = row.addChild<ui::TextField>(_font, field.asset() == scene::FieldAsset::None ? "" : "None", nullptr, fieldStyle());
		text.setFilling(true);
		text.setOnDone([this, component, name = field.name()](const std::string& typed) { set(component, name, typed); });
		if (field.asset() != scene::FieldAsset::None)
		{
			auto& button = row.addChild<ui::Button>(_font, "...", nullptr, buttonStyle());
			button.setOnClick([this, &button, component, name = field.name(), asset = field.asset()] {
				std::vector<std::string> names = _assetNames ? _assetNames(asset) : std::vector<std::string>();
				names.insert(names.begin(), "None");
				_menu.open({ button.rect().x, button.rect().y + button.rect().height }, names, [this, component, name, names](std::size_t line) {
					set(component, name, line == 0 ? std::string() : names[line]);
				});
			});
		}
		return [&text](const scene::Field& shown) {
			const std::string& value = std::get<std::string>(shown.value());
			if (!text.isFocused() && text.text() != value)
				text.setText(value);
		};
	}

	void Inspector::openComponentMenu()
	{
		std::vector<std::string> names;
		for (const scene::ComponentType& type : _editor.types().all())
			names.push_back(type.name);
		const ui::Widget& last = *_area->content().children()[0]->children().back();	// the button
		_menu.open({ last.rect().x, last.rect().y + last.rect().height }, names, [this, id = _shown, names](std::size_t line) {
			_editor.addComponent(id, names[line]);
		});
	}
}

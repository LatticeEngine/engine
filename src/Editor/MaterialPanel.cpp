#include "MaterialPanel.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

#include "Asset/AssetManager.h"
#include "EditorStyle.h"
#include "Inspector.h"
#include "MaterialPreview.h"
#include "Renderer/Material.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/Renderer.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "SceneEditor.h"
#include "UI/Button.h"
#include "UI/CheckBox.h"
#include "UI/Menu.h"
#include "UI/NumberField.h"
#include "UI/ScrollArea.h"
#include "UI/Stack.h"
#include "UI/Text.h"

namespace lattice::editor {
	namespace {
		constexpr std::string_view kExtension = ".lmaterial";

		class Label final : public ui::Text {
		public:
			Label(const ui::Font& font, std::string text) : Text(font, std::move(text), textStyle(0.68f)) { setClipped(true); }

		protected:
			math::Vec2 onMeasure() override { return { 112.0f, Text::onMeasure().y }; }
		};

		std::size_t countOf(const scene::FieldValue& value)
		{
			return std::visit([](const auto& held) -> std::size_t {
				using V = std::remove_cvref_t<decltype(held)>;
				if constexpr (std::is_same_v<V, float>)
					return 1;
				else if constexpr (std::is_same_v<V, math::Vec2> || std::is_same_v<V, math::Vec3> || std::is_same_v<V, math::Vec4>)
					return V::dims;
				else
					return 0;
			}, value);
		}

		// The place of one of the numbers of a value.
		float& numberOf(scene::FieldValue& value, std::size_t index)
		{
			static float none = 0.0f;
			return std::visit([index](auto& held) -> float& {
				using V = std::remove_cvref_t<decltype(held)>;
				if constexpr (std::is_same_v<V, float>)
					return held;
				else if constexpr (std::is_same_v<V, math::Vec2> || std::is_same_v<V, math::Vec3> || std::is_same_v<V, math::Vec4>)
					return held[index];
				else
					return none;	// countOf() is 0: never asked
			}, value);
		}

		bool isImage(std::string_view file)
		{
			return std::ranges::any_of(std::array<std::string_view, 5>{ ".png", ".jpg", ".jpeg", ".tga", ".bmp" }, [file](std::string_view extension) { return file.ends_with(extension); });
		}

		// Calls visit(object) for each object of the scene, even one that is off.
		template<typename Visit>
		void forEachObject(scene::Node& parent, const Visit& visit)
		{
			for (std::size_t i = 0; i < parent.childCount(); ++i)
			{
				for (renderer::MeshComponent* const object : parent.child(i).getComponents<renderer::MeshComponent>())
					visit(*object);
				forEachObject(parent.child(i), visit);
			}
		}
	}

	MaterialPanel::MaterialPanel(const ui::Font& font, Context context) : _font(font), _context(std::move(context))
	{
		auto& column = addChild<ui::Column>();
		_preview = &column.addChild<MaterialPreview>(_context.device, _context.format, _context.assets.folder());
		_area = &column.addChild<ui::ScrollArea>();
		_area->setFilling(true);
	}

	void MaterialPanel::open(const std::string& name)
	{
		std::optional<asset::MaterialData> data = asset::loadMaterialFile(_context.assets.folder() / pathOf(name));
		if (!data)
			return;	// logged
		// Loaded for a moment, to know all that its surface has. The file only has what someone gave.
		const renderer::MaterialAsset loaded = _context.assets.findMaterial(name);
		const renderer::Material* const material = _context.renderer.material(loaded.material);
		if (material == nullptr)
			return;	// logged
		std::vector<asset::FieldData> values;
		for (const renderer::NamedValue& value : material->namedValues())
			values.push_back({ value.name, std::visit([](const auto& held) { return scene::FieldValue(held); }, value.value) });
		_textures = material->textureNames();
		data->values = std::move(values);

		_name = name;
		_data = std::move(*data);
		_before.reset();
		_preview->show(name);
		_isOld = true;
	}

	void MaterialPanel::create()
	{
		const std::vector<std::string> files = _context.files();
		std::string name = std::format("Material{}", kExtension);
		for (int i = 2; std::ranges::find(files, name) != files.end(); ++i)
			name = std::format("Material{}{}", i, kExtension);
		asset::MaterialData data;
		data.values = { { "baseColor", math::Vec4(0.8f, 0.8f, 0.8f, 1.0f) }, { "roughness", 0.5f } };
		if (_context.write(name, data))
			open(name);
	}

	void MaterialPanel::change(asset::MaterialData data, bool isDone)
	{
		if (_name.empty())
			return;
		if (!_before)
			_before = _data;
		_data = std::move(data);
		if (!isDone)
		{
			apply(_name, _data, false);
			return;
		}
		const asset::MaterialData before = *std::exchange(_before, std::nullopt);
		apply(_name, _data, true);
		if (before == _data)
			return;
		_context.editor.addChange(std::format("Change {}", _name), [this, name = _name, before] { apply(name, before, true); },
			[this, name = _name, after = _data] { apply(name, after, true); });
	}

	void MaterialPanel::apply(const std::string& name, const asset::MaterialData& data, bool isWritten)
	{
		if (isWritten)
			_context.write(name, data);	// the log says if it could not: the change is still seen
		if (!_context.assets.updateMaterial(name, data) && isWritten)
		{
			// It must be made again, from its file: all the objects let it go first.
			std::vector<renderer::MeshComponent*> objects;
			forEachObject(_context.editor.scene().root(), [&](renderer::MeshComponent& object) {
				if (object.materialName() == name)
					objects.push_back(&object);
			});
			for (renderer::MeshComponent* const object : objects)
				object->setMaterialName({});
			_context.assets.collectUnused();
			for (renderer::MeshComponent* const object : objects)
				object->setMaterialName(name);
			if (name == _name)
				_preview->show(name);
		}
		if (name != _name)
			return;
		_preview->update(data);
		_data = data;
		_isOld = _isOld || isWritten;
	}

	void MaterialPanel::update()
	{
		if (!std::exchange(_isOld, false))
			return;
		rebuild();
	}

	void MaterialPanel::rebuild()
	{
		_area->content().removeChildren();
		auto& column = _area->content().addChild<ui::Column>(ui::StackSpace{ .padding = 8.0f, .between = 4.0f });
		auto& row = column.addChild<ui::Row>(ui::StackSpace{ .between = 4.0f });
		auto& choose = row.addChild<ui::Button>(_font, _name.empty() ? "Choose a material" : _name, nullptr, buttonStyle());
		choose.setFilling(true);
		choose.setOnClick([this, &choose] {
			std::vector<std::string> names = _context.files();
			std::erase_if(names, [](const std::string& file) { return !file.ends_with(kExtension); });
			_context.menu.open({ choose.rect().x, choose.rect().y + choose.rect().height }, names, [this, names](std::size_t line) { open(names[line]); });
		});
		row.addChild<ui::Button>(_font, "New", [this] { create(); }, buttonStyle());
		if (_name.empty())
			return;

		column.addChild<ui::Text>(_font, std::format("Surface: {}", _data.surface), textStyle(0.45f));
		for (std::size_t i = 0; i < _data.values.size(); ++i)
			addNumbers(column, i);
		for (const std::string& texture : _textures)
			addImage(column, texture);

		const auto addBox = [&](const char* text, bool asset::MaterialData::* member) {
			auto& line = column.addChild<ui::Row>(ui::StackSpace{ .between = 4.0f });
			line.addChild<Label>(_font, text);
			line.addChild<ui::CheckBox>(_data.*member, [this, member](bool on) {
				asset::MaterialData data = _data;
				data.*member = on;
				change(std::move(data));
			});
		};
		addBox("Two sided", &asset::MaterialData::twoSided);
		addBox("With holes", &asset::MaterialData::masked);
		if (_data.masked)
		{
			auto& line = column.addChild<ui::Row>(ui::StackSpace{ .between = 4.0f });
			line.addChild<Label>(_font, "Holes below");
			line.addChild<ui::NumberField>(_font, _data.alphaCutoff, ui::NumberRange{ .min = 0.0, .max = 1.0, .step = 0.004 }, [this](double value, bool isDone) {
				asset::MaterialData data = _data;
				data.alphaCutoff = static_cast<float>(value);
				change(std::move(data), isDone);
			}, fieldStyle()).setFilling(true);
		}
	}

	void MaterialPanel::addNumbers(ui::Column& column, std::size_t value)
	{
		auto& row = column.addChild<ui::Row>(ui::StackSpace{ .between = 4.0f });
		row.addChild<Label>(_font, Inspector::label(_data.values[value].name));
		for (std::size_t i = 0; i < countOf(_data.values[value].value); ++i)
			row.addChild<ui::NumberField>(_font, numberOf(_data.values[value].value, i), ui::NumberRange{ .step = 0.004 }, [this, value, i](double number, bool isDone) {
				if (value >= _data.values.size())
					return;
				asset::MaterialData data = _data;
				numberOf(data.values[value].value, i) = static_cast<float>(number);
				change(std::move(data), isDone);
			}, fieldStyle()).setFilling(true);
	}

	void MaterialPanel::addImage(ui::Column& column, const std::string& texture)
	{
		const auto used = std::ranges::find(_data.images, texture, &asset::MaterialImage::name);
		auto& row = column.addChild<ui::Row>(ui::StackSpace{ .between = 4.0f });
		row.addChild<Label>(_font, Inspector::label(texture));
		auto& button = row.addChild<ui::Button>(_font, used != _data.images.end() ? used->path : "None", nullptr, buttonStyle());
		button.setFilling(true);
		button.setOnClick([this, &button, texture] {
			std::vector<std::string> names = _context.files();
			std::erase_if(names, [](const std::string& file) { return !isImage(file); });
			names.insert(names.begin(), "None");
			_context.menu.open({ button.rect().x, button.rect().y + button.rect().height }, names, [this, texture, names](std::size_t line) {
				asset::MaterialData data = _data;
				const auto image = std::ranges::find(data.images, texture, &asset::MaterialImage::name);
				if (line == 0)
				{
					if (image != data.images.end())
						data.images.erase(image);
				}
				else if (image != data.images.end())
					image->path = names[line];
				else
					// A colour, or numbers: only the name of the texture says it.
					data.images.push_back({ texture, names[line], texture.find("olor") != std::string::npos || texture.find("missive") != std::string::npos });
				change(std::move(data));
			});
		});
	}
}

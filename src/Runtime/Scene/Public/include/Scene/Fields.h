#pragma once

/// @file
/// The values of a component that the editor and the scene files can read and write (ADR-0029, section 3).

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "LatticeAssert.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"

namespace lattice::scene {
	/// A value of any of the types a field can have. It knows which one it holds.
	using FieldValue = std::variant<bool, std::int32_t, std::uint32_t, float, math::Vec2, math::Vec3, math::Vec4, math::Quat, std::string>;

	/// What the text of a field designates, for the editor to propose the right names.
	enum class FieldAsset : std::uint8_t {
		None,		///< a text like any other
		Mesh,		///< "Cars/Car.lmotif:Wheel"
		Material	///< "Woods/Oak.lmaterial"
	};

	/// One value of a component, made by Fields::add. It points to the component: use it at once, never keep it.
	class Field {
	public:
		using Setter = std::function<bool(const FieldValue&)>;

		Field(std::string name, FieldValue value, Setter setter)
			: _name(std::move(name)), _value(std::move(value)), _setter(std::move(setter)) {}

		/// @name For Component::describe, one after the other: add(...).min(0.0f).max(1.0f)
		/// @{

		/// The lowest value, and the one of each number of a vector.
		Field& min(float lowest) noexcept { _min = lowest; return *this; }
		/// The highest.
		Field& max(float highest) noexcept { _max = highest; return *this; }
		/// A linear colour: shown as one, and never negative.
		Field& asColor() noexcept { _isColor = true; return min(0.0f); }
		/// In radians: shown in degrees.
		Field& asAngle() noexcept { _isAngle = true; return *this; }

		/// The name of a mesh or of a material.
		Field& asAsset(FieldAsset asset) noexcept { _asset = asset; return *this; }

		/// Only these texts are allowed: see Fields::addChoice, which calls it.
		Field& among(std::vector<std::string> choices) noexcept { _choices = std::move(choices); return *this; }

		/// @}

		/// Its name in the editor and in the files.
		[[nodiscard]] const std::string& name() const noexcept { return _name; }
		/// What it was when the component was described: write() does not change it.
		[[nodiscard]] const FieldValue& value() const noexcept { return _value; }
		[[nodiscard]] float lowest() const noexcept { return _min; }
		[[nodiscard]] float highest() const noexcept { return _max; }
		[[nodiscard]] bool isColor() const noexcept { return _isColor; }
		[[nodiscard]] bool isAngle() const noexcept { return _isAngle; }
		[[nodiscard]] FieldAsset asset() const noexcept { return _asset; }
		/// The texts it can hold, in the order to show them; empty if it is not a choice.
		[[nodiscard]] const std::vector<std::string>& choices() const noexcept { return _choices; }

		/// Gives value, brought between the limits, to the setter of the component. A quaternion is normalised.
		/// @return false if value holds another type, a number that is not finite, a quaternion of length 0, or a text
		/// that is not one of the choices: nothing changes.
		bool write(FieldValue value) const;

	private:
		std::string _name;
		FieldValue _value;
		Setter _setter;
		float _min = std::numeric_limits<float>::lowest();
		float _max = std::numeric_limits<float>::max();
		bool _isColor = false;
		bool _isAngle = false;
		FieldAsset _asset = FieldAsset::None;
		std::vector<std::string> _choices;
	};

	/// The fields of one component, in the order it gives them.
	///
	/// ```cpp
	/// Fields fields;
	/// component.describe(fields);
	/// for (const Field& field : fields.all()) { ... }
	/// ```
	class Fields {
	public:
		/// Adds a value.
		/// @param value what it is now.
		/// @param set a function that takes a V and gives it to the component.
		/// @return The field, for its limits. Valid until the next add.
		template<typename V, typename Set>
		Field& add(std::string name, const V& value, Set set)
		{
			static_assert(std::is_constructible_v<FieldValue, std::in_place_type_t<V>, const V&>, "Fields::add: a field cannot have this type");
			return _fields.emplace_back(std::move(name), FieldValue(value), [set](const FieldValue& written)
			{
				const V* content = std::get_if<V>(&written);	// null if it holds another type
				if (content == nullptr)
					return false;
				set(*content);
				return true;
			});
		}

		/// Adds a value of an enum, as the text of one of its names: a file stays right if the enum changes its order.
		/// @param value what it is now.
		/// @param names one per value of E, in the same order. The values of E must be 0, 1, 2...
		/// @param set a function that takes an E and gives it to the component.
		template<typename E, typename Set>
		Field& addChoice(std::string name, E value, std::vector<std::string> names, Set set)
		{
			static_assert(std::is_enum_v<E>, "Fields::addChoice: the value must be one of an enum");
			const std::size_t current = static_cast<std::size_t>(value);
			LATTICE_ASSERT(current < names.size(), Core, "Fields::addChoice: a value of the enum has no name");

			Field::Setter setter = [names, set](const FieldValue& written)
			{
				const std::string* chosen = std::get_if<std::string>(&written);	// null if it is not a text
				if (chosen == nullptr)
					return false;

				for (std::size_t i = 0; i < names.size(); ++i)
					if (names[i] == *chosen)	// the text that was chosen
					{
						set(static_cast<E>(i));	// its place in the list is its number
						return true;
					}

				return false;
			};
			return _fields.emplace_back(std::move(name), FieldValue(names[current]), std::move(setter)).among(std::move(names));
		}

		[[nodiscard]] const std::vector<Field>& all() const noexcept { return _fields; }
		/// The field with this name, or nullptr.
		[[nodiscard]] const Field* find(std::string_view name) const noexcept;

	private:
		std::vector<Field> _fields;
	};
}

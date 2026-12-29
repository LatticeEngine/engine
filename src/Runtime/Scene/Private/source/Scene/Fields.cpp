#include "Scene/Fields.h"

#include <algorithm>
#include <cmath>

namespace lattice::scene {
	namespace {
		/// Bring a value between lowest and highest. false if one of its numbers is not finite.
		bool limit(float& value, float lowest, float highest)
		{
			if (!std::isfinite(value))
				return false;
			value = std::clamp(value, lowest, highest);
			return true;
		}

		bool limit(std::int32_t& value, float lowest, float highest)
		{
			// double holds every std::int32_t.
			const double limited = std::clamp<double>(value, std::ceil(lowest), std::floor(highest));
			value = static_cast<std::int32_t>(limited);
			return true;
		}

		bool limit(std::uint32_t& value, float lowest, float highest)
		{
			const double limited = std::clamp<double>(value, std::max(std::ceil(lowest), 0.0f), std::floor(highest));
			value = static_cast<std::uint32_t>(limited);
			return true;
		}

		bool limit(math::Vec2& value, float lowest, float highest)
		{
			return limit(value.x, lowest, highest) && limit(value.y, lowest, highest);
		}

		bool limit(math::Vec3& value, float lowest, float highest)
		{
			return limit(value.x, lowest, highest) && limit(value.y, lowest, highest) && limit(value.z, lowest, highest);
		}

		bool limit(math::Vec4& value, float lowest, float highest)
		{
			return limit(value.x, lowest, highest) && limit(value.y, lowest, highest) && limit(value.z, lowest, highest) && limit(value.w, lowest, highest);
		}

		bool limit(math::Quat& value, float, float)
		{
			// A rotation is a unit quaternion. One that already is stays the same, to the last bit.
			const float squared = value.squaredLength();
			if (!std::isfinite(squared) || squared < 1e-12f)
				return false;
			if (std::abs(squared - 1.0f) > 1e-5f)
				value.normalise();
			return true;
		}

		bool limit(bool&, float, float) { return true; }
		bool limit(std::string&, float, float) { return true; }
	}

	bool Field::write(FieldValue value) const
	{
		return value.index() == _value.index()
			&& std::visit([this](auto& content) { return limit(content, _min, _max); }, value)
			&& _setter(value);
	}

	const Field* Fields::find(std::string_view name) const noexcept
	{
		const auto found = std::find_if(_fields.begin(), _fields.end(), [name](const Field& field) { return field.name() == name; });
		return found != _fields.end() ? &*found : nullptr;
	}
}

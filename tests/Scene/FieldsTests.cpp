#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "Scene/Component.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0029, section 3: the values of a component, read and written without knowing its type.

namespace {
	using lattice::math::Quat;
	using lattice::math::Vec2;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::scene::Component;
	using lattice::scene::Field;
	using lattice::scene::Fields;
	using lattice::scene::FieldValue;

	// One value of each type.
	class Sample final : public Component {
	public:
		void describe(Fields& fields) override
		{
			fields.add("open", open, [this](bool value) { open = value; });
			fields.add("count", count, [this](std::int32_t value) { count = value; }).min(-10.0f).max(10.0f);
			fields.add("mask", mask, [this](std::uint32_t value) { mask = value; });
			fields.add("level", level, [this](float value) { level = value; }).min(0.0f).max(1.0f);
			fields.add("size", size, [this](const Vec2& value) { size = value; });
			fields.add("color", color, [this](const Vec3& value) { color = value; }).asColor();
			fields.add("tint", tint, [this](const Vec4& value) { tint = value; });
			fields.add("turn", turn, [this](const Quat& value) { turn = value; });
			fields.add("title", title, [this](const std::string& value) { title = value; });
		}

		bool open = false;
		std::int32_t count = 0;
		std::uint32_t mask = 0;
		float level = 0.5f;
		Vec2 size{ 0.0f, 0.0f };
		Vec3 color{ 0.0f, 0.0f, 0.0f };
		Vec4 tint{ 0.0f, 0.0f, 0.0f, 0.0f };
		Quat turn = Quat::IDENTITY;
		std::string title;
	};

	class Silent final : public Component {};

	Fields describe(Component& component)
	{
		Fields fields;
		component.describe(fields);
		return fields;
	}

	FieldValue read(Component& component, const char* name) { return describe(component).find(name)->value(); }
	bool write(Component& component, const char* name, const FieldValue& value) { return describe(component).find(name)->write(value); }
}

TEST(SceneFields, AComponentHasNoneByDefault)
{
	Silent silent;
	EXPECT_TRUE(describe(silent).all().empty());
}

TEST(SceneFields, EachTypeIsReadAndWritten)
{
	const std::vector<std::pair<std::string, FieldValue>> values = {
		{ "open", true }, { "count", -7 }, { "mask", 0xFFFFFFFFu }, { "level", 0.125f }, { "size", Vec2(-1.0f, 2.0f) }, { "color", Vec3(1.0f, 20.0f, 3.0f) },
		{ "tint", Vec4(-1.0f, 2.0f, 3.0f, 4.0f) }, { "turn", Quat(0.0f, 1.0f, 0.0f, 0.0f) }, { "title", std::string("Door") },
	};
	ASSERT_EQ(values.size(), std::variant_size_v<FieldValue>);
	Sample sample;
	const Fields before = describe(sample);
	ASSERT_EQ(before.all().size(), values.size());
	for (std::size_t i = 0; i < values.size(); ++i) {
		const auto& [name, value] = values[i];
		SCOPED_TRACE(name);
		EXPECT_EQ(before.all()[i].name(), name);	// in the order they were added
		EXPECT_EQ(before.all()[i].value().index(), i);
		EXPECT_NE(before.all()[i].value(), value);
		EXPECT_TRUE(before.all()[i].write(value));
		EXPECT_EQ(read(sample, name.c_str()), value);
	}
}

TEST(SceneFields, AnotherTypeIsRefused)
{
	Sample sample;
	for (const FieldValue& other : { FieldValue(true), FieldValue(1), FieldValue(1u), FieldValue(std::string("1")), FieldValue(Vec2(1.0f, 1.0f)) })
		EXPECT_FALSE(write(sample, "level", other));
	EXPECT_EQ(sample.level, 0.5f);
}

TEST(SceneFields, ValuesAreBroughtBetweenTheLimits)
{
	Sample sample;
	EXPECT_TRUE(write(sample, "level", 3.0f));
	EXPECT_EQ(sample.level, 1.0f);
	EXPECT_TRUE(write(sample, "level", -3.0f));
	EXPECT_EQ(sample.level, 0.0f);
	EXPECT_TRUE(write(sample, "count", 50));
	EXPECT_EQ(sample.count, 10);
	EXPECT_TRUE(write(sample, "count", -50));
	EXPECT_EQ(sample.count, -10);
	EXPECT_TRUE(write(sample, "color", Vec3(0.5f, -1.0f, 2.0f)));	// a colour is not negative, but can be above 1
	EXPECT_EQ(sample.color, Vec3(0.5f, 0.0f, 2.0f));
}

TEST(SceneFields, ANumberThatIsNotFiniteIsRefused)
{
	Sample sample;
	const float nan = std::numeric_limits<float>::quiet_NaN();
	EXPECT_FALSE(write(sample, "level", nan));
	EXPECT_FALSE(write(sample, "level", std::numeric_limits<float>::infinity()));
	EXPECT_FALSE(write(sample, "color", Vec3(1.0f, nan, 1.0f)));
	EXPECT_FALSE(write(sample, "turn", Quat(nan, 0.0f, 0.0f, 0.0f)));
	EXPECT_EQ(sample.level, 0.5f);
	EXPECT_EQ(sample.color, Vec3(0.0f, 0.0f, 0.0f));
	EXPECT_EQ(sample.turn, Quat::IDENTITY);
}

TEST(SceneFields, SaysHowToShowIt)
{
	Sample sample;
	Fields fields = describe(sample);
	EXPECT_TRUE(fields.find("color")->isColor());
	EXPECT_FALSE(fields.find("size")->isColor());
	EXPECT_EQ(fields.find("level")->lowest(), 0.0f);
	EXPECT_EQ(fields.find("level")->highest(), 1.0f);
	EXPECT_FALSE(fields.find("level")->isAngle());
	EXPECT_TRUE(fields.add("angle", 1.0f, [](float) {}).asAngle().isAngle());
	EXPECT_EQ(fields.find("missing"), nullptr);
}

TEST(SceneFields, ARotationIsAlwaysAUnitQuaternion)
{
	Sample sample;
	EXPECT_TRUE(write(sample, "turn", Quat(0.0f, 0.0f, 3.0f, 0.0f)));
	EXPECT_EQ(sample.turn, Quat(0.0f, 0.0f, 1.0f, 0.0f));
	EXPECT_FALSE(write(sample, "turn", Quat(0.0f, 0.0f, 0.0f, 0.0f)));
	EXPECT_EQ(sample.turn, Quat(0.0f, 0.0f, 1.0f, 0.0f));

	// Saved and read again and again, it must not drift.
	const Quat turn = Quat::fromAxisAngle(Vec3(0.0f, 1.0f, 0.0f), 0.7f);
	EXPECT_TRUE(write(sample, "turn", turn));
	EXPECT_EQ(sample.turn, turn);
}

TEST(SceneFields, ATransformIsMovedWithItsChildren)
{
	lattice::scene::Scene scene;
	lattice::scene::Node& parent = scene.createNode("parent");
	lattice::scene::Node& child = scene.createNode("child", parent);
	auto& transform = parent.addComponent<lattice::scene::Transform>();
	auto& below = child.addComponent<lattice::scene::Transform>(Vec3(1.0f, 0.0f, 0.0f));
	EXPECT_EQ(below.worldPosition(), Vec3(1.0f, 0.0f, 0.0f));	// both are clean now

	const Quat turn(0.0f, 0.0f, 1.0f, 0.0f);
	EXPECT_TRUE(write(transform, "position", Vec3(0.0f, 5.0f, 0.0f)));
	EXPECT_EQ(below.worldPosition(), Vec3(1.0f, 5.0f, 0.0f));	// through the setter: the children follow
	EXPECT_TRUE(write(transform, "scale", Vec3(2.0f, 2.0f, 2.0f)));
	EXPECT_EQ(below.worldPosition(), Vec3(2.0f, 5.0f, 0.0f));
	EXPECT_TRUE(write(transform, "rotation", turn));
	EXPECT_TRUE(write(transform, "interpolated", true));
	EXPECT_EQ(transform.rotation(), turn);
	EXPECT_TRUE(transform.isInterpolated());
	EXPECT_EQ(describe(transform).all().size(), 4u);
}

TEST(SceneFields, AChoiceIsOneOfItsNames)
{
	enum class Season { Spring, Summer, Winter };
	Season season = Season::Summer;
	Fields fields;
	const Field& field = fields.addChoice("season", season, { "Spring", "Summer", "Winter" }, [&season](Season value) { season = value; });
	EXPECT_EQ(field.name(), "season");
	EXPECT_EQ(field.value(), FieldValue(std::string("Summer")));
	EXPECT_EQ(field.choices(), (std::vector<std::string>{ "Spring", "Summer", "Winter" }));

	EXPECT_TRUE(field.write(std::string("Winter")));	// the last one
	EXPECT_EQ(season, Season::Winter);
	EXPECT_TRUE(field.write(std::string("Spring")));	// the first one
	EXPECT_EQ(season, Season::Spring);
	for (const char* wrong : { "Autumn", "spring", "Win", "" })
		EXPECT_FALSE(field.write(std::string(wrong))) << wrong;
	EXPECT_FALSE(field.write(2));		// a number is not a name
	EXPECT_EQ(season, Season::Spring);
}

TEST(SceneFields, OnlyAChoiceHasChoices)
{
	Sample sample;
	const Fields fields = describe(sample);
	EXPECT_TRUE(fields.find("title")->choices().empty());
}

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <string>
#include <variant>
#include <vector>

#include "Math/MathsGeneral.h"
#include "Math/Vector.h"
#include "Renderer/Camera.h"
#include "Renderer/Light.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/RegisterComponents.h"
#include "Renderer/Sky.h"
#include "Scene/Component.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

// ADR-0029, section 3: what the components of the Renderer tell about themselves.

namespace {
	using lattice::math::toRadians;
	using lattice::math::Vec3;
	using lattice::renderer::AntiAliasing;
	using lattice::renderer::Camera;
	using lattice::renderer::ExposureMode;
	using lattice::renderer::Light;
	using lattice::renderer::LightType;
	using lattice::renderer::MeshComponent;
	using lattice::renderer::Sky;
	using lattice::scene::Component;
	using lattice::scene::Field;
	using lattice::scene::Fields;
	using lattice::scene::FieldValue;

	Fields describe(Component& component)
	{
		Fields fields;
		component.describe(fields);
		return fields;
	}

	bool write(Component& component, const char* name, const FieldValue& value)
	{
		const Fields fields = describe(component);
		const Field* field = fields.find(name);
		EXPECT_NE(field, nullptr) << name;
		return field != nullptr && field->write(value);
	}

	// Gives to a component the values of another one, as a scene file will.
	void copy(Component& from, Component& to)
	{
		const Fields values = describe(from);
		for (const Field& field : values.all())
			EXPECT_TRUE(write(to, field.name().c_str(), field.value())) << field.name();
	}
}

TEST(RendererDescribe, ALightGivesItsSettings)
{
	Light light;
	std::vector<std::string> names;
	const Fields fields = describe(light);
	for (const Field& field : fields.all())
		names.push_back(field.name());
	std::sort(names.begin(), names.end());
	EXPECT_EQ(names, (std::vector<std::string>{ "castsShadows", "color", "innerAngle", "intensity", "outerAngle", "range", "sourceAngle", "sourceRadius", "type" }));
}

TEST(RendererDescribe, ALightIsChanged)
{
	Light light(LightType::Spot);
	EXPECT_TRUE(write(light, "intensity", 12.0f));
	EXPECT_TRUE(write(light, "color", Vec3(1.0f, 0.5f, 0.25f)));
	EXPECT_TRUE(write(light, "range", 3.0f));
	EXPECT_TRUE(write(light, "castsShadows", false));
	EXPECT_TRUE(write(light, "sourceRadius", 0.5f));
	EXPECT_TRUE(write(light, "sourceAngle", 0.25f));
	EXPECT_TRUE(write(light, "outerAngle", 1.0f));
	EXPECT_TRUE(write(light, "innerAngle", 0.75f));
	EXPECT_EQ(light.intensity(), 12.0f);
	EXPECT_EQ(light.color(), Vec3(1.0f, 0.5f, 0.25f));
	EXPECT_EQ(light.range(), 3.0f);
	EXPECT_FALSE(light.castsShadows());
	EXPECT_EQ(light.sourceRadius(), 0.5f);
	EXPECT_EQ(light.sourceAngle(), 0.25f);
	EXPECT_EQ(light.outerAngle(), 1.0f);
	EXPECT_EQ(light.innerAngle(), 0.75f);
}

// The setters stop the program if a value is wrong: the limits must come first.
TEST(RendererDescribe, ALightNeverGetsAWrongValue)
{
	Light light(LightType::Spot);
	for (const float wrong : { -1'000'000.0f, 1'000'000.0f, 0.0f })
		for (const char* name : { "intensity", "range", "innerAngle", "outerAngle", "sourceRadius", "sourceAngle" }) {
			SCOPED_TRACE(name);
			EXPECT_TRUE(write(light, name, wrong));
			EXPECT_LE(light.innerAngle(), light.outerAngle());
		}
	EXPECT_TRUE(write(light, "color", Vec3(-1.0f, 2.0f, -3.0f)));
	EXPECT_EQ(light.color(), Vec3(0.0f, 2.0f, 0.0f));
}

TEST(RendererDescribe, TheAnglesOfASpotMoveEachOther)
{
	Light light(LightType::Spot);
	light.setAngles(toRadians(20.0f), toRadians(30.0f));
	EXPECT_TRUE(write(light, "outerAngle", toRadians(10.0f)));	// the inner one follows
	EXPECT_EQ(light.outerAngle(), toRadians(10.0f));
	EXPECT_EQ(light.innerAngle(), toRadians(10.0f));
	EXPECT_TRUE(write(light, "innerAngle", toRadians(60.0f)));	// stops at the outer one
	EXPECT_EQ(light.innerAngle(), toRadians(10.0f));
	EXPECT_EQ(light.outerAngle(), toRadians(10.0f));
}

// Whatever the angles were before: the order of the fields matters.
TEST(RendererDescribe, ALightIsCopiedFieldByField)
{
	Light wide(LightType::Spot);
	wide.setAngles(toRadians(50.0f), toRadians(60.0f));
	wide.setIntensity(3.0f);
	wide.setType(LightType::Point);
	Light narrow(LightType::Spot);
	narrow.setAngles(toRadians(5.0f), toRadians(10.0f));
	narrow.setColor(Vec3(1.0f, 0.0f, 0.0f));

	Light copyOfWide(LightType::Spot);
	copy(wide, copyOfWide);
	EXPECT_EQ(copyOfWide.innerAngle(), wide.innerAngle());
	EXPECT_EQ(copyOfWide.outerAngle(), wide.outerAngle());
	EXPECT_EQ(copyOfWide.intensity(), 3.0f);
	EXPECT_EQ(copyOfWide.type(), LightType::Point);
	copy(narrow, copyOfWide);
	EXPECT_EQ(copyOfWide.innerAngle(), narrow.innerAngle());
	EXPECT_EQ(copyOfWide.outerAngle(), narrow.outerAngle());
	EXPECT_EQ(copyOfWide.color(), narrow.color());
}

TEST(RendererDescribe, ALightSaysHowToShowItsValues)
{
	Light light;
	const Fields fields = describe(light);
	for (const char* name : { "color", "innerAngle", "outerAngle", "sourceAngle" })
		ASSERT_NE(fields.find(name), nullptr) << name;
	EXPECT_TRUE(fields.find("color")->isColor());
	EXPECT_TRUE(fields.find("innerAngle")->isAngle());
	EXPECT_TRUE(fields.find("outerAngle")->isAngle());
	EXPECT_TRUE(fields.find("sourceAngle")->isAngle());
}

TEST(RendererDescribe, ACameraIsChanged)
{
	Camera camera;
	EXPECT_EQ(describe(camera).all().size(), 14u);
	EXPECT_TRUE(write(camera, "fieldOfView", toRadians(45.0f)));
	EXPECT_TRUE(write(camera, "nearPlane", 0.5f));
	EXPECT_TRUE(write(camera, "farPlane", 200.0f));
	EXPECT_TRUE(write(camera, "exposure", -2.0f));
	EXPECT_TRUE(write(camera, "renderScale", 0.75f));
	EXPECT_TRUE(write(camera, "sharpness", 0.5f));
	EXPECT_TRUE(write(camera, "priority", -3));
	EXPECT_EQ(camera.fieldOfView(), toRadians(45.0f));
	EXPECT_EQ(camera.nearPlane(), 0.5f);
	EXPECT_EQ(camera.farPlane(), 200.0f);
	EXPECT_EQ(camera.exposure(), -2.0f);
	EXPECT_EQ(camera.renderScale(), 0.75f);
	EXPECT_EQ(camera.sharpness(), 0.5f);
	EXPECT_EQ(camera.priority(), -3);
}

TEST(RendererDescribe, TheNearPlaneStaysInFrontOfTheFarOne)
{
	Camera camera;
	camera.setClipPlanes(10.0f, 100.0f);
	EXPECT_TRUE(write(camera, "farPlane", 5.0f));
	EXPECT_EQ(camera.farPlane(), 5.0f);
	EXPECT_LT(camera.nearPlane(), 5.0f);
	EXPECT_TRUE(write(camera, "nearPlane", 50.0f));
	EXPECT_EQ(camera.farPlane(), 5.0f);
	EXPECT_LT(camera.nearPlane(), 5.0f);
}

// The setters stop the program if a value is wrong: the limits must come first.
TEST(RendererDescribe, NoNumberIsWrongForAnyComponent)
{
	Camera camera;
	Sky sky;
	MeshComponent mesh;
	for (Component* component : std::initializer_list<Component*>{ &camera, &sky, &mesh })
		for (const float wrong : { -1'000'000.0f, 1'000'000.0f, 0.0f }) {
			const Fields fields = describe(*component);
			for (const Field& field : fields.all()) {
				SCOPED_TRACE(field.name());
				if (std::holds_alternative<float>(field.value()))
					EXPECT_TRUE(field.write(wrong));
				else if (std::holds_alternative<Vec3>(field.value()))
					EXPECT_TRUE(field.write(Vec3(wrong, wrong, wrong)));
			}
		}
}

TEST(RendererDescribe, ACameraIsCopiedFieldByField)
{
	Camera high;
	high.setClipPlanes(5000.0f, 9000.0f);
	high.setExposureLimits(20.0f, 30.0f);
	high.setExposureCompensation(2.0f);
	high.setExposureSpeed(7.0f, 8.0f);
	high.setExposureMode(ExposureMode::Automatic);
	high.setAntiAliasing(AntiAliasing::None);
	Camera low;
	low.setClipPlanes(0.01f, 0.05f);
	low.setExposureLimits(-9.0f, -5.0f);

	Camera camera;
	for (Camera* from : { &high, &low }) {
		copy(*from, camera);
		const Fields expected = describe(*from);
		const Fields copied = describe(camera);
		ASSERT_EQ(copied.all().size(), expected.all().size());
		for (std::size_t i = 0; i < expected.all().size(); ++i)
			EXPECT_EQ(copied.all()[i].value(), expected.all()[i].value()) << expected.all()[i].name();
	}
}

TEST(RendererDescribe, ASkyIsChanged)
{
	Sky sky;
	EXPECT_EQ(describe(sky).all().size(), 2u);
	EXPECT_TRUE(write(sky, "haze", 4.0f));
	EXPECT_TRUE(write(sky, "groundColor", Vec3(0.5f, -1.0f, 2.0f)));
	EXPECT_EQ(sky.haze(), 4.0f);
	EXPECT_EQ(sky.groundColor(), Vec3(0.5f, 0.0f, 1.0f));
	EXPECT_TRUE(describe(sky).find("groundColor")->isColor());
}

TEST(RendererDescribe, AMeshSaysIfItCastsShadows)
{
	MeshComponent mesh;
	EXPECT_EQ(describe(mesh).all().size(), 3u);
	EXPECT_TRUE(write(mesh, "castsShadows", false));
	EXPECT_FALSE(mesh.castsShadows());
}

// The names are kept without a scene to find them: a file is read before that.
TEST(RendererDescribe, AMeshGivesItsNames)
{
	MeshComponent mesh;
	EXPECT_TRUE(write(mesh, "mesh", std::string("Car.lmotif:Wheel")));
	EXPECT_TRUE(write(mesh, "material", std::string("Car.lmotif:Paint")));
	EXPECT_EQ(mesh.meshName(), "Car.lmotif:Wheel");
	EXPECT_EQ(mesh.materialName(), "Car.lmotif:Paint");
	EXPECT_TRUE(mesh.mesh().isNull());
	MeshComponent other;
	copy(mesh, other);
	EXPECT_EQ(other.meshName(), "Car.lmotif:Wheel");
	EXPECT_EQ(other.materialName(), "Car.lmotif:Paint");
}

TEST(RendererDescribe, TheModuleGivesItsComponents)
{
	lattice::scene::ComponentTypes types;
	lattice::renderer::registerComponents(types);
	EXPECT_EQ(types.all().size(), 4u);
	for (const char* name : { "Light", "Camera", "Sky", "MeshComponent" })
		EXPECT_NE(types.find(name), nullptr) << name;
	Light light;
	ASSERT_NE(types.find(light), nullptr);
	EXPECT_EQ(types.find(light)->name, "Light");
}

// ADR-0029, section 3. A new component only has to be in the list to be checked.
TEST(RendererDescribe, EveryRegisteredTypeCanBeSaved)
{
	lattice::scene::ComponentTypes types;
	lattice::scene::registerComponents(types);
	lattice::renderer::registerComponents(types);
	ASSERT_EQ(types.all().size(), 5u);
	for (const lattice::scene::ComponentType& type : types.all()) {
		SCOPED_TRACE(type.name);
		lattice::scene::Scene scene;
		Component& component = type.addTo(scene.createNode("node"));
		const Fields before = describe(component);
		EXPECT_FALSE(before.all().empty());
		for (const Field& field : before.all()) {
			SCOPED_TRACE(field.name());
			EXPECT_FALSE(field.name().empty());
			EXPECT_EQ(before.find(field.name()), &field);	// its name is used once
			EXPECT_TRUE(field.write(field.value()));
		}
		const Fields after = describe(component);
		ASSERT_EQ(after.all().size(), before.all().size());
		for (std::size_t i = 0; i < before.all().size(); ++i)
			EXPECT_EQ(after.all()[i].value(), before.all()[i].value()) << before.all()[i].name();
	}
}

TEST(RendererDescribe, TheTypeOfALightIsAChoice)
{
	Light light(LightType::Point);
	const Fields fields = describe(light);
	const Field* type = fields.find("type");
	ASSERT_NE(type, nullptr);
	EXPECT_EQ(type->choices(), (std::vector<std::string>{ "Directional", "Point", "Spot" }));
	EXPECT_EQ(type->value(), FieldValue(std::string("Point")));
	EXPECT_TRUE(type->write(std::string("Spot")));
	EXPECT_EQ(light.type(), LightType::Spot);
	EXPECT_FALSE(type->write(std::string("Laser")));
	EXPECT_EQ(light.type(), LightType::Spot);
	EXPECT_EQ(light.intensity(), 800.0f);
}

TEST(RendererDescribe, ACameraHasTwoChoices)
{
	Camera camera;
	EXPECT_TRUE(write(camera, "exposureMode", std::string("Automatic")));
	EXPECT_EQ(camera.exposureMode(), ExposureMode::Automatic);
	EXPECT_TRUE(write(camera, "exposureMode", std::string("Manual")));
	EXPECT_EQ(camera.exposureMode(), ExposureMode::Manual);
	EXPECT_TRUE(write(camera, "antiAliasing", std::string("None")));
	EXPECT_EQ(camera.antiAliasing(), AntiAliasing::None);
	EXPECT_TRUE(write(camera, "antiAliasing", std::string("Temporal")));
	EXPECT_EQ(camera.antiAliasing(), AntiAliasing::Temporal);
}

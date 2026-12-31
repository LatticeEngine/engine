#include <gtest/gtest.h>

#include <memory>
#include <optional>

#include "Geometry/Ray.h"
#include "Math/MathsGeneral.h"
#include "Math/Quaternion.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"
#include "Support/DeviceTest.h"

// ADR-0029, step 12: the object that a ray meets first.

namespace {
	using lattice::geometry::Ray;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::renderer::MeshComponent;
	using lattice::renderer::MeshHandle;
	using lattice::renderer::RayHit;
	using lattice::renderer::Renderer;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	class GpuRaycast : public lattice::tests::DeviceTest {
	protected:
		void SetUp() override
		{
			DeviceTest::SetUp();
			if (list != nullptr)
				make(true);
		}
		void TearDown() override
		{
			scene.reset();	// before the renderer its components use
			renderer.reset();
			DeviceTest::TearDown();
		}
		void make(bool keepsTriangles)
		{
			scene.reset();
			renderer = std::make_unique<Renderer>(*device, lattice::renderer::RendererDesc{ .keepsTriangles = keepsTriangles });
			scene = std::make_unique<Scene>();
			scene->addSystem(*renderer);
			sphere = renderer->createMesh(lattice::renderer::makeSphere(), "Sphere");	// 1 metre wide
		}
		Node& makeSphere(const Vec3& position)
		{
			Node& node = scene->createNode("sphere");
			node.addComponent<Transform>(position);
			node.addComponent<MeshComponent>(sphere, lattice::renderer::MaterialHandle());
			return node;
		}
		std::optional<RayHit> forwardFrom(float x, float y)
		{
			scene->updateTransforms();
			renderer->updateBoxes(*scene);
			return renderer->raycast(Ray(Vec3(x, y, -10.0f), Vec3::UNIT_Z));
		}

		std::unique_ptr<Renderer> renderer;
		std::unique_ptr<Scene> scene;
		MeshHandle sphere;
	};
}

TEST_P(GpuRaycast, TheClosestObjectIsFound)
{
	Node& far = makeSphere(Vec3(0.0f, 0.0f, 5.0f));
	Node& close = makeSphere(Vec3(0.0f, 0.0f, 0.0f));
	std::optional<RayHit> hit = forwardFrom(0.0f, 0.0f);
	ASSERT_TRUE(hit.has_value());
	EXPECT_EQ(&hit->object->node(), &close);
	EXPECT_NEAR(hit->distance, 9.5f, 1e-2f);
	close.setActive(false);
	hit = forwardFrom(0.0f, 0.0f);
	ASSERT_TRUE(hit.has_value());
	EXPECT_EQ(&hit->object->node(), &far);
}

// The corner of its box is not the sphere.
TEST_P(GpuRaycast, TheTrianglesAreLookedAt)
{
	makeSphere(Vec3(0.0f, 0.0f, 0.0f));
	EXPECT_FALSE(forwardFrom(0.45f, 0.45f).has_value());
	EXPECT_TRUE(forwardFrom(0.30f, 0.30f).has_value());
}

TEST_P(GpuRaycast, WithoutTheTrianglesTheBoxIsEnough)
{
	make(false);
	makeSphere(Vec3(0.0f, 0.0f, 0.0f));
	const std::optional<RayHit> hit = forwardFrom(0.45f, 0.45f);
	ASSERT_TRUE(hit.has_value());
	EXPECT_NEAR(hit->distance, 9.5f, 1e-3f);
}

TEST_P(GpuRaycast, TheObjectCanBeTurnedAndStretched)
{
	Node& node = makeSphere(Vec3(1.0f, 0.0f, 0.0f));
	node.transform()->setScale(Vec3(1.0f, 1.0f, 6.0f));
	node.transform()->setRotation(Quat::fromAxisAngle(Vec3::UNIT_X, lattice::math::toRadians(90.0f)));	// now 6 metres high
	std::optional<RayHit> hit = forwardFrom(1.0f, 2.5f);
	ASSERT_TRUE(hit.has_value());
	EXPECT_GT(hit->distance, 9.5f);
	EXPECT_LT(hit->distance, 10.0f);
	node.transform()->setScale(Vec3(1.0f, 0.0f, 1.0f));	// flat
	EXPECT_FALSE(forwardFrom(1.0f, 0.0f).has_value());
}

LATTICE_TEST_ON_EACH_BACKEND(GpuRaycast);

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "Math/MathsGeneral.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "RHI/CommandList.h"
#include "RHI/Readback.h"
#include "RHI/Texture.h"
#include "Renderer/Camera.h"
#include "Renderer/Light.h"
#include "Renderer/Material.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"
#include "Renderer/Sky.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"
#include "Support/DeviceTest.h"

// ADR-0027, section 12, step 10: the same scene, with the sky, shadows, reflections and the temporal anti-aliasing, drawn
// by each backend. The images must be the same but for the roundings of the drivers.

namespace {
	using lattice::math::Quat;
	using lattice::math::toRadians;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::Light;
	using lattice::renderer::LightType;
	using lattice::renderer::MaterialHandle;
	using lattice::renderer::MeshComponent;
	using lattice::renderer::Renderer;
	using lattice::rhi::Backend;
	using lattice::rhi::Format;
	using lattice::rhi::ResourceState;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	constexpr std::uint32_t kWidth = 320;
	constexpr std::uint32_t kHeight = 180;

	void fill(Scene& scene, Renderer& renderer)
	{
		Node& camera = scene.createNode("camera");
		camera.addComponent<Transform>(Vec3(0.0f, 1.6f, -5.0f)).setRotation(Quat::fromEuler(toRadians(12.0f), 0.0f, 0.0f));
		camera.addComponent<lattice::renderer::Camera>().setExposure(13.0f);

		const auto add = [&](const lattice::renderer::MeshData& mesh, const Vec3& position, const Vec4& color, float metallic, float roughness) {
			const MaterialHandle material = renderer.createStandardMaterial("Object");
			renderer.material(material)->set("baseColor", color);
			renderer.material(material)->set("metallic", metallic);
			renderer.material(material)->set("roughness", roughness);
			Node& node = scene.createNode("object");
			node.addComponent<Transform>(position);
			node.addComponent<MeshComponent>(renderer.createMesh(mesh, "Object"), material);
		};
		add(lattice::renderer::makePlane(20.0f, 20.0f), Vec3(0.0f, 0.0f, 0.0f), Vec4(0.5f, 0.5f, 0.5f, 1.0f), 0.0f, 0.2f);
		add(lattice::renderer::makeCube(), Vec3(0.0f, 0.5f, 1.5f), Vec4(0.6f, 0.3f, 0.1f, 1.0f), 0.0f, 0.7f);
		add(lattice::renderer::makeSphere(0.5f, 32, 16), Vec3(-1.4f, 0.5f, 0.0f), Vec4(0.8f, 0.1f, 0.1f, 1.0f), 0.0f, 0.3f);
		add(lattice::renderer::makeSphere(0.5f, 32, 16), Vec3(1.4f, 0.5f, 0.0f), Vec4(1.0f, 0.8f, 0.4f, 1.0f), 1.0f, 0.15f);

		scene.createNode("sky").addComponent<lattice::renderer::Sky>();
		Node& sun = scene.createNode("sun");
		sun.addComponent<Transform>().setRotation(Quat::fromEuler(toRadians(35.0f), toRadians(40.0f), 0.0f));
		sun.addComponent<Light>(LightType::Directional).setIntensity(120'000.0f);
		Node& bulb = scene.createNode("bulb");
		bulb.addComponent<Transform>(Vec3(0.5f, 1.2f, -1.5f));
		Light& light = bulb.addComponent<Light>(LightType::Point);
		light.setIntensity(200'000.0f);
		light.setColor(Vec3(1.0f, 0.5f, 0.2f));
		light.setRange(8.0f);
	}

	/// The scene after a few frames, 4 bytes per pixel. Nothing if the machine cannot run the backend.
	std::optional<std::vector<std::byte>> draw(Backend backend)
	{
		const std::unique_ptr<lattice::rhi::Device> device = lattice::tests::createDevice(backend);
		if (device == nullptr)
			return std::nullopt;
		const std::unique_ptr<lattice::rhi::CommandList> list = device->createCommandList();
		Renderer renderer(*device, { Format::RGBA8UnormSrgb, Format::Unknown });
		Scene scene;
		scene.addSystem(renderer);
		fill(scene, renderer);

		lattice::rhi::TextureDesc desc;
		desc.usage = lattice::rhi::TextureUsage::RenderTarget;
		desc.format = Format::RGBA8UnormSrgb;
		desc.width = kWidth;
		desc.height = kHeight;
		const lattice::rhi::TextureHandle target = device->createTexture(desc);
		lattice::rhi::ReadbackHandle readback;
		constexpr int kFrames = 16;		// enough for the anti-aliasing and the pages of the shadows
		for (int i = 0; i < kFrames; ++i) {
			scene.update(0.02f);
			renderer.updateBoxes(scene);
			device->beginFrame();
			list->begin();
			renderer.render(*list, { target, {}, kWidth, kHeight, Vec4(0.0f, 0.0f, 0.0f, 1.0f) }, 1.0f, 0.02f);
			if (i + 1 == kFrames) {
				list->barrier(target, ResourceState::RenderTarget, ResourceState::CopySource);
				readback = list->readTexture(target);
			}
			list->end();
			device->submit(*list);
			device->endFrame();
		}
		device->waitIdle();
		std::optional<lattice::rhi::ReadbackData> data = device->takeReadback(readback);
		if (!data) {
			ADD_FAILURE() << "no data";
			return std::nullopt;
		}
		return std::move(data->pixels);
	}
}

TEST(BackendImage, TheBackendsDrawTheSameScene)
{
	const std::vector<Backend> backends = lattice::tests::testedBackends();
	if (backends.size() < 2)
		GTEST_SKIP() << "only one backend is built";
	const auto expected = draw(backends.front());
	if (!expected)
		GTEST_SKIP() << "this machine cannot run the first backend";
	ASSERT_EQ(expected->size(), std::size_t{ kWidth } * kHeight * 4);

	// The scene is there: many colours, and not only the sky.
	std::array<int, 256> reds{};
	for (std::size_t i = 0; i < expected->size(); i += 4)
		++reds[std::to_integer<std::size_t>((*expected)[i])];
	EXPECT_GT(std::count_if(reds.begin(), reds.end(), [](int count) { return count > 0; }), 100);

	for (std::size_t other = 1; other < backends.size(); ++other) {
		const auto found = draw(backends[other]);
		if (!found)
			GTEST_SKIP() << "this machine cannot run another backend";
		ASSERT_EQ(found->size(), expected->size());
		std::size_t different = 0;	// pixels that an eye could see change
		double sum = 0.0;
		int largest = 0;
		for (std::size_t i = 0; i < expected->size(); i += 4) {
			int distance = 0;
			for (std::size_t channel = 0; channel < 3; ++channel)
				distance = std::max(distance, std::abs(std::to_integer<int>((*expected)[i + channel]) - std::to_integer<int>((*found)[i + channel])));
			different += distance > 4 ? 1 : 0;
			largest = std::max(largest, distance);
			sum += distance;
		}
		const std::size_t count = expected->size() / 4;
		RecordProperty("different", static_cast<int>(different));
		RecordProperty("largest", largest);
		EXPECT_LT(different, count / 200) << "of " << count << ", the largest difference is " << largest;
		EXPECT_LT(sum / static_cast<double>(count), 0.5);
	}
}

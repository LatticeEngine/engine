#include "MaterialPreview.h"

#include <cmath>
#include <utility>

#include "Asset/AssetManager.h"
#include "Asset/MaterialFile.h"
#include "Math/MathsGeneral.h"
#include "Math/Quaternion.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Texture.h"
#include "Renderer/AssetSource.h"
#include "Renderer/Camera.h"
#include "Renderer/Light.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/Renderer.h"
#include "Renderer/Sky.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"
#include "Tabs.h"
#include "UI/Canvas.h"
#include "UI/DrawList.h"

namespace lattice::editor {
	// In this order: the scene goes first.
	struct MaterialPreview::World {
		renderer::Renderer renderer;
		asset::AssetManager assets;
		scene::Scene scene;
		renderer::MeshComponent* sphere;

		World(rhi::Device& device, rhi::Format format, const std::filesystem::path& folder) : renderer(device, { .targetFormat = format }), assets(device, renderer, folder)
		{
			// The memory of a small image, with one object.
			renderer::ShadowSettings shadows;
			shadows.poolSize = 1024;
			shadows.distance = 20.0f;
			renderer.setShadowSettings(shadows);
			renderer::ReflectionSettings reflections;
			reflections.screen = false;
			renderer.setReflectionSettings(reflections);

			scene.addSystem(renderer);
			scene.addSystem<renderer::AssetSource>(assets);
			scene.createNode("sky").addComponent<renderer::Sky>();
			scene::Node& sun = scene.createNode("sun");
			sun.addComponent<scene::Transform>().setRotation(math::Quat::fromEuler(math::toRadians(40.0f), math::toRadians(40.0f), 0.0f));
			sun.addComponent<renderer::Light>();
			scene::Node& camera = scene.createNode("camera");
			camera.addComponent<scene::Transform>(math::Vec3(0.0f, 1.0f, -1.7f));
			camera.addComponent<renderer::Camera>().setExposureMode(renderer::ExposureMode::Automatic);
			scene::Node& node = scene.createNode("sphere");
			node.addComponent<scene::Transform>(math::Vec3(0.0f, 1.0f, 0.0f));
			sphere = &node.addComponent<renderer::MeshComponent>();
			sphere->setMeshName("Shapes:Sphere");
		}
	};

	MaterialPreview::MaterialPreview(rhi::Device& device, rhi::Format format, std::filesystem::path assets)
		: _device(device), _format(format), _assets(std::move(assets))
	{
	}

	MaterialPreview::~MaterialPreview()
	{
		_device.destroy(_texture);
	}

	void MaterialPreview::show(std::string material)
	{
		_material = std::move(material);
		if (_world == nullptr)
			return;	// render() asks for it
		_world->sphere->setMaterialName({});
		_world->assets.collectUnused();		// or it would not read the file again
		_world->sphere->setMaterialName(_material);
	}

	void MaterialPreview::update(const asset::MaterialData& data)
	{
		if (_world != nullptr)
			_world->assets.updateMaterial(_material, data);
	}

	bool MaterialPreview::resize()
	{
		const auto width = static_cast<std::uint32_t>(std::lround(rect().width));
		const auto height = static_cast<std::uint32_t>(std::lround(rect().height));
		if (width == _width && height == _height)
			return !_texture.isNull();
		_device.destroy(_texture);	// null the first time: ignored. A frame in flight can still read it.
		_texture = {};
		_width = width;
		_height = height;
		if (width == 0 || height == 0)
			return false;

		rhi::TextureDesc desc;
		desc.usage = rhi::TextureUsage::RenderTarget;
		desc.format = _format;
		desc.width = width;
		desc.height = height;
		desc.name = "Material preview";
		_texture = _device.createTexture(desc);	// logs why it fails
		_isNew = true;
		return !_texture.isNull();
	}

	void MaterialPreview::render(rhi::CommandList& commandList, float deltaTime)
	{
		if (_material.empty() || !isShown(*this) || !resize())
			return;
		if (_world == nullptr)
		{
			_world = std::make_unique<World>(_device, _format, _assets);
			_world->sphere->setMaterialName(_material);
		}
		_world->scene.updateTransforms();
		_world->renderer.updateBoxes(_world->scene);
		if (!_isNew)
			commandList.barrier(_texture, rhi::ResourceState::ShaderRead, rhi::ResourceState::RenderTarget);
		_isNew = false;
		_world->renderer.render(commandList, { .color = _texture, .width = _width, .height = _height }, 1.0f, deltaTime);
		commandList.barrier(_texture, rhi::ResourceState::RenderTarget, rhi::ResourceState::ShaderRead);
		_world->assets.collectUnused();
	}

	void MaterialPreview::onDraw(const ui::Canvas& canvas)
	{
		if (!_texture.isNull() && !_isNew)
			canvas.list.addImage(rect(), _texture);
	}
}

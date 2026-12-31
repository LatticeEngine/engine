#include "Viewport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

#include "EditorCamera.h"
#include "Geometry/AABB.h"
#include "Math/Color.h"
#include "Math/Matrix.h"
#include "Platform/Input.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Texture.h"
#include "Renderer/Light.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/Renderer.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"
#include "SceneEditor.h"
#include "UI/Canvas.h"
#include "UI/DrawList.h"

namespace lattice::editor {
	namespace {
		constexpr float kSpeed = 4.0f;			// in metres per second
		constexpr float kFaster = 4.0f;			// times, with Shift
		constexpr float kMetresPerNotch = 0.6f;	// of the wheel
		constexpr float kSign = 7.0f;			// half the size of the sign of a light, in pixels

		const math::Vec4 kLightSign = math::srgbToLinear(math::Vec4(1.0f, 0.85f, 0.35f, 0.9f));
		const math::Vec4 kCameraSign = math::srgbToLinear(math::Vec4(0.75f, 0.85f, 1.0f, 0.9f));
		const math::Vec4 kSelected = math::srgbToLinear(math::Vec4(1.0f, 0.60f, 0.15f, 0.9f));

		// Calls visit(node) for each active node below parent.
		template<typename Visit>
		void forEachNode(scene::Node& parent, const Visit& visit)
		{
			for (std::size_t i = 0; i < parent.childCount(); ++i)
				if (scene::Node& node = parent.child(i); node.activeSelf() && !node.isPendingDestroy())
				{
					visit(node);
					forEachNode(node, visit);
				}
		}

		// The colour of its sign. Nothing for the nodes that have none.
		std::optional<math::Vec4> signOf(const scene::Node& node)
		{
			if (node.transform() == nullptr)
				return {};
			if (node.getComponent<renderer::Light>() != nullptr)
				return kLightSign;
			if (node.getComponent<renderer::Camera>() != nullptr)
				return kCameraSign;
			return {};
		}

		std::array<math::Vec3, 8> cornersOf(const geometry::AABB& box, const math::Mat4& world)
		{
			std::array<math::Vec3, 8> corners;
			for (std::size_t i = 0; i < 8; ++i)
				corners[i] = (world * math::Vec4((i & 1) != 0 ? box.max.x : box.min.x, (i & 2) != 0 ? box.max.y : box.min.y, (i & 4) != 0 ? box.max.z : box.min.z, 1.0f)).xyz();
			return corners;
		}
	}

	Viewport::Viewport(rhi::Device& device, rhi::Format format, renderer::Renderer& renderer, EditorCamera& camera, SceneEditor& editor) noexcept
		: _device(device), _format(format), _renderer(renderer), _camera(camera), _editor(editor)
	{
	}

	Viewport::~Viewport()
	{
		_device.destroy(_texture);
	}

	void Viewport::fly(const platform::Input& input, float deltaTime)
	{
		using platform::Key;
		if (!isPressed() || !_isFlying)
			return;
		// 1, 0 or -1 for two keys that go against each other.
		const auto axis = [&input](Key more, Key less) {
			return (input.isKeyDown(more) ? 1.0f : 0.0f) - (input.isKeyDown(less) ? 1.0f : 0.0f);
		};
		const float distance = kSpeed * deltaTime * (input.isKeyDown(Key::LeftShift) ? kFaster : 1.0f);
		_camera.move(math::Vec3(axis(Key::D, Key::A), axis(Key::E, Key::Q), axis(Key::W, Key::S)) * distance);
	}

	bool Viewport::resize()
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
			return false;	// before the first frame, or without room

		rhi::TextureDesc desc;
		desc.usage = rhi::TextureUsage::RenderTarget;
		desc.format = _format;
		desc.width = width;
		desc.height = height;
		desc.name = "Viewport";
		_texture = _device.createTexture(desc);	// logs why it fails
		_isNew = true;
		return !_texture.isNull();
	}

	bool Viewport::showsGame() const
	{
		return _isPlaying && _renderer.activeCamera() != nullptr;
	}

	void Viewport::render(rhi::CommandList& commandList, float alpha, float deltaTime)
	{
		if (!resize())
			return;
		if (!_isNew)
			commandList.barrier(_texture, rhi::ResourceState::ShaderRead, rhi::ResourceState::RenderTarget);
		_isNew = false;
		_renderer.render(commandList, { .color = _texture, .width = _width, .height = _height }, alpha, deltaTime, showsGame() ? nullptr : &_camera.camera());
		commandList.barrier(_texture, rhi::ResourceState::RenderTarget, rhi::ResourceState::ShaderRead);
	}

	void Viewport::onDraw(const ui::Canvas& canvas)
	{
		canvas.list.addImage(rect(), _texture);
		if (showsGame())
			return;
		placeHandles();
		canvas.list.pushClip(rect());

		forEachNode(_editor.scene().root(), [&](scene::Node& node) {
			const std::optional<math::Vec4> sign = signOf(node);
			const std::optional<math::Vec2> at = sign ? _view.toScreen(node.transform()->worldPosition()) : std::nullopt;
			if (!at)
				return;
			const math::Vec4 color = node.id() == _editor.selected() ? kSelected : *sign;
			canvas.list.addTriangle({ at->x - kSign, at->y }, { at->x, at->y - kSign }, { at->x + kSign, at->y }, color);
			canvas.list.addTriangle({ at->x - kSign, at->y }, { at->x + kSign, at->y }, { at->x, at->y + kSign }, color);
		});

		// The boxes of the selected node, and of the ones below it.
		if (scene::Node* const selected = _editor.selectedNode())
		{
			const auto drawBoxes = [&](scene::Node& node) {
				for (const renderer::MeshComponent* const object : node.getComponents<renderer::MeshComponent>())
				{
					const renderer::Mesh* const mesh = _renderer.mesh(object->mesh());
					if (mesh == nullptr || node.transform() == nullptr)
						continue;
					const std::array<math::Vec3, 8> corners = cornersOf(mesh->bounds, node.transform()->worldMatrix());
					for (std::size_t i = 0; i < 8; ++i)
						for (const std::size_t side : { std::size_t{ 1 }, std::size_t{ 2 }, std::size_t{ 4 } })
							if ((i & side) == 0)
								if (const auto segment = _view.toScreen(corners[i], corners[i | side]))
									canvas.list.addLine(segment->from, segment->to, 1.0f, kSelected);
				}
			};
			drawBoxes(*selected);
			forEachNode(*selected, drawBoxes);
		}
		_handles.draw(canvas.list);
		canvas.list.popClip();
	}

	void Viewport::placeHandles()
	{
		_view = ViewportView(_camera.camera(), rect());
		const scene::Node* const node = _editor.selectedNode();
		_handles.place(node != nullptr ? node->transform() : nullptr, _view);
	}

	void Viewport::applyHandles(const math::Vec2& position, bool isDone)
	{
		placeHandles();
		if (!_handles.isDragging())
			return;	// the node is gone
		const std::vector<scene::Component*> components = SceneEditor::componentsOf(*_editor.selectedNode());
		const auto transform = std::find(components.begin(), components.end(), _editor.selectedNode()->transform());
		_editor.setField(_editor.selected(), static_cast<std::size_t>(transform - components.begin()), _handles.field(), _handles.drag(position), isDone);
	}

	scene::Node* Viewport::nodeAt(const math::Vec2& pixel) const
	{
		if (rect().width <= 0.0f || rect().height <= 0.0f)
			return nullptr;
		const ViewportView view(_camera.camera(), rect());
		// The signs are over the objects.
		scene::Node* found = nullptr;
		forEachNode(_editor.scene().root(), [&](scene::Node& node) {
			const std::optional<math::Vec2> at = signOf(node) ? view.toScreen(node.transform()->worldPosition()) : std::nullopt;
			if (at && std::abs(at->x - pixel.x) + std::abs(at->y - pixel.y) <= kSign + 2.0f)
				found = &node;
		});
		if (found != nullptr)
			return found;
		const std::optional<renderer::RayHit> hit = _renderer.raycast(view.rayAt(pixel));
		return hit ? &hit->object->node() : nullptr;
	}

	math::Vec3 Viewport::placeAt(const math::Vec2& pixel) const
	{
		constexpr float kFarthest = 50.0f;
		constexpr float kAhead = 5.0f;
		if (rect().width <= 0.0f || rect().height <= 0.0f)
			return {};
		const geometry::Ray ray = ViewportView(_camera.camera(), rect()).rayAt(pixel);
		if (const std::optional<renderer::RayHit> hit = _renderer.raycast(ray); hit && hit->distance < kFarthest)
			return ray.at(hit->distance);
		const float ground = -ray.origin.y / ray.direction.y;	// infinite if it is flat
		return ray.at(ground > 0.0f && ground < kFarthest ? ground : kAhead);
	}

	void Viewport::showSelected()
	{
		scene::Node* const selected = _editor.selectedNode();
		if (selected == nullptr || selected->transform() == nullptr)
			return;
		geometry::AABB box = geometry::AABB::EMPTY;
		box.merge(selected->transform()->worldPosition());
		const auto add = [&](scene::Node& node) {
			for (const renderer::MeshComponent* const object : node.getComponents<renderer::MeshComponent>())
				if (const renderer::Mesh* const mesh = _renderer.mesh(object->mesh()); mesh != nullptr && node.transform() != nullptr)
					box.merge(mesh->bounds.transformed(node.transform()->worldMatrix()));
		};
		add(*selected);
		forEachNode(*selected, add);
		_camera.show(box.center(), (box.max - box.min).length() / 2.0f);
	}

	bool Viewport::onMousePressed(platform::MouseButton button, const math::Vec2& position)
	{
		if (showsGame())
			return false;
		_mouse = position;
		_isFlying = button == platform::MouseButton::Right;
		if (button == platform::MouseButton::Left)
		{
			placeHandles();
			if (!_handles.press(position))
			{
				const scene::Node* const node = nodeAt(position);
				_editor.select(node != nullptr ? node->id() : 0);
			}
			return true;
		}
		return _isFlying;
	}

	void Viewport::onMouseReleased(platform::MouseButton button, const math::Vec2& position)
	{
		if (button != platform::MouseButton::Left || !_handles.isDragging())
			return;
		applyHandles(position, true);
		_handles.release();
	}

	void Viewport::onMouseMoved(const math::Vec2& position)
	{
		if (showsGame())
			return;
		placeHandles();
		_handles.hover(position);
	}

	void Viewport::onMouseDragged(const math::Vec2& position)
	{
		if (!_isFlying)
		{
			if (_handles.isDragging())
				applyHandles(position, false);
			return;
		}
		_camera.turn({ position.x - _mouse.x, position.y - _mouse.y });
		_mouse = position;
	}

	bool Viewport::onMouseWheel(float notches)
	{
		if (showsGame())
			return false;
		_camera.move({ 0.0f, 0.0f, notches * kMetresPerNotch });
		return true;
	}
}

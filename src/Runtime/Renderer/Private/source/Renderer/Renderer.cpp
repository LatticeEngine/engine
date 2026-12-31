#include "Renderer/Renderer.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numbers>
#include <span>
#include <string>
#include <tuple>
#include <utility>

#include "Geometry/Frustum.h"
#include "Geometry/Intersection.h"
#include "Geometry/Sphere.h"
#include "Geometry/Triangle.h"
#include "LatticeAssert.h"
#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Sampler.h"
#include "RHI/Texture.h"
#include "Renderer/Atmosphere.h"
#include "Renderer/AtmosphereImages.h"
#include "Renderer/Camera.h"
#include "Renderer/DepthPyramid.h"
#include "Renderer/Exposure.h"
#include "Renderer/FillBuffer.h"
#include "Renderer/GeometryBuffers.h"
#include "Renderer/ImagePyramid.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/ShadowChanges.h"
#include "Renderer/ShadowPages.h"
#include "Renderer/ShadowPool.h"
#include "Renderer/Sky.h"
#include "Renderer/SkyConstants.h"
#include "Renderer/SkyLight.h"
#include "Renderer/Surface.h"
#include "Renderer/SurfaceConstants.h"
#include "Renderer/Temporal.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

namespace lattice::renderer {
	/// A point light or a spot of the frame, with what choosing it for an object needs.
	struct LocalLight {
		LocalLightConstants constants;	///< what the shader reads
		geometry::Sphere reach;			///< its position and its range
		float strength{ 0.0f };			///< how strong it looks, in candelas
		math::Vec3 direction{ 0.0f, 0.0f, 1.0f };	///< of a spot
		bool isSpot{ false };
		float cosOuter{ 1.0f };			///< of the outer angle of a spot
		float sinOuter{ 0.0f };
		bool castsShadows{ false };
	};

	namespace {
		/// Of the scene before the tone mapping: colours above 1 (ADR-0021, section 9).
		constexpr rhi::Format kSceneFormat = rhi::Format::RGBA16Float;

		/// Of the depth of the scene, which belongs to the Renderer (ADR-0023, section 4).
		constexpr rhi::Format kDepthFormat = rhi::Format::D32Float;
		/// Of the motion of its pixels: fractions of the image, positive or negative.
		constexpr rhi::Format kMotionFormat = rhi::Format::RG16Float;

		/// How the pipelines read a Vertex, as VertexInput in Shaders/SurfaceVertex.hlsli.
		constexpr std::array<rhi::VertexAttribute, 4> kVertexLayout{ {
			{ .location = 0, .format = rhi::Format::RGB32Float, .offset = offsetof(Vertex, position) },
			{ .location = 1, .format = rhi::Format::RGB32Float, .offset = offsetof(Vertex, normal) },
			{ .location = 2, .format = rhi::Format::RG32Float, .offset = offsetof(Vertex, uv) },
			{ .location = 3, .format = rhi::Format::RGBA32Float, .offset = offsetof(Vertex, tangent) },
		} };

		/// Whether an object placed by world is seen as in a mirror: a negative scale, on one axis or on three.
		bool isMirrored(const math::Mat4& world)
		{
			return world[0].xyz().dotProduct(world[1].xyz().crossProduct(world[2].xyz())) < 0.0f;
		}

		/// Creates the three pipelines of desc, whatever its cullMode. false if one of them fails, which is logged.
		bool createSidePipelines(rhi::Device& device, rhi::PipelineDesc desc, SidePipelines& pipelines)
		{
			for (const rhi::CullMode mode : { rhi::CullMode::None, rhi::CullMode::Back, rhi::CullMode::Front }) {
				desc.cullMode = mode;
				rhi::PipelineHandle& pipeline = pipelines[static_cast<std::size_t>(mode)];
				pipeline = device.createPipeline(desc);
				if (pipeline.isNull())
					return false;
			}
			return true;
		}

		/// The matrix that turns the normals of an object placed by world: the inverse transpose of its
		/// axes, times the size of the determinant. Written with cross products, it also exists for an
		/// object flattened by a scale of 0. The pixel shader brings the normals back to a length of 1.
		math::Mat4 normalMatrix(const math::Mat4& world)
		{
			const math::Vec3 x = world[0].xyz();
			const math::Vec3 y = world[1].xyz();
			const math::Vec3 z = world[2].xyz();
			const float sign = isMirrored(world) ? -1.0f : 1.0f;
			return math::Mat4(math::Mat3::fromColumns(y.crossProduct(z) * sign, z.crossProduct(x) * sign, x.crossProduct(y) * sign));
		}

		/// How strong a light looks: its intensity, by the luminance of its colour (Rec. 709).
		float strength(const Light& light)
		{
			return light.intensity() * light.color().dotProduct(math::Vec3(0.2126f, 0.7152f, 0.0722f));
		}

		/// What the lumens of a point light or of a spot are multiplied by to give candelas. Dividing by
		/// pi for a spot, whatever its angles, keeps its centre as bright when they change.
		float candelasPerLumen(LightType type)
		{
			constexpr float pi = std::numbers::pi_v<float>;
			return type == LightType::Spot ? 1.0f / pi : 1.0f / (4.0f * pi);
		}

		/// Whether a part of the sphere is in the frustum, or close to one of its edges.
		bool touches(const geometry::Frustum& frustum, const geometry::Sphere& sphere)
		{
			for (std::size_t i = 0; i < 6; ++i)
				if (frustum.plane(i).signedDistance(sphere.center) < -sphere.radius)
					return false;
			return true;
		}

		/// Whether the box can be in the cone of a spot. May say yes for a box just outside, never no for
		/// one inside.
		bool isInCone(const LocalLight& light, const geometry::AABB& box)
		{
			const math::Vec3 toBox = box.center() - light.reach.center;
			const math::Vec3 half = box.halfExtents();
			const float along = toBox.dotProduct(light.direction);
			// Entirely behind the spot: the exact test, for floors and walls, far smaller than their sphere.
			const float reach = half.x * std::abs(light.direction.x) + half.y * std::abs(light.direction.y) + half.z * std::abs(light.direction.z);
			if (along + reach < 0.0f)
				return false;

			// Beside the cone: judged by the sphere around the box. The distance from its centre to the
			// side of the cone is negative inside.
			const float aside = std::sqrt(std::max(toBox.squaredLength() - along * along, 0.0f));
			return aside * light.cosOuter - along * light.sinOuter <= half.length();
		}

		/// The light the box gets at its closest point, in lux: the formula of Lighting.hlsli.
		float strengthOn(const LocalLight& light, const geometry::AABB& box)
		{
			if (light.isSpot && !isInCone(light, box))
				return 0.0f;
			const float squareDistance = std::max(geometry::squaredDistance(box, light.reach.center), 1e-4f);
			const float ratio = squareDistance * light.constants.inverseSquareRange;
			const float window = std::max(1.0f - ratio * ratio, 0.0f);
			return light.strength * window * window / squareDistance;
		}

		/// Whether data can be drawn; logs why if not.
		bool isValid(const MeshData& data, std::string_view name)
		{
			if (data.vertices.empty() || data.indices.empty()) {
				LATTICE_LOG_ERROR(Renderer, "Could not create mesh \"{}\": it has {} vertices and {} indices", name, data.vertices.size(), data.indices.size());
				return false;
			}
			if (data.indices.size() % 3 != 0 || data.indices.size() > UINT32_MAX) {
				LATTICE_LOG_ERROR(Renderer, "Could not create mesh \"{}\": {} indices, it takes 3 per triangle and at most {}", name, data.indices.size(), UINT32_MAX);
				return false;
			}
			// The GPU would read outside the buffer.
			for (const std::uint32_t index : data.indices) {
				if (index >= data.vertices.size()) {
					LATTICE_LOG_ERROR(Renderer, "Could not create mesh \"{}\": index {} is past its {} vertices", name, index, data.vertices.size());
					return false;
				}
			}
			// Its box would be wrong, and the object would be culled at random.
			for (std::size_t i = 0; i < data.vertices.size(); ++i) {
				const math::Vec3& position = data.vertices[i].position;
				if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)) {
					LATTICE_LOG_ERROR(Renderer, "Could not create mesh \"{}\": the position of vertex {} is not a finite number", name, i);
					return false;
				}
			}
			return true;
		}
	}

	Renderer::Renderer(rhi::Device& device, const RendererDesc& desc)
		: _device(device)
		, _desc(desc)
		, _geometry(std::make_unique<GeometryBuffers>(device))
		, _shadowChanges(std::make_unique<ShadowChanges>())
	{
	}

	Renderer::~Renderer()
	{
		// They would still call it when they are disabled.
		LATTICE_ASSERT(_objects.empty() && _cameras.empty() && _lights.empty() && _skies.empty(), Renderer, "The scene must be destroyed before its Renderer");
		for (const std::unique_ptr<Surface>& surface : _surfaces)
			destroyPipelines(*surface);
		for (const rhi::PipelineHandle pipeline : _motionPipelines)
			_device.destroy(pipeline);
		_device.destroy(_toneMapping);
		_device.destroy(_depthCopy);
		_device.destroy(_temporalPipeline);
		_device.destroy(_skyPipeline);
		_device.destroy(_skyMotionPipeline);
		_device.destroy(_histogramPipeline);
		_device.destroy(_histogram);
		for (const Measure& measure : _measures)
			_device.destroy(measure.histogram);
		destroyImages();
		for (const rhi::TextureHandle history : _history)
			_device.destroy(history);
		_device.destroy(_noShadowTable);
		_device.destroy(_noShadowMaps);
		_device.destroy(_noSkyCube);
		_device.destroy(_checkerTexture);
		_device.destroy(_whiteTexture);	// the samplers belong to the device
	}

	// ---- Meshes --------------------------------------------------------------------------------

	MeshHandle Renderer::createMesh(const MeshData& data, std::string_view name)
	{
		if (!isValid(data, name))
			return {};

		Mesh mesh;
		if (!_geometry->add(data, name, mesh))
			return {};	// logged
		mesh.bounds = computeBounds(data);
		const math::Vec3 center = (mesh.bounds.min + mesh.bounds.max) * 0.5f;
		for (const Vertex& vertex : data.vertices)
			mesh.radius = std::max(mesh.radius, (vertex.position - center).length());
		if (_desc.keepsTriangles) {
			auto triangles = std::make_shared<MeshTriangles>();
			triangles->positions.reserve(data.vertices.size());
			for (const Vertex& vertex : data.vertices)
				triangles->positions.push_back(vertex.position);
			triangles->indices = data.indices;
			mesh.triangles = std::move(triangles);
		}
		return _meshes.add(mesh);
	}

	void Renderer::destroy(MeshHandle handle)
	{
		if (handle.isNull())
			return;
		const Mesh* destroyed = mesh(handle);
		if (destroyed == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Destroy of a mesh that no longer exists (slot {})", handle.index);
			return;
		}
		_geometry->remove(*destroyed);
		_meshes.remove(handle);
	}

	const Mesh* Renderer::mesh(MeshHandle handle) const noexcept
	{
		return _meshes.get(handle);
	}

	// ---- Materials -----------------------------------------------------------------------------

	MaterialHandle Renderer::createMaterial(const MaterialDesc& desc)
	{
		const Surface* found = surface(desc.surface, desc.masked);
		if (found == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Could not create material \"{}\": its surface {} could not be loaded", desc.name, desc.surface);
			return {};
		}
		return _materials.add(std::make_unique<Material>(*found, std::string(desc.name), desc.twoSided));
	}

	MaterialHandle Renderer::createStandardMaterial(std::string_view name)
	{
		return createStandardMaterial(MaterialDesc{ .name = name });
	}

	MaterialHandle Renderer::createStandardMaterial(const MaterialDesc& desc)
	{
		const MaterialHandle handle = createMaterial(desc);
		if (Material* created = material(handle)) {
			// The other values stay at 0.
			created->set("baseColor", math::Vec4(1.0f, 1.0f, 1.0f, 1.0f));
			created->set("roughness", 0.5f);
		}
		return handle;
	}

	void Renderer::destroy(MaterialHandle handle)
	{
		if (handle.isNull())
			return;
		if (material(handle) == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Destroy of a material that no longer exists (slot {})", handle.index);
			return;
		}
		_materials.remove(handle);
	}

	Material* Renderer::material(MaterialHandle handle) noexcept
	{
		const std::unique_ptr<Material>* found = _materials.get(handle);
		return found != nullptr ? found->get() : nullptr;
	}

	const Material* Renderer::material(MaterialHandle handle) const noexcept
	{
		const std::unique_ptr<Material>* found = _materials.get(handle);
		return found != nullptr ? found->get() : nullptr;
	}

	bool Renderer::createCheckerboard()
	{
		if (!_checkerboard.isNull())
			return true;

		if (_checkerboardFailed)
			return false;
		_checkerboardFailed = true;	// until the end of this function

		// Magenta where the row and the column add up to an even number, black elsewhere.
		constexpr std::uint32_t kSize = 8;
		std::array<std::uint8_t, kSize* kSize * 4> pixels{};	// red, green, blue, alpha
		for (std::uint32_t row = 0; row < kSize; ++row)
			for (std::uint32_t column = 0; column < kSize; ++column) 
			{
				const std::size_t first = (row * kSize + column) * 4;
				const std::uint8_t light = (row + column) % 2 == 0 ? 255 : 0;
				pixels[first + 0] = light;
				pixels[first + 2] = light;
				pixels[first + 3] = 255;
			}

		// The texture: as _whiteTexture in createSurfaceResources, but 8 x 8 and sRGB.
		const rhi::TextureLevel level{ pixels.data() };
		rhi::TextureDesc desc;
		desc.usage = rhi::TextureUsage::Sampled;		// read by the shaders
		desc.format = rhi::Format::RGBA8UnormSrgb;
		desc.width = kSize;
		desc.height = kSize;
		desc.levels = { &level, 1 };					// the full image only, no smaller ones
		desc.name = "Checkerboard";
		_checkerTexture = _device.createTexture(desc);
		if (_checkerTexture.isNull())
			return false;

		_checkerboard = createStandardMaterial("Checkerboard");
		Material* checkerboard = material(_checkerboard);
		if (checkerboard == nullptr)
			return false;	// logged

		// Sharp squares: the closest pixel, not a blend.
		rhi::SamplerDesc sampler;
		sampler.filter = rhi::Filter::Nearest;
		checkerboard->setTexture("baseColorMap", _checkerTexture);
		checkerboard->setSampler("surfaceSampler", _device.createSampler(sampler));

		_checkerboardFailed = false;
		return true;
	}

	MaterialHandle Renderer::materialOf(const MeshComponent& object)
	{
		if (material(object._material))
			return object._material;
		if (!createCheckerboard())
			return {};
		return _checkerboard;
	}

	const Surface* Renderer::surface(std::string_view name, bool isMasked)
	{
		for (const std::unique_ptr<Surface>& loaded : _surfaces)
			if (loaded->name == name && loaded->isMasked == isMasked)
				return loaded.get();

		if (!createSurfaceResources())
			return nullptr;

		// Crate.surface.ps.d3d12.shader, written by lattice_add_surfaces.
		const std::string shaderName = std::string(name) + ".surface";
		const std::optional<rhi::ShaderBytecode> pixelShader = rhi::loadShader(_device.backend(), shaderName, rhi::ShaderStage::Pixel);
		if (!pixelShader)
			return nullptr;

		auto surface = std::make_unique<Surface>();
		surface->name = name;
		surface->isMasked = isMasked;
		surface->defaultTexture = _whiteTexture;
		surface->defaultSampler = _defaultSampler;
		readBindings(*surface, pixelShader->bindings);

		rhi::PipelineDesc desc;
		desc.vertexShader = &*_surfaceVertexShader;
		desc.pixelShader = &*pixelShader;
		desc.vertexAttributes = kVertexLayout;
		desc.vertexStride = sizeof(Vertex);
		desc.renderTargetFormat = kSceneFormat;
		// The first pass wrote the depth: only what is seen is lit (ADR-0023, section 3).
		desc.depthFormat = kDepthFormat;
		desc.depthWrite = false;
		desc.depthCompare = rhi::DepthCompare::Equal;
		desc.name = shaderName;
		if (!createSidePipelines(_device, desc, surface->pipelines) || (isMasked && !addMask(*surface))) {
			destroyPipelines(*surface);
			return nullptr;
		}

		return _surfaces.emplace_back(std::move(surface)).get();
	}

	bool Renderer::addMask(Surface& surface)
	{
		const auto load = [this](const std::string& name, rhi::ShaderStage stage) { return rhi::loadShader(_device.backend(), name, stage); };
		const std::string motionName = surface.name + ".surface.mask";
		const std::string shadowName = surface.name + ".surface.shadow";
		const std::optional<rhi::ShaderBytecode> motionVertex = load("LatticeMotionMask", rhi::ShaderStage::Vertex);
		const std::optional<rhi::ShaderBytecode> motionPixel = load(motionName, rhi::ShaderStage::Pixel);
		const std::optional<rhi::ShaderBytecode> shadowVertex = load("LatticeShadowMask", rhi::ShaderStage::Vertex);
		const std::optional<rhi::ShaderBytecode> shadowPixel = load(shadowName, rhi::ShaderStage::Pixel);
		if (!motionVertex || !motionPixel || !shadowVertex || !shadowPixel)
			return false;
		// What only the alpha needs is missing in the shader of the colours.
		readBindings(surface, motionPixel->bindings);
		readBindings(surface, shadowPixel->bindings);

		rhi::PipelineDesc desc;
		desc.vertexShader = &*motionVertex;
		desc.pixelShader = &*motionPixel;
		desc.vertexAttributes = kVertexLayout;
		desc.vertexStride = sizeof(Vertex);
		desc.renderTargetFormat = kMotionFormat;
		desc.depthFormat = kDepthFormat;
		desc.name = motionName;
		if (!createSidePipelines(_device, desc, surface.motionPipelines))
			return false;
		surface.shadowPipeline = createShadowPipeline(_device, *shadowVertex, &*shadowPixel, shadowName);
		return !surface.shadowPipeline.isNull();
	}

	void Renderer::destroyPipelines(const Surface& surface)
	{
		// A null handle is ignored.
		for (const rhi::PipelineHandle pipeline : surface.pipelines)
			_device.destroy(pipeline);
		for (const rhi::PipelineHandle pipeline : surface.motionPipelines)
			_device.destroy(pipeline);
		_device.destroy(surface.shadowPipeline);
	}

	bool Renderer::createSurfaceResources()
	{
		// Each one is kept once made: after a failure, only what is missing is tried again.
		if (!_surfaceVertexShader) {
			_surfaceVertexShader = rhi::loadShader(_device.backend(), "LatticeSurface", rhi::ShaderStage::Vertex);
			if (!_surfaceVertexShader)
				return false;
		}

		if (_whiteTexture.isNull()) {
			constexpr std::array<std::uint8_t, 4> white{ 255, 255, 255, 255 };
			const rhi::TextureLevel level{ white.data() };
			rhi::TextureDesc desc;
			desc.usage = rhi::TextureUsage::Sampled;
			desc.format = rhi::Format::RGBA8Unorm;
			desc.width = 1;
			desc.height = 1;
			desc.levels = { &level, 1 };
			desc.name = "White";
			_whiteTexture = _device.createTexture(desc);
			if (_whiteTexture.isNull())
				return false;
		}

		const auto createEmpty = [this](rhi::BufferHandle& buffer, std::uint32_t stride, std::string_view name) {
			if (!buffer.isNull())
				return true;
			const std::vector<std::byte> zeros(stride);
			rhi::BufferDesc desc;
			desc.usage = rhi::BufferUsage::Storage;
			desc.size = stride;
			desc.stride = stride;
			desc.initialData = zeros.data();
			desc.name = name;
			buffer = _device.createBuffer(desc);
			return !buffer.isNull();
		};
		if (!createEmpty(_noShadowTable, sizeof(std::uint32_t), "No shadow table") || !createEmpty(_noShadowMaps, sizeof(ShadowMapConstants), "No shadow maps"))
			return false;

		if (_noSkyCube.isNull()) {
			rhi::TextureDesc desc;
			desc.usage = rhi::TextureUsage::Storage;
			desc.format = rhi::Format::RGBA16Float;
			desc.width = 1;
			desc.height = 1;
			desc.isCube = true;
			desc.name = "No sky";
			_noSkyCube = _device.createTexture(desc);
			if (_noSkyCube.isNull())
				return false;
		}

		if (_defaultSampler.isNull()) {
			rhi::SamplerDesc desc;	// linear and repeated
			desc.maxAnisotropy = 8;
			_defaultSampler = _device.createSampler(desc);
		}
		return !_defaultSampler.isNull() && createSkySampler();
	}

	bool Renderer::createSkySampler()
	{
		if (_skySampler.isNull()) {
			rhi::SamplerDesc desc;
			desc.addressU = rhi::AddressMode::Clamp;
			desc.addressV = rhi::AddressMode::Clamp;
			_skySampler = _device.createSampler(desc);
		}
		return !_skySampler.isNull();
	}

	// ---- Objects -------------------------------------------------------------------------------

	void Renderer::add(Camera& camera)
	{
		_cameras.push_back(&camera);
	}

	void Renderer::remove(Camera& camera)
	{
		std::erase(_cameras, &camera);
		// Another camera could be created at the same address.
		if (_previousCamera == &camera)
			_previousCamera = nullptr;
		std::erase_if(_measures, [&](const Measure& measure) {
			if (measure.camera != &camera)
				return false;
			_device.destroy(measure.histogram);
			return true;
		});
	}

	void Renderer::add(Light& light)
	{
		_lights.push_back(&light);
	}

	void Renderer::remove(Light& light)
	{
		std::erase(_lights, &light);
	}

	void Renderer::add(Sky& sky)
	{
		_skies.push_back(&sky);
	}

	void Renderer::remove(Sky& sky)
	{
		std::erase(_skies, &sky);
	}

	void Renderer::add(MeshComponent& object)
	{
		_objects.emplace(&object.node(), &object);
		updateBox(object);
	}

	void Renderer::remove(MeshComponent& object)
	{
		if (object._proxy != geometry::DynamicBVH::NULL_PROXY) {
			_tree.remove(object._proxy);
			object._proxy = geometry::DynamicBVH::NULL_PROXY;
		}
		const auto [first, last] = _objects.equal_range(&object.node());
		_objects.erase(std::find_if(first, last, [&](const auto& entry) { return entry.second == &object; }));
	}

	void Renderer::updateBox(MeshComponent& object)
	{
		const Mesh* drawn = mesh(object._mesh);
		const scene::Transform* transform = object.node().transform();
		if (drawn == nullptr || transform == nullptr) {
			if (object._proxy != geometry::DynamicBVH::NULL_PROXY)
				_tree.remove(object._proxy);
			object._proxy = geometry::DynamicBVH::NULL_PROXY;
			reportMissing(object);
			return;
		}

		geometry::AABB box = drawn->bounds.transformed(transform->worldMatrix());
		// It is drawn anywhere between its last two steps. In the middle too: an object that turns can be
		// wider there than at both ends.
		if (transform->isInterpolatedInHierarchy()) {
			box.merge(drawn->bounds.transformed(transform->renderMatrix(0.0f)));
			box.merge(drawn->bounds.transformed(transform->renderMatrix(0.5f)));
		}
		if (object._proxy == geometry::DynamicBVH::NULL_PROXY)
			object._proxy = _tree.insert(box, reinterpret_cast<std::uintptr_t>(&object));
		else
			_tree.move(object._proxy, box);
	}

	void Renderer::updateBoxes(const scene::Scene& scene)
	{
		for (const scene::Transform* transform : scene.changedTransforms()) {
			const auto [first, last] = _objects.equal_range(&transform->node());
			for (auto it = first; it != last; ++it)
				updateBox(*it->second);
		}
	}

	std::optional<RayHit> Renderer::raycast(const geometry::Ray& ray) const
	{
		std::optional<RayHit> best;
		_tree.raycast(ray, std::numeric_limits<float>::max(), [&](geometry::DynamicBVH::ProxyId proxy, const geometry::Ray&, float farthest) {
			MeshComponent& object = *reinterpret_cast<MeshComponent*>(static_cast<std::uintptr_t>(_tree.userData(proxy)));
			const Mesh* const drawn = mesh(object._mesh);
			const scene::Transform* const transform = object.node().transform();
			if (drawn == nullptr || transform == nullptr || transform->worldMatrix().determinant() == 0.0f)
				return farthest;	// flat: it has no inside to go back to

			// The ray goes into the space of the mesh: cheaper than all the triangles out of it.
			const math::Mat4 toMesh = transform->worldMatrix().inverse();
			const math::Vec3 origin = (toMesh * math::Vec4(ray.origin, 1.0f)).xyz();
			const math::Vec3 direction = (toMesh * math::Vec4(ray.direction, 0.0f)).xyz();
			const float length = direction.length();	// of one metre of the world, there
			const geometry::Ray local(origin, direction / length);

			const auto keep = [&](const std::optional<float>& distance) {
				if (!distance || *distance / length >= farthest)
					return;
				farthest = *distance / length;
				best = RayHit{ &object, farthest };
			};
			if (drawn->triangles == nullptr) {
				keep(geometry::raycast(local, drawn->bounds));
				return farthest;
			}
			const MeshTriangles& triangles = *drawn->triangles;
			for (std::size_t i = 0; i + 2 < triangles.indices.size(); i += 3)
				keep(geometry::raycast(local, geometry::Triangle(triangles.positions[triangles.indices[i]],
					triangles.positions[triangles.indices[i + 1]], triangles.positions[triangles.indices[i + 2]])));
			return farthest;
		});
		return best;
	}

	void Renderer::reportMissing(MeshComponent& object)
	{
		const bool noMesh = !object._mesh.isNull() && mesh(object._mesh) == nullptr;
		const bool noMaterial = !object._material.isNull() && material(object._material) == nullptr;
		if (object._missingLogged || (!noMesh && !noMaterial))
			return;
		object._missingLogged = true;
		if (noMesh)
			LATTICE_LOG_ERROR(Renderer, "The node \"{}\" is not drawn: its mesh no longer exists", object.node().name());
		else
			LATTICE_LOG_ERROR(Renderer, "The node \"{}\" is drawn with a checkerboard: its material no longer exists", object.node().name());
	}

	// ---- The frame -----------------------------------------------------------------------------

	const Camera* Renderer::activeCamera() const noexcept
	{
		return findCamera();
	}

	Camera* Renderer::findCamera() const noexcept
	{
		// The first of the highest.
		const auto it = std::max_element(_cameras.begin(), _cameras.end(),
			[](const Camera* a, const Camera* b) { return a->priority() < b->priority(); });
		return it != _cameras.end() ? *it : nullptr;
	}

	void Renderer::collectDraws(const geometry::Frustum& frustum, const math::Vec3& eye, float alpha)
	{
		_draws.clear();
		_objectLights.clear();
		_tree.query(frustum, [&](geometry::DynamicBVH::ProxyId proxy) {
			MeshComponent& object = *reinterpret_cast<MeshComponent*>(static_cast<std::uintptr_t>(_tree.userData(proxy)));
			reportMissing(object);	// even if it is drawn, with the checkerboard
			const MaterialHandle drawnWith = materialOf(object);
			const Material* used = material(drawnWith);
			const scene::Transform* transform = object.node().transform();
			if (used == nullptr || mesh(object._mesh) == nullptr || transform == nullptr)
				return true;
			const math::Vec3 toObject = _tree.fatAABB(proxy).center() - eye;
			object._draw = static_cast<std::uint32_t>(_draws.size());
			const bool mirrored = isMirrored(transform->renderMatrix(alpha));
			const rhi::PipelineHandle motion = used->isMasked() ? used->motionPipeline(mirrored) : _motionPipelines[static_cast<std::size_t>(used->cullMode(mirrored))];
			_draws.push_back({ used->pipeline(mirrored), motion, used->isMasked(), drawnWith.index, toObject.squaredLength(), &object, object._draw });
			_objectLights.emplace_back();
			return true;
		});

		assignLights();

		// Those with holes last: they cost more, and what the others hide costs nothing. Then the changes that cost the most first; then from near to far, so that the depth test spares
		// the pixels hidden behind. The proxy keeps the order the same from one frame to the next.
		std::sort(_draws.begin(), _draws.end(), [](const Draw& a, const Draw& b) {
			return std::tie(a.isMasked, a.pipeline.index, a.material, a.distance, a.object->_proxy)
				< std::tie(b.isMasked, b.pipeline.index, b.material, b.distance, b.object->_proxy);
		});
	}

	bool Renderer::createPasses()
	{
		if (!_toneMapping.isNull())
			return true;
		if (_passesFailed)
			return false;
		_passesFailed = true;	// until the end of this function

		const auto load = [this](std::string_view name, rhi::ShaderStage stage) { return rhi::loadShader(_device.backend(), name, stage); };
		const std::optional<rhi::ShaderBytecode> motionVertex = load("LatticeMotion", rhi::ShaderStage::Vertex);
		const std::optional<rhi::ShaderBytecode> motionPixel = load("LatticeMotion", rhi::ShaderStage::Pixel);
		const std::optional<rhi::ShaderBytecode> fullScreen = load("LatticeFullScreen", rhi::ShaderStage::Vertex);
		const std::optional<rhi::ShaderBytecode> toneMapping = load("LatticeToneMapping", rhi::ShaderStage::Pixel);
		const std::optional<rhi::ShaderBytecode> depthCopy = load("LatticeDepthCopy", rhi::ShaderStage::Pixel);

		if (motionVertex && motionPixel && _motionPipelines.back().isNull()) {
			rhi::PipelineDesc desc;
			desc.vertexShader = &*motionVertex;
			desc.pixelShader = &*motionPixel;
			// It only reads the position, the first one.
			desc.vertexAttributes = std::span(kVertexLayout).first(1);
			desc.vertexStride = sizeof(Vertex);
			desc.renderTargetFormat = kMotionFormat;
			desc.depthFormat = kDepthFormat;
			desc.name = "Depth and motion";
			createSidePipelines(_device, desc, _motionPipelines);
		}
		const bool hasDepth = _desc.depthFormat != rhi::Format::Unknown;
		if (hasDepth && fullScreen && depthCopy) {
			rhi::PipelineDesc desc;	// one triangle over the whole target, which only writes depth
			desc.vertexShader = &*fullScreen;
			desc.pixelShader = &*depthCopy;
			desc.depthFormat = _desc.depthFormat;
			desc.name = "Depth copy";
			_depthCopy = _device.createPipeline(desc);
		}
		if (fullScreen && toneMapping && !_motionPipelines.back().isNull() && (!hasDepth || !_depthCopy.isNull())) {
			rhi::PipelineDesc desc;	// neither vertices nor depth: one triangle over the whole target
			desc.vertexShader = &*fullScreen;
			desc.pixelShader = &*toneMapping;
			desc.renderTargetFormat = _desc.targetFormat;
			desc.name = "Tone mapping";
			_toneMapping = _device.createPipeline(desc);
		}
		if (_toneMapping.isNull()) {
			LATTICE_LOG_ERROR(Renderer, "The scene is not drawn: the pipelines of the Renderer could not be created. Does the program call lattice_add_surfaces?");
			return false;
		}
		_passesFailed = false;
		return true;
	}

	bool Renderer::createTemporal()
	{
		if (!_temporalPipeline.isNull())
			return true;
		if (_temporalFailed)
			return false;

		if (const std::optional<rhi::ShaderBytecode> shader = rhi::loadShader(_device.backend(), "LatticeTemporal", rhi::ShaderStage::Compute)) {
			rhi::SamplerDesc sampler;
			sampler.addressU = rhi::AddressMode::Clamp;
			sampler.addressV = rhi::AddressMode::Clamp;
			_historySampler = _device.createSampler(sampler);

			rhi::ComputePipelineDesc pipeline;
			pipeline.computeShader = &*shader;
			pipeline.name = "Temporal anti-aliasing";
			if (!_historySampler.isNull())
				_temporalPipeline = _device.createComputePipeline(pipeline);
		}
		_temporalFailed = _temporalPipeline.isNull();
		if (_temporalFailed)
			LATTICE_LOG_ERROR(Renderer, "The temporal anti-aliasing does not work: the scene is drawn without it");
		return !_temporalFailed;
	}

	void Renderer::destroyImages()
	{
		// Released once no frame uses them. A null handle is ignored.
		_device.destroy(_sceneTexture);
		_device.destroy(_motionTexture);
		_device.destroy(_sceneDepth);
	}

	bool Renderer::prepareScene(const RenderTargets& targets, std::uint32_t width, std::uint32_t height, bool temporal)
	{
		if (!createPasses())
			return false;

		// Also when the last creation failed: tried again at another size only.
		if (width != _sceneWidth || height != _sceneHeight) {
			destroyImages();
			_sceneWidth = width;
			_sceneHeight = height;

			rhi::TextureDesc desc;
			desc.width = width;
			desc.height = height;
			desc.usage = rhi::TextureUsage::RenderTarget;
			desc.format = kMotionFormat;
			desc.name = "Motion";
			_motionTexture = _device.createTexture(desc);
			desc.format = kSceneFormat;
			desc.clearColor = targets.clearColor;
			desc.name = "Scene";
			_sceneTexture = _device.createTexture(desc);
			desc.usage = rhi::TextureUsage::DepthTarget;
			desc.format = kDepthFormat;
			desc.name = "Scene depth";
			_sceneDepth = _device.createTexture(desc);
			if (_sceneTexture.isNull() || _motionTexture.isNull() || _sceneDepth.isNull())
				LATTICE_LOG_ERROR(Renderer, "The scene is not drawn: its images of {} x {} could not be created", width, height);
		}

		// Without anti-aliasing, their memory is given back.
		const std::uint32_t historyWidth = temporal ? targets.width : 0;
		const std::uint32_t historyHeight = temporal ? targets.height : 0;
		if (historyWidth != _historyWidth || historyHeight != _historyHeight) {
			_historyWidth = historyWidth;
			_historyHeight = historyHeight;
			_historyFilled = false;
			for (rhi::TextureHandle& history : _history) {
				_device.destroy(history);
				history = {};
				if (!temporal)
					continue;
				rhi::TextureDesc desc;
				desc.usage = rhi::TextureUsage::Storage;
				desc.format = kSceneFormat;
				desc.width = historyWidth;
				desc.height = historyHeight;
				desc.name = "History";
				history = _device.createTexture(desc);
			}
			if (temporal && (_history[0].isNull() || _history[1].isNull()))
				LATTICE_LOG_ERROR(Renderer, "The scene is not drawn: the images of its anti-aliasing, of {} x {}, could not be created", historyWidth, historyHeight);
		}
		return !_sceneTexture.isNull() && !_motionTexture.isNull() && !_sceneDepth.isNull()
			&& (!temporal || (!_history[0].isNull() && !_history[1].isNull()));
	}

	bool Renderer::createHistogram()
	{
		if (!_histogramPipeline.isNull())
			return true;
		if (_histogramFailed)
			return false;

		if (const std::optional<rhi::ShaderBytecode> shader = rhi::loadShader(_device.backend(), "LatticeHistogram", rhi::ShaderStage::Compute)) {
			rhi::BufferDesc buffer;
			buffer.usage = rhi::BufferUsage::Storage;
			buffer.size = sizeof(Histogram);
			buffer.stride = sizeof(std::uint32_t);
			buffer.name = "Histogram";
			_histogram = _device.createBuffer(buffer);

			rhi::ComputePipelineDesc pipeline;
			pipeline.computeShader = &*shader;
			pipeline.name = "Histogram";
			if (!_histogram.isNull())
				_histogramPipeline = _device.createComputePipeline(pipeline);
		}
		_histogramFailed = _histogramPipeline.isNull();
		if (_histogramFailed)
			LATTICE_LOG_ERROR(Renderer, "The automatic exposure does not work: the brightness of the scene cannot be measured");
		return !_histogramFailed;
	}

	void Renderer::measureScene(rhi::CommandList& commandList, const Camera& camera, bool hasSky)
	{
		if (!createHistogram())
			return;

		HistogramConstants constants;
		constants.width = _sceneWidth;
		constants.height = _sceneHeight;
		constants.exposure = camera.exposureFactor();
		constants.hasDepth = hasSky ? 0 : 1;	// 0: every pixel counts

		constexpr Histogram kEmpty{};
		fillBuffer(commandList, _histogram, kEmpty.data(), sizeof(kEmpty), rhi::ResourceState::ShaderWrite);
		commandList.setComputePipeline(_histogramPipeline);
		commandList.setConstants(0, constants);
		commandList.setTexture(0, _sceneTexture);
		commandList.setTexture(1, _sceneDepth);
		commandList.setStorageBuffer(0, _histogram);
		commandList.dispatch((_sceneWidth + 7) / 8, (_sceneHeight + 7) / 8);	// groups of 8 x 8 pixels
		commandList.barrier(_histogram, rhi::ResourceState::ShaderWrite, rhi::ResourceState::CopySource);

		// At most one per frame in flight, and the one being recorded: more means lists that were never
		// submitted, whose results never come.
		if (_measures.size() > rhi::kFramesInFlight + 1) {
			_device.destroy(_measures.front().histogram);
			_measures.erase(_measures.begin());
		}
		const rhi::ReadbackHandle readback = commandList.readBuffer(_histogram, 0, sizeof(Histogram));
		if (!readback.isNull())
			_measures.push_back({ readback, &camera, camera._exposureVersion });
		commandList.barrier(_histogram, rhi::ResourceState::CopySource, rhi::ResourceState::ShaderRead);
	}

	std::optional<float> Renderer::takeMeasure(const Camera& camera)
	{
		std::optional<float> newest;
		std::size_t kept = 0;
		for (const Measure& measure : _measures) {
			if (measure.camera != &camera || measure.version != camera._exposureVersion || camera.exposureMode() == ExposureMode::Manual) {
				_device.destroy(measure.histogram);
				continue;
			}
			const std::optional<rhi::ReadbackData> data = _device.takeReadback(measure.histogram);
			if (!data) {
				_measures[kept++] = measure;	// not there yet
				continue;
			}
			Histogram histogram{};
			std::memcpy(histogram.data(), data->pixels.data(), std::min(sizeof(histogram), data->pixels.size()));
			// Nothing was drawn: the last measure stays.
			if (const std::optional<float> exposure = measureExposure(histogram))
				newest = exposure;
		}
		_measures.resize(kept);
		return newest;
	}

	void Renderer::setShadowSettings(const ShadowSettings& settings) noexcept
	{
		LATTICE_ASSERT(std::has_single_bit(settings.poolSize) && settings.poolSize >= 1024 && settings.poolSize <= 16384, Renderer,
			"ShadowSettings: poolSize must be a power of 2, from 1024 to 16384");
		LATTICE_ASSERT(std::isfinite(settings.distance) && settings.distance > 0.0f, Renderer, "ShadowSettings: the distance must be finite and above 0");
		LATTICE_ASSERT(settings.samples >= 1 && settings.samples <= 64, Renderer, "ShadowSettings: samples must be from 1 to 64");
		_shadowSettings = settings;
	}

	void Renderer::setReflectionSettings(const ReflectionSettings& settings) noexcept
	{
		LATTICE_ASSERT(settings.maxRoughness >= 0.0f && settings.maxRoughness <= 1.0f, Renderer, "ReflectionSettings: maxRoughness must be from 0 to 1");
		LATTICE_ASSERT(settings.steps >= 1 && settings.steps <= 256, Renderer, "ReflectionSettings: steps must be from 1 to 256");
		_reflectionSettings = settings;
	}

	bool Renderer::prepareReflections(const RenderTargets& targets)
	{
		if (!_reflectionSettings.screen) {
			// Their memory is given back.
			_depthPyramid.reset();
			_imagePyramid.reset();
			return false;
		}
		if (_reflectionsFailed)
			return false;
		if (_depthPyramid == nullptr)
			_depthPyramid = DepthPyramid::create(_device);
		if (_imagePyramid == nullptr)
			_imagePyramid = ImagePyramid::create(_device);
		if (_skyLight == nullptr)
			_skyLight = SkyLight::create(_device);	// for its table
		_reflectionsFailed = _depthPyramid == nullptr || _imagePyramid == nullptr || _skyLight == nullptr;
		if (_reflectionsFailed) {
			LATTICE_LOG_ERROR(Renderer, "The screen reflections do not work: only the sky is reflected");
			return false;
		}
		const bool hasDepth = _depthPyramid->resize(_sceneWidth, _sceneHeight);
		return _imagePyramid->resize(targets.width, targets.height) && hasDepth;
	}

	rhi::TextureHandle Renderer::depthPyramid() const noexcept
	{
		return _depthPyramid != nullptr ? _depthPyramid->texture() : rhi::TextureHandle{};
	}

	rhi::TextureHandle Renderer::imagePyramid() const noexcept
	{
		return _imagePyramid != nullptr ? _imagePyramid->texture() : rhi::TextureHandle{};
	}

	bool Renderer::prepareShadows()
	{
		if (_shadowsFailed)
			return false;
		if (_shadowPages == nullptr)
			_shadowPages = ShadowPages::create(_device);
		if (_shadowPool == nullptr)
			_shadowPool = ShadowPool::create(_device);
		_shadowsFailed = _shadowPages == nullptr || _shadowPool == nullptr || _shadowPool->resize(_shadowSettings.poolSize) == 0;
		if (_shadowsFailed)
			LATTICE_LOG_ERROR(Renderer, "The shadows do not work: the scene is drawn without them");
		return !_shadowsFailed;
	}

	void Renderer::collectShadowLights(std::uint32_t firstMap)
	{
		_shadowLights.clear();
		_localMaps.clear();
		_shadowOrder.clear();
		std::uint32_t needed = 0;
		for (std::uint32_t i = 0; i < _localLights.size(); ++i) {
			if (!_localLights[i].castsShadows)
				continue;
			_shadowOrder.push_back(i);
			needed += _localLights[i].isSpot ? 1 : kCubeFaces;
		}
		if (needed > kMaxLocalMaps) {
			if (!_tooManyShadowsLogged)
				LATTICE_LOG_WARN(Renderer, "The point and spot lights in view need {} shadow maps: only the strongest ones have shadows, up to {} maps", needed, kMaxLocalMaps);
			_tooManyShadowsLogged = true;
			// Stable: among equals, the first ones stay, and the shadows do not flicker.
			std::stable_sort(_shadowOrder.begin(), _shadowOrder.end(), [this](std::uint32_t a, std::uint32_t b) { return _localLights[a].strength > _localLights[b].strength; });
		}

		for (const std::uint32_t index : _shadowOrder) {
			LocalLight& light = _localLights[index];
			ShadowLightConstants shadow;
			shadow.position = light.reach.center;
			shadow.range = light.reach.radius;
			shadow.sourceRadius = light.constants.sourceRadius;
			shadow.mapCount = light.isSpot ? 1 : kCubeFaces;
			shadow.firstMap = static_cast<std::uint32_t>(_localMaps.size());
			if (shadow.firstMap + shadow.mapCount > kMaxLocalMaps)
				break;
			if (light.isSpot) {
				shadow.direction = light.direction;
				shadow.cosOuter = light.cosOuter;
				_localMaps.push_back(makeSpotMap(shadow.position, light.direction, std::atan2(light.sinOuter, light.cosOuter), shadow.range));
			}
			else {
				const auto faces = makePointMaps(shadow.position, shadow.range);
				_localMaps.insert(_localMaps.end(), faces.begin(), faces.end());
			}
			light.constants.firstShadowMap = firstMap + shadow.firstMap;
			light.constants.shadowMapCount = shadow.mapCount;
			_shadowLights.push_back(shadow);
		}
	}

	namespace {
		// How much a matrix can lengthen a vector, at most: exactly that for a rotation and a scale, a little more if the
		// scales of the parents lean the object.
		float largestScale(const math::Mat4& world) noexcept
		{
			const std::array<math::Vec3, 3> axes{ world[0].xyz(), world[1].xyz(), world[2].xyz() };
			float largest = 0.0f;
			for (const math::Vec3& axis : axes) {
				float sum = 0.0f;
				for (const math::Vec3& other : axes)
					sum += std::abs(axis.dotProduct(other));
				largest = std::max(largest, sum);
			}
			return std::sqrt(largest);
		}
	}

	void Renderer::collectCasters(float alpha)
	{
		_casters.clear();
		_casterBlocks.clear();
		_shadowChanges->begin();
		for (const auto& [node, object] : _objects) {
			const Mesh* used = mesh(object->_mesh);
			const scene::Transform* transform = node->transform();
			// As the camera draws it: without a material, the checkerboard casts a shadow too.
			const MaterialHandle drawnWith = materialOf(*object);
			const Material* look = material(drawnWith);
			if (!object->_castsShadows || used == nullptr || transform == nullptr || look == nullptr)
				continue;

			// One or two blocks in most games, and as many again for each material with holes.
			const Material* mask = look->isMasked() ? look : nullptr;
			auto block = std::find_if(_casterBlocks.begin(), _casterBlocks.end(), [&](const ShadowBlock& known) { return known.vertices == used->vertices && known.mask == mask; });
			if (block == _casterBlocks.end())
				block = _casterBlocks.insert(block, { used->vertices, used->indices, 0, mask });
			++block->objectCount;

			ShadowObjectConstants& caster = _casters.emplace_back();
			caster.world = transform->renderMatrix(alpha);
			// Not the one of _tree: it has a margin, and would touch pages for nothing.
			const geometry::AABB box = used->bounds.transformed(caster.world);
			caster.boxMin = box.min;
			caster.boxMax = box.max;
			caster.radius = used->radius * largestScale(caster.world);
			caster.indexCount = used->indexCount;
			caster.firstIndex = used->firstIndex;
			caster.baseVertex = static_cast<std::int32_t>(used->firstVertex);
			caster.block = static_cast<std::uint32_t>(block - _casterBlocks.begin());
			if (mask != nullptr)
				_shadowChanges->add(object, object->_mesh, caster, drawnWith, mask->version());
			else
				_shadowChanges->add(object, object->_mesh, caster);
		}
	}

	bool Renderer::updateShadows(rhi::CommandList& commandList, FrameConstants& frame, float alpha, bool isTemporal)
	{
		_clipmaps.clear();
		if (_draws.empty())
			return false;
		for (const Light* light : _directionalLights) {
			if (!light->castsShadows())
				continue;
			_clipmaps.push_back(makeClipmap(light->direction(alpha), frame.eye, _tree.bounds(), _shadowSettings.distance));
			_clipmaps.back().sourceSize = std::tan(light->sourceAngle() * 0.5f);
		}
		const bool hasLocal = std::any_of(_localLights.begin(), _localLights.end(), [](const LocalLight& light) { return light.castsShadows; });
		if ((_clipmaps.empty() && !hasLocal) || !prepareShadows())
			return false;
		collectCasters(alpha);

		frame.shadowDistance = _shadowSettings.distance;
		frame.shadowSamples = _shadowSettings.samples;
		frame.shadowTurn = isTemporal ? static_cast<std::uint32_t>(_frameNumber % 64) : 0;
		std::uint32_t mapCount = 0;
		for (std::size_t i = 0; i < _directionalLights.size(); ++i) {
			if (!_directionalLights[i]->castsShadows())
				continue;
			frame.directionalLights[i].firstShadowMap = mapCount;
			frame.directionalLights[i].shadowMapCount = _clipmaps.front().levelCount;
			mapCount += _clipmaps.front().levelCount;
		}
		collectShadowLights(mapCount);

		ShadowView view;
		view.depth = _sceneDepth;
		view.width = _sceneWidth;
		view.height = _sceneHeight;
		view.viewProjection = frame.viewProjection;
		view.pixelSize = frame.pixelSize;
		view.eye = frame.eye;
		view.distance = frame.shadowDistance;
		view.poolSize = _shadowPool->resize(_shadowSettings.poolSize);	// the real one: it can be smaller
		view.clipmaps = _clipmaps;
		view.lights = _shadowLights;
		view.localMaps = _localMaps;
		view.changes = _shadowChanges->end();
		view.keepsPages = !_shadowPool->hasLostPages() && _shadowSettings.cache;
		commandList.barrier(_sceneDepth, rhi::ResourceState::DepthWrite, rhi::ResourceState::ShaderRead);
		_shadowPages->update(commandList, view);
		commandList.barrier(_sceneDepth, rhi::ResourceState::ShaderRead, rhi::ResourceState::DepthWrite);
		_shadowPool->draw(commandList, *_shadowPages, frame, _casters, _casterBlocks);
		_shadowTable = _shadowPages->table();
		_shadowTexture = _shadowPool->texture();
		const ShadowUsage usage = _shadowPages->usage();
		_stats.shadowPages = usage.pages;
		_stats.shadowCoarser = usage.coarser;
		return true;
	}

	void Renderer::render(rhi::CommandList& commandList, const RenderTargets& targets, float alpha, float deltaTime, Camera* camera)
	{
		_stats = {};
		_shadowTable = {};
		_shadowTexture = {};
		_stats.objects = static_cast<std::uint32_t>(_objects.size());
		if (targets.width == 0 || targets.height == 0)
			return;

		if (!targets.depth.isNull())
			commandList.clearDepth(targets.depth);

		if (camera == nullptr)
			camera = findCamera();
		const bool hasCamera = camera != nullptr && camera->node().transform() != nullptr;
		const bool temporal = hasCamera && camera->antiAliasing() == AntiAliasing::Temporal && createTemporal();
		const float scale = temporal ? camera->renderScale() : 1.0f;
		if (!hasCamera || !prepareScene(targets, scaledSize(targets.width, scale), scaledSize(targets.height, scale), temporal)) {
			commandList.clearRenderTarget(targets.color, targets.clearColor);
			_previousCamera = nullptr;
			return;
		}

		// Before anything uses the exposure: it is the same for the whole frame.
		camera->adaptExposure(takeMeasure(*camera), deltaTime);
		const float exposure = camera->exposureFactor();

		// Whether the previous image shows the same thing, a moment before.
		const bool isNext = _previousCamera == camera && _previousVersion == camera->_historyVersion;
		const bool hasHistory = temporal && isNext && _historyFilled;
		_jitterIndex = hasHistory ? (_jitterIndex + 1) % jitterCount(scale) : 0;
		const math::Vec2 jitter = temporal ? jitterAt(_jitterIndex) : math::Vec2(0.0f, 0.0f);

		++_frameNumber;
		FrameConstants frame;
		frame.exposure = exposure;
		const float aspect = static_cast<float>(targets.width) / static_cast<float>(targets.height);
		const Sky* sky = findSky();
		SkyConstants skyConstants;
		prepareObjects(frame, sky, skyConstants, *camera, aspect, alpha, jitter, isNext);
		const math::Mat4 projection = camera->projectionMatrix(aspect);
		frame.pixelSize = 2.0f / (projection[1][1] * static_cast<float>(_sceneHeight));
		_previousCamera = camera;
		_previousVersion = camera->_historyVersion;
		_previousViewProjection = frame.stillViewProjection;
		if (sky != nullptr) {
			aimSky(skyConstants, frame, *camera, aspect, alpha, jitter);
			const bool isNewView = 0 < _atmosphere->update(commandList, { sky->groundColor(), sky->haze(), skyConstants.toSun.y, skyConstants.height });
			_skyLight->update(commandList, _atmosphere->view(), isNewView, skyConstants.toSun, skyConstants.height);
		}

		// 1. The depth and the motion of the objects, and the motion of the sky between them.
		commandList.clearDepth(_sceneDepth);
		commandList.clearRenderTarget(_motionTexture, { 0.0f, 0.0f, 0.0f, 1.0f });
		commandList.setRenderTarget(_motionTexture, _sceneDepth);
		const auto setSceneArea = [&] {
			commandList.setViewport({ 0.0f, 0.0f, static_cast<float>(_sceneWidth), static_cast<float>(_sceneHeight) });
			commandList.setScissor({ 0, 0, _sceneWidth, _sceneHeight });
		};
		setSceneArea();
		if (!_draws.empty())
			commandList.setConstants(kFrameSlot, frame);
		drawMotion(commandList, mipBiasFor(scale));
		if (sky != nullptr)
			drawSkyMotion(commandList, skyConstants);
		commandList.barrier(_motionTexture, rhi::ResourceState::RenderTarget, rhi::ResourceState::ShaderRead);
		const bool hasReflections = prepareReflections(targets);
		if (hasReflections) {
			commandList.barrier(_sceneDepth, rhi::ResourceState::DepthWrite, rhi::ResourceState::ShaderRead);
			_depthPyramid->update(commandList, _sceneDepth);
			commandList.barrier(_sceneDepth, rhi::ResourceState::ShaderRead, rhi::ResourceState::DepthWrite);
			_skyLight->prepareTable(commandList);
			if (isNext && _imagePyramid->isFilled()) {
				frame.reflectionSteps = _reflectionSettings.steps;
				frame.sceneSize = math::Vec2(static_cast<float>(_sceneWidth), static_cast<float>(_sceneHeight));
				frame.maxReflectionRoughness = _reflectionSettings.maxRoughness;
				frame.reflectionExposure = exposure / _imageExposure;
				frame.depthToDistance = math::Vec2(projection[2][2], projection[3][2]);
				frame.depthLevels = _depthPyramid->levelCount();
			}
		}

		// 2. The shadows they need.
		const bool hasShadows = updateShadows(commandList, frame, alpha, temporal);
		if (hasShadows)
			setSceneArea();
		if (!_draws.empty()) {	// these resources exist once there is a surface
			commandList.setConstants(kFrameSlot, frame);	// again: the passes above use this slot
			commandList.setTexture(kShadowPoolSlot, hasShadows ? _shadowTexture : _whiteTexture);
			commandList.setBuffer(kShadowTableSlot, hasShadows ? _shadowTable : _noShadowTable);
			commandList.setBuffer(kShadowMapsSlot, hasShadows ? _shadowPages->maps() : _noShadowMaps);
			commandList.setBuffer(kShadowCountersSlot, hasShadows ? _shadowPages->counters() : _noShadowTable);
			commandList.setTexture(kSkyCubeSlot, sky != nullptr ? _skyLight->cube() : _noSkyCube);
			commandList.setTexture(kReflectionTableSlot, sky != nullptr || hasReflections ? _skyLight->table() : _whiteTexture);
			commandList.setTexture(kSkyColorsSlot, sky != nullptr ? _skyLight->colors() : _whiteTexture);
			commandList.setSampler(kSkySamplerSlot, _skySampler);
			commandList.setTexture(kDepthPyramidSlot, hasReflections ? _depthPyramid->texture() : _whiteTexture);
			commandList.setTexture(kImagePyramidSlot, hasReflections ? _imagePyramid->texture() : _whiteTexture);
			commandList.setTexture(kMotionSlot, _motionTexture);
		}

		// 3. Their colours, which can be above 1.
		commandList.clearRenderTarget(_sceneTexture, targets.clearColor);
		commandList.setRenderTarget(_sceneTexture, _sceneDepth);
		drawColors(commandList, mipBiasFor(scale));
		if (sky != nullptr)
			drawSky(commandList, skyConstants);	// last: what is hidden costs nothing

		commandList.barrier(_sceneTexture, rhi::ResourceState::RenderTarget, rhi::ResourceState::ShaderRead);
		commandList.barrier(_sceneDepth, rhi::ResourceState::DepthWrite, rhi::ResourceState::ShaderRead);

		if (hasShadows) {
			_shadowPages->finish(commandList);
			_shadowPool->finish(commandList);
		}

		// 4. Their brightness, for the exposure of the next frames.
		if (camera->exposureMode() == ExposureMode::Automatic)
			measureScene(commandList, *camera, sky != nullptr);

		// 5. The previous images.
		if (temporal)
			blendHistory(commandList, targets, jitter, exposure, hasHistory);

		// 6. This image, for the reflections of the next one.
		const rhi::TextureHandle image = temporal ? _history[_currentHistory] : _sceneTexture;
		if (hasReflections) {
			_imagePyramid->update(commandList, image);
			_imageExposure = exposure;
		}

		// 7. The tone mapping. It writes every pixel of the target: no need to clear it.
		ToneMappingConstants toneMapping;
		toneMapping.sharpness = temporal ? camera->sharpness() : 0.0f;
		commandList.setRenderTarget(targets.color);
		commandList.setViewport({ 0.0f, 0.0f, static_cast<float>(targets.width), static_cast<float>(targets.height) });
		commandList.setScissor({ 0, 0, targets.width, targets.height });
		commandList.setPipeline(_toneMapping);
		commandList.setConstants(0, toneMapping);
		commandList.setTexture(0, image);
		commandList.draw(3);

		// 8. The depth, for what is drawn on top.
		if (!targets.depth.isNull() && !_depthCopy.isNull()) {
			DepthCopyConstants copy;
			copy.ratio = math::Vec2(static_cast<float>(_sceneWidth) / static_cast<float>(targets.width),
				static_cast<float>(_sceneHeight) / static_cast<float>(targets.height));
			commandList.setRenderTarget({}, targets.depth);
			commandList.setPipeline(_depthCopy);
			commandList.setConstants(0, copy);
			commandList.setTexture(0, _sceneDepth);
			commandList.draw(3);
		}

		commandList.barrier(_sceneTexture, rhi::ResourceState::ShaderRead, rhi::ResourceState::RenderTarget);
		commandList.barrier(_motionTexture, rhi::ResourceState::ShaderRead, rhi::ResourceState::RenderTarget);
		commandList.barrier(_sceneDepth, rhi::ResourceState::ShaderRead, rhi::ResourceState::DepthWrite);
	}

	void Renderer::blendHistory(rhi::CommandList& commandList, const RenderTargets& targets, const math::Vec2& jitter, float exposure, bool hasHistory)
	{
		const rhi::TextureHandle previous = _history[_currentHistory];
		_currentHistory = 1 - _currentHistory;
		const rhi::TextureHandle current = _history[_currentHistory];

		TemporalConstants constants;
		constants.sceneWidth = _sceneWidth;
		constants.sceneHeight = _sceneHeight;
		constants.windowWidth = targets.width;
		constants.windowHeight = targets.height;
		constants.jitter = jitter;
		constants.exposureRatio = hasHistory ? exposure / _historyExposure : 1.0f;
		constants.hasHistory = hasHistory ? 1 : 0;

		commandList.barrier(current, rhi::ResourceState::ShaderRead, rhi::ResourceState::ShaderWrite);
		commandList.setComputePipeline(_temporalPipeline);
		commandList.setConstants(0, constants);
		commandList.setTexture(0, _sceneTexture);
		commandList.setTexture(1, _sceneDepth);
		commandList.setTexture(2, _motionTexture);
		commandList.setTexture(3, previous);
		commandList.setSampler(0, _historySampler);
		commandList.setStorageTexture(0, current);
		commandList.dispatch((targets.width + 7) / 8, (targets.height + 7) / 8);	// groups of 8 x 8 pixels
		commandList.barrier(current, rhi::ResourceState::ShaderWrite, rhi::ResourceState::ShaderRead);
		_historyFilled = true;
		_historyExposure = exposure;
	}

	const Sky* Renderer::findSky()
	{
		if (_skies.empty() || !createSky())
			return nullptr;
		if (_skies.size() > 1 && !_tooManySkiesLogged) {
			LATTICE_LOG_WARN(Renderer, "{} skies: only the first one is used", _skies.size());
			_tooManySkiesLogged = true;
		}
		return _skies.front();
	}

	bool Renderer::createSky()
	{
		if (!_skyPipeline.isNull())
			return true;
		if (_skyFailed)
			return false;
		_skyFailed = true;	// until the end of this function

		const auto createPipeline = [this](const char* name, const std::optional<rhi::ShaderBytecode>& vertex, rhi::Format format) -> rhi::PipelineHandle {
			const std::optional<rhi::ShaderBytecode> pixel = rhi::loadShader(_device.backend(), name, rhi::ShaderStage::Pixel);
			if (!vertex || !pixel)
				return {};
			rhi::PipelineDesc desc;
			desc.vertexShader = &*vertex;
			desc.pixelShader = &*pixel;
			desc.renderTargetFormat = format;
			desc.depthFormat = kDepthFormat;
			// The triangle is at depth 0, the farthest: equal where nothing was drawn.
			desc.depthCompare = rhi::DepthCompare::Equal;
			desc.depthWrite = false;
			desc.name = name;
			return _device.createPipeline(desc);
		};
		const std::optional<rhi::ShaderBytecode> fullScreen = rhi::loadShader(_device.backend(), "LatticeFullScreen", rhi::ShaderStage::Vertex);
		_atmosphere = AtmosphereImages::create(_device);
		if (_skyLight == nullptr)
			_skyLight = SkyLight::create(_device);
		_skyMotionPipeline = createPipeline("LatticeSkyMotion", fullScreen, kMotionFormat);
		if (_atmosphere != nullptr && _skyLight != nullptr && createSkySampler() && !_skyMotionPipeline.isNull())
			_skyPipeline = createPipeline("LatticeSky", fullScreen, kSceneFormat);
		if (_skyPipeline.isNull()) {
			LATTICE_LOG_ERROR(Renderer, "The sky is not drawn: what it needs could not be created");
			return false;
		}
		_skyFailed = false;
		return true;
	}

	void Renderer::aimSky(SkyConstants& constants, const FrameConstants& frame, const Camera& camera, float aspect, float alpha, const math::Vec2& jitter) const
	{
		// The rows of the view matrix are the axes of the camera.
		const math::Mat4 view = camera.viewMatrix(alpha);
		const math::Mat4 projection = camera.projectionMatrix(aspect);
		constants.right = math::Vec3(view[0][0], view[1][0], view[2][0]) / projection[0][0];
		constants.up = math::Vec3(view[0][1], view[1][1], view[2][1]) / projection[1][1];
		constants.forward = math::Vec3(view[0][2], view[1][2], view[2][2]);
		constants.pixelSize = math::Vec2(2.0f / static_cast<float>(_sceneWidth), -2.0f / static_cast<float>(_sceneHeight));
		// What is seen at a pixel was moved there by the jitter.
		constants.firstPixel = math::Vec2(-1.0f - jitter.x * constants.pixelSize.x, 1.0f - jitter.y * constants.pixelSize.y);
		constants.viewProjection = frame.stillViewProjection;
		constants.previousViewProjection = frame.previousViewProjection;
	}

	void Renderer::drawSky(rhi::CommandList& commandList, const SkyConstants& constants)
	{
		commandList.setPipeline(_skyPipeline);
		commandList.setConstants(0, constants);
		commandList.setTexture(0, _atmosphere->transmittance());
		commandList.setTexture(1, _atmosphere->view());
		commandList.setSampler(0, _skySampler);
		commandList.draw(3);
	}

	void Renderer::drawSkyMotion(rhi::CommandList& commandList, const SkyConstants& constants)
	{
		commandList.setPipeline(_skyMotionPipeline);
		commandList.setConstants(0, constants);
		commandList.draw(3);
	}

	void Renderer::fillLights(FrameConstants& frame, const Sky* sky, SkyConstants& constants, float alpha)
	{
		frame.ambientSky = _ambientLight.sky * frame.exposure;
		frame.ambientGround = _ambientLight.ground * frame.exposure;

		_directionalLights.clear();
		for (const Light* light : _lights)
			if (light->type() == LightType::Directional && strength(*light) > 0.0f)
				_directionalLights.push_back(light);

		const Light* sun = nullptr;
		math::Vec3 sunLeft(1.0f);	// the part of its light that gets through the air
		if (sky != nullptr) {
			// To the closest metre: nobody sees the difference, and a camera that moves a little does not compute the sky
			// again at each frame.
			constants.height = std::clamp(std::round(frame.eye.y) / 1000.0f, 0.0f, kAirHeight);
			// The first one among equals.
			const auto strongest = std::max_element(_directionalLights.begin(), _directionalLights.end(),
				[](const Light* a, const Light* b) { return strength(*a) < strength(*b); });
			if (strongest != _directionalLights.end()) {
				sun = *strongest;
				constants.toSun = -sun->direction(alpha);
				constants.illuminance = sun->color() * (sun->intensity() * frame.exposure);
				frame.hasSky = 1;
				frame.skyIlluminance = constants.illuminance;
				const float half = sun->sourceAngle() * 0.5f;
				if (half > 0.0f) {
					constants.discSize = 2.0f * std::sin(half * 0.5f);
					constants.discLuminance = 1.0f / (std::numbers::pi_v<float> * std::sin(half) * std::sin(half));
				}
				sunLeft = sunTransmittance(constants.height, constants.toSun.y, sky->haze());
				if (sunLeft == math::Vec3(0.0f))
					_directionalLights.erase(strongest);	// it is night: no shadows to draw for it
			}
		}

		if (_directionalLights.size() > Light::kMaxDirectional) {
			if (!_tooManyLightsLogged)
				LATTICE_LOG_WARN(Renderer, "{} directional lights: only the {} strongest are used", _directionalLights.size(), Light::kMaxDirectional);
			_tooManyLightsLogged = true;
			// Stable: among equals, the first ones stay, and the image does not flicker.
			std::stable_sort(_directionalLights.begin(), _directionalLights.end(),
				[](const Light* a, const Light* b) { return strength(*a) > strength(*b); });
			_directionalLights.resize(Light::kMaxDirectional);
		}

		for (const Light* light : _directionalLights) {
			DirectionalLightConstants& lit = frame.directionalLights[frame.directionalLightCount++];
			lit.toLight = -light->direction(alpha);
			lit.illuminance = light->color() * (light->intensity() * frame.exposure);
			if (light == sun)
				lit.illuminance = lit.illuminance * sunLeft;
			lit.sourceSize = std::tan(light->sourceAngle() * 0.5f);
		}
	}

	void Renderer::collectLocalLights(const geometry::Frustum& frustum, float exposure, float alpha)
	{
		_localLights.clear();
		for (const Light* light : _lights) {
			const scene::Transform* transform = light->node().transform();
			if (light->type() == LightType::Directional || transform == nullptr)
				continue;
			LocalLight local;
			const float candelas = candelasPerLumen(light->type());
			local.strength = strength(*light) * candelas;
			local.castsShadows = light->castsShadows();
			local.reach = geometry::Sphere(transform->renderMatrix(alpha)[3].xyz(), light->range());
			if (local.strength <= 0.0f || !touches(frustum, local.reach))
				continue;

			local.constants.position = local.reach.center;
			local.constants.sourceRadius = light->sourceRadius();
			local.constants.inverseSquareRange = 1.0f / (light->range() * light->range());
			local.constants.intensity = light->color() * (light->intensity() * candelas * exposure);
			if (light->type() == LightType::Spot) {
				local.isSpot = true;
				local.direction = light->direction(alpha);
				local.cosOuter = std::cos(light->outerAngle());
				local.sinOuter = std::sin(light->outerAngle());
				// 1 at the cosine of the inner angle, 0 at the one of the outer angle.
				local.constants.toLight = -local.direction;
				local.constants.coneScale = 1.0f / std::max(std::cos(light->innerAngle()) - local.cosOuter, 1e-4f);
				local.constants.coneOffset = -local.cosOuter * local.constants.coneScale;
			}
			_localLights.push_back(local);
		}
		_stats.localLights = static_cast<std::uint32_t>(_localLights.size());
	}

	void Renderer::keepStrongest(ObjectLights& lights, std::uint32_t light, float strength)
	{
		if (lights.count == Light::kMaxLocal && strength <= lights.strength.back())
			return;
		// From the end, moves the weaker ones by one place; the last one is lost if the list is full.
		std::uint32_t place = std::min(lights.count, Light::kMaxLocal - 1);
		for (; place > 0 && lights.strength[place - 1] < strength; --place) {
			lights.strength[place] = lights.strength[place - 1];
			lights.index[place] = lights.index[place - 1];
		}
		lights.strength[place] = strength;
		lights.index[place] = light;
		lights.count = std::min(lights.count + 1, Light::kMaxLocal);
	}

	void Renderer::assignLights()
	{
		for (std::uint32_t i = 0; i < _localLights.size(); ++i) {
			const LocalLight& light = _localLights[i];
			_tree.query(light.reach, [&](geometry::DynamicBVH::ProxyId proxy) {
				const MeshComponent* object = reinterpret_cast<const MeshComponent*>(static_cast<std::uintptr_t>(_tree.userData(proxy)));
				// Out of view, its _draw is the one of an older frame.
				if (object->_draw < _draws.size() && _draws[object->_draw].object == object) {
					const float received = strengthOn(light, _tree.fatAABB(proxy));
					if (received > 0.0f)
						keepStrongest(_objectLights[object->_draw], i, received);
				}
				return true;
			});
		}
	}

	LocalLightsConstants Renderer::lightsOf(const ObjectLights& lights) const
	{
		LocalLightsConstants constants;
		constants.count = lights.count;
		for (std::uint32_t i = 0; i < lights.count; ++i)
			constants.lights[i] = _localLights[lights.index[i]].constants;
		return constants;
	}

	void Renderer::prepareObjects(FrameConstants& frame, const Sky* sky, SkyConstants& skyConstants, const Camera& camera, float aspect, float alpha, const math::Vec2& jitter, bool isNext)
	{
		frame.stillViewProjection = camera.projectionMatrix(aspect) * camera.viewMatrix(alpha);
		frame.previousViewProjection = isNext ? _previousViewProjection : frame.stillViewProjection;
		// The screen goes from -1 to 1, y up. Added after the projection: every depth moves by the same amount.
		frame.viewProjection = math::Mat4::translation(math::Vec3(2.0f * jitter.x / static_cast<float>(_sceneWidth),
			-2.0f * jitter.y / static_cast<float>(_sceneHeight), 0.0f)) * frame.stillViewProjection;
		frame.eye = camera.node().transform()->renderMatrix(alpha)[3].xyz();
		fillLights(frame, sky, skyConstants, alpha);
		const geometry::Frustum frustum = geometry::Frustum::fromMatrix(frame.stillViewProjection);
		collectLocalLights(frustum, frame.exposure, alpha);
		collectDraws(frustum, frame.eye, alpha);

		_objectConstants.clear();
		for (const Draw& draw : _draws) {
			MeshComponent& drawn = *draw.object;
			ObjectConstants object;
			object.world = drawn.node().transform()->renderMatrix(alpha);
			object.normalMatrix = normalMatrix(object.world);
			object.side = isMirrored(object.world) ? -1.0f : 1.0f;
			object.alphaCutoff = material(materialOf(drawn))->alphaCutoff();	// collectDraws checked that it exists
			// Not in the previous image: it counts as still.
			object.previousWorld = isNext && drawn._drawnFrame + 1 == _frameNumber ? drawn._drawnWorld : object.world;
			drawn._drawnWorld = object.world;
			drawn._drawnFrame = _frameNumber;
			_objectConstants.push_back(object);
		}
	}

	void Renderer::drawMesh(rhi::CommandList& commandList, const Mesh& mesh, rhi::BufferHandle& bound)
	{
		if (mesh.vertices != bound) {
			bound = mesh.vertices;
			commandList.setVertexBuffer(mesh.vertices);
			commandList.setIndexBuffer(mesh.indices);	// of the same block
		}
		commandList.drawIndexed(mesh.indexCount, mesh.firstIndex, static_cast<std::int32_t>(mesh.firstVertex));
	}

	void Renderer::drawMotion(rhi::CommandList& commandList, float mipBias)
	{
		if (_draws.empty())
			return;
		rhi::PipelineHandle pipeline;
		MaterialHandle boundMaterial;
		rhi::BufferHandle bound;
		for (std::size_t i = 0; i < _draws.size(); ++i) {
			const Draw& draw = _draws[i];
			if (draw.motionPipeline != pipeline) {
				pipeline = draw.motionPipeline;
				commandList.setPipeline(pipeline);
			}
			// Only the holes need the material: with the same precision as the colours, or they would not match.
			const MaterialHandle drawnWith = materialOf(*draw.object);
			if (draw.isMasked && drawnWith != boundMaterial) {
				boundMaterial = drawnWith;
				material(boundMaterial)->bind(commandList, _device, mipBias);
			}
			commandList.setConstants(kObjectSlot, _objectConstants[i]);
			drawMesh(commandList, *mesh(draw.object->_mesh), bound);
		}
	}

	void Renderer::drawColors(rhi::CommandList& commandList, float mipBias)
	{
		rhi::PipelineHandle pipeline;
		MaterialHandle boundMaterial;
		rhi::BufferHandle bound;
		const ObjectLights* boundLights = nullptr;
		for (std::size_t i = 0; i < _draws.size(); ++i) {
			const Draw& draw = _draws[i];
			// collectDraws checked that they exist. Only what changes is set again.
			if (draw.pipeline != pipeline) {
				pipeline = draw.pipeline;
				commandList.setPipeline(pipeline);
				++_stats.pipelineChanges;
			}
			const MaterialHandle drawnWith = materialOf(*draw.object);
			if (drawnWith != boundMaterial) {
				boundMaterial = drawnWith;
				material(boundMaterial)->bind(commandList, _device, mipBias);
				++_stats.materialChanges;
			}
			const ObjectLights& lights = _objectLights[draw.lights];
			if (boundLights == nullptr || lights.count != boundLights->count || lights.index != boundLights->index) {
				commandList.setConstants(kLocalLightsSlot, lightsOf(lights));
				boundLights = &lights;
			}

			commandList.setConstants(kObjectSlot, _objectConstants[i]);
			drawMesh(commandList, *mesh(draw.object->_mesh), bound);
			++_stats.draws;
		}
	}
}

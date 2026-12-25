#include "Renderer/Renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <span>
#include <string>
#include <tuple>
#include <utility>

#include "Geometry/Frustum.h"
#include "Geometry/Intersection.h"
#include "Geometry/Sphere.h"
#include "LatticeAssert.h"
#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Sampler.h"
#include "RHI/Texture.h"
#include "Renderer/Camera.h"
#include "Renderer/Exposure.h"
#include "Renderer/MeshRenderer.h"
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
	};

	namespace {
		/// Of the scene before the tone mapping: colours above 1 (ADR-0021, section 9).
		constexpr rhi::Format kSceneFormat = rhi::Format::RGBA16Float;

		/// Of the depth of the scene, which belongs to the Renderer (ADR-0023, section 4).
		constexpr rhi::Format kDepthFormat = rhi::Format::D32Float;
		/// Of the motion of its pixels: fractions of the image, positive or negative.
		constexpr rhi::Format kMotionFormat = rhi::Format::RG16Float;

		/// How the pipelines read a Vertex, as VertexInput in Shaders/LatticeSurface.vs.hlsl.
		constexpr std::array<rhi::VertexAttribute, 3> kVertexLayout{ {
			{ "POSITION", rhi::Format::RGB32Float, offsetof(Vertex, position) },
			{ "NORMAL",   rhi::Format::RGB32Float, offsetof(Vertex, normal) },
			{ "TEXCOORD", rhi::Format::RG32Float,  offsetof(Vertex, uv) },
		} };

		/// The matrix that turns the normals of an object placed by world: the inverse transpose of its
		/// axes, times the size of the determinant. Written with cross products, it also exists for an
		/// object flattened by a scale of 0. The pixel shader brings the normals back to a length of 1.
		math::Mat4 normalMatrix(const math::Mat4& world)
		{
			const math::Vec3 x = world[0].xyz();
			const math::Vec3 y = world[1].xyz();
			const math::Vec3 z = world[2].xyz();
			const math::Vec3 yz = y.crossProduct(z);
			const float sign = x.dotProduct(yz) < 0.0f ? -1.0f : 1.0f;	// a mirror
			return math::Mat4(math::Mat3::fromColumns(yz * sign, z.crossProduct(x) * sign, x.crossProduct(y) * sign));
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
	{
	}

	Renderer::~Renderer()
	{
		// They would still call it when they are disabled.
		LATTICE_ASSERT(_objects.empty() && _cameras.empty() && _lights.empty(), Renderer, "The scene must be destroyed before its Renderer");
		_meshes.forEach([this](const Mesh& mesh) { releaseBuffers(mesh); });
		for (const std::unique_ptr<Surface>& surface : _surfaces)
			_device.destroy(surface->pipeline);
		_device.destroy(_motionPipeline);
		_device.destroy(_toneMapping);
		_device.destroy(_depthCopy);
		_device.destroy(_temporalPipeline);
		_device.destroy(_histogramPipeline);
		_device.destroy(_histogram);
		for (const Measure& measure : _measures)
			_device.destroy(measure.histogram);
		destroyImages();
		for (const rhi::TextureHandle history : _history)
			_device.destroy(history);
		_device.destroy(_whiteTexture);	// the samplers belong to the device
	}

	// ---- Meshes --------------------------------------------------------------------------------

	MeshHandle Renderer::createMesh(const MeshData& data, std::string_view name)
	{
		if (!isValid(data, name))
			return {};

		const std::string verticesName = std::string(name) + " vertices";
		rhi::BufferDesc vertexDesc;
		vertexDesc.usage = rhi::BufferUsage::Vertex;
		vertexDesc.size = static_cast<std::uint64_t>(data.vertices.size()) * sizeof(Vertex);
		vertexDesc.stride = sizeof(Vertex);
		vertexDesc.initialData = data.vertices.data();
		vertexDesc.name = verticesName;

		const std::string indicesName = std::string(name) + " indices";
		rhi::BufferDesc indexDesc;
		indexDesc.usage = rhi::BufferUsage::Index;
		indexDesc.size = static_cast<std::uint64_t>(data.indices.size()) * sizeof(std::uint32_t);
		indexDesc.stride = sizeof(std::uint32_t);
		indexDesc.initialData = data.indices.data();
		indexDesc.name = indicesName;

		Mesh mesh;
		mesh.vertices = _device.createBuffer(vertexDesc);
		mesh.indices = _device.createBuffer(indexDesc);
		if (mesh.vertices.isNull() || mesh.indices.isNull()) {
			releaseBuffers(mesh);	// the device logged why; the other buffer must not stay
			return {};
		}
		mesh.indexCount = static_cast<std::uint32_t>(data.indices.size());
		mesh.bounds = computeBounds(data);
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
		releaseBuffers(*destroyed);
		_meshes.remove(handle);
	}

	const Mesh* Renderer::mesh(MeshHandle handle) const noexcept
	{
		return _meshes.get(handle);
	}

	void Renderer::releaseBuffers(const Mesh& mesh)
	{
		// The device waits for the frames in flight, and ignores a null handle.
		_device.destroy(mesh.vertices);
		_device.destroy(mesh.indices);
	}

	// ---- Materials -----------------------------------------------------------------------------

	MaterialHandle Renderer::createMaterial(const MaterialDesc& desc)
	{
		const Surface* found = surface(desc.surface);
		if (found == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Could not create material \"{}\": its surface {} could not be loaded", desc.name, desc.surface);
			return {};
		}
		return _materials.add(std::make_unique<Material>(*found, std::string(desc.name)));
	}

	MaterialHandle Renderer::createStandardMaterial(std::string_view name)
	{
		const MaterialHandle handle = createMaterial({ .surface = "Standard", .name = name });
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

	const Surface* Renderer::surface(std::string_view name)
	{
		for (const std::unique_ptr<Surface>& loaded : _surfaces)
			if (loaded->name == name)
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
		surface->pipeline = _device.createPipeline(desc);
		if (surface->pipeline.isNull())
			return nullptr;

		return _surfaces.emplace_back(std::move(surface)).get();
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

		if (_defaultSampler.isNull()) {
			rhi::SamplerDesc desc;	// linear and repeated
			desc.maxAnisotropy = 8;
			_defaultSampler = _device.createSampler(desc);
		}
		return !_defaultSampler.isNull();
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

	void Renderer::add(MeshRenderer& object)
	{
		_objects.emplace(&object.node(), &object);
		updateBox(object);
	}

	void Renderer::remove(MeshRenderer& object)
	{
		if (object._proxy != geometry::DynamicBVH::NULL_PROXY) {
			_tree.remove(object._proxy);
			object._proxy = geometry::DynamicBVH::NULL_PROXY;
		}
		const auto [first, last] = _objects.equal_range(&object.node());
		_objects.erase(std::find_if(first, last, [&](const auto& entry) { return entry.second == &object; }));
	}

	void Renderer::updateBox(MeshRenderer& object)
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

	void Renderer::reportMissing(MeshRenderer& object)
	{
		const bool noMesh = !object._mesh.isNull() && mesh(object._mesh) == nullptr;
		const bool noMaterial = !object._material.isNull() && material(object._material) == nullptr;
		if (object._missingLogged || (!noMesh && !noMaterial))
			return;
		object._missingLogged = true;
		LATTICE_LOG_ERROR(Renderer, "The node \"{}\" is not drawn: its {} no longer exists", object.node().name(), noMesh ? "mesh" : "material");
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

	void Renderer::collectDraws(const geometry::Frustum& frustum, const math::Vec3& eye)
	{
		_draws.clear();
		_objectLights.clear();
		_tree.query(frustum, [&](geometry::DynamicBVH::ProxyId proxy) {
			MeshRenderer& object = *reinterpret_cast<MeshRenderer*>(static_cast<std::uintptr_t>(_tree.userData(proxy)));
			const Material* used = material(object._material);
			if (used == nullptr || mesh(object._mesh) == nullptr || object.node().transform() == nullptr) {
				reportMissing(object);
				return true;
			}
			const math::Vec3 toObject = _tree.fatAABB(proxy).center() - eye;
			object._draw = static_cast<std::uint32_t>(_draws.size());
			_draws.push_back({ used->pipeline().index, object._material.index, toObject.squaredLength(), &object, object._draw });
			_objectLights.emplace_back();
			return true;
		});

		assignLights();

		// The changes that cost the most first; then from near to far, so that the depth test spares
		// the pixels hidden behind. The proxy keeps the order the same from one frame to the next.
		std::sort(_draws.begin(), _draws.end(), [](const Draw& a, const Draw& b) {
			return std::tie(a.pipeline, a.material, a.distance, a.object->_proxy)
				< std::tie(b.pipeline, b.material, b.distance, b.object->_proxy);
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

		if (motionVertex && motionPixel && _motionPipeline.isNull()) {
			rhi::PipelineDesc desc;
			desc.vertexShader = &*motionVertex;
			desc.pixelShader = &*motionPixel;
			// It only reads the position, the first one.
			desc.vertexAttributes = std::span(kVertexLayout).first(1);
			desc.vertexStride = sizeof(Vertex);
			desc.renderTargetFormat = kMotionFormat;
			desc.depthFormat = kDepthFormat;
			desc.name = "Depth and motion";
			_motionPipeline = _device.createPipeline(desc);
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
		if (fullScreen && toneMapping && !_motionPipeline.isNull() && (!hasDepth || !_depthCopy.isNull())) {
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

	void Renderer::measureScene(rhi::CommandList& commandList, const Camera& camera)
	{
		if (!createHistogram())
			return;

		HistogramConstants constants;
		constants.width = _sceneWidth;
		constants.height = _sceneHeight;
		constants.exposure = camera.exposureFactor();
		constants.hasDepth = 1;

		constexpr Histogram kEmpty{};
		commandList.updateBuffer(_histogram, 0, kEmpty.data(), sizeof(kEmpty));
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

	void Renderer::render(rhi::CommandList& commandList, const RenderTargets& targets, float alpha, float deltaTime)
	{
		_stats = {};
		_stats.objects = static_cast<std::uint32_t>(_objects.size());
		if (targets.width == 0 || targets.height == 0)
			return;

		if (!targets.depth.isNull())
			commandList.clearDepth(targets.depth);

		Camera* camera = findCamera();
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
		prepareObjects(frame, *camera, static_cast<float>(targets.width) / static_cast<float>(targets.height), alpha, jitter, isNext);
		_previousCamera = camera;
		_previousVersion = camera->_historyVersion;
		_previousViewProjection = frame.stillViewProjection;

		// 1. The depth and the motion of the objects.
		commandList.clearDepth(_sceneDepth);
		commandList.clearRenderTarget(_motionTexture, { 0.0f, 0.0f, 0.0f, 1.0f });
		commandList.setRenderTarget(_motionTexture, _sceneDepth);
		commandList.setViewport({ 0.0f, 0.0f, static_cast<float>(_sceneWidth), static_cast<float>(_sceneHeight) });
		commandList.setScissor({ 0, 0, _sceneWidth, _sceneHeight });
		if (!_draws.empty())
			commandList.setConstants(kFrameSlot, frame);
		drawMotion(commandList);

		// 2. Their colours, which can be above 1.
		commandList.clearRenderTarget(_sceneTexture, targets.clearColor);
		commandList.setRenderTarget(_sceneTexture, _sceneDepth);
		drawColors(commandList, mipBiasFor(scale));

		commandList.barrier(_sceneTexture, rhi::ResourceState::RenderTarget, rhi::ResourceState::ShaderRead);
		commandList.barrier(_motionTexture, rhi::ResourceState::RenderTarget, rhi::ResourceState::ShaderRead);
		commandList.barrier(_sceneDepth, rhi::ResourceState::DepthWrite, rhi::ResourceState::ShaderRead);

		// 3. Their brightness, for the exposure of the next frames.
		if (camera->exposureMode() == ExposureMode::Automatic)
			measureScene(commandList, *camera);

		// 4. The previous images.
		if (temporal)
			blendHistory(commandList, targets, jitter, exposure, hasHistory);

		// 5. The tone mapping. It writes every pixel of the target: no need to clear it.
		ToneMappingConstants toneMapping;
		toneMapping.sharpness = temporal ? camera->sharpness() : 0.0f;
		commandList.setRenderTarget(targets.color);
		commandList.setViewport({ 0.0f, 0.0f, static_cast<float>(targets.width), static_cast<float>(targets.height) });
		commandList.setScissor({ 0, 0, targets.width, targets.height });
		commandList.setPipeline(_toneMapping);
		commandList.setConstants(0, toneMapping);
		commandList.setTexture(0, temporal ? _history[_currentHistory] : _sceneTexture);
		commandList.draw(3);

		// 6. The depth, for what is drawn on top.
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

	void Renderer::fillLights(FrameConstants& frame, float alpha)
	{
		frame.ambientSky = _ambientLight.sky * frame.exposure;
		frame.ambientGround = _ambientLight.ground * frame.exposure;

		_directionalLights.clear();
		for (const Light* light : _lights)
			if (light->type() == LightType::Directional && strength(*light) > 0.0f)
				_directionalLights.push_back(light);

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
			DirectionalLightConstants& constants = frame.directionalLights[frame.directionalLightCount++];
			constants.toLight = -light->direction(alpha);
			constants.illuminance = light->color() * (light->intensity() * frame.exposure);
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
			local.reach = geometry::Sphere(transform->renderMatrix(alpha)[3].xyz(), light->range());
			if (local.strength <= 0.0f || !touches(frustum, local.reach))
				continue;

			local.constants.position = local.reach.center;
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
				const MeshRenderer* object = reinterpret_cast<const MeshRenderer*>(static_cast<std::uintptr_t>(_tree.userData(proxy)));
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

	void Renderer::prepareObjects(FrameConstants& frame, const Camera& camera, float aspect, float alpha, const math::Vec2& jitter, bool isNext)
	{
		frame.stillViewProjection = camera.projectionMatrix(aspect) * camera.viewMatrix(alpha);
		frame.previousViewProjection = isNext ? _previousViewProjection : frame.stillViewProjection;
		// The screen goes from -1 to 1, y up. Added after the projection: every depth moves by the same amount.
		frame.viewProjection = math::Mat4::translation(math::Vec3(2.0f * jitter.x / static_cast<float>(_sceneWidth),
			-2.0f * jitter.y / static_cast<float>(_sceneHeight), 0.0f)) * frame.stillViewProjection;
		frame.eye = camera.node().transform()->renderMatrix(alpha)[3].xyz();
		fillLights(frame, alpha);
		const geometry::Frustum frustum = geometry::Frustum::fromMatrix(frame.stillViewProjection);
		collectLocalLights(frustum, frame.exposure, alpha);
		collectDraws(frustum, frame.eye);

		_objectConstants.clear();
		for (const Draw& draw : _draws) {
			MeshRenderer& drawn = *draw.object;
			ObjectConstants object;
			object.world = drawn.node().transform()->renderMatrix(alpha);
			object.normalMatrix = normalMatrix(object.world);
			// Not in the previous image: it counts as still.
			object.previousWorld = isNext && drawn._drawnFrame + 1 == _frameNumber ? drawn._drawnWorld : object.world;
			drawn._drawnWorld = object.world;
			drawn._drawnFrame = _frameNumber;
			_objectConstants.push_back(object);
		}
	}

	void Renderer::drawMotion(rhi::CommandList& commandList)
	{
		if (_draws.empty())
			return;
		commandList.setPipeline(_motionPipeline);
		MeshHandle boundMesh;
		std::uint32_t indexCount = 0;
		for (std::size_t i = 0; i < _draws.size(); ++i) {
			const MeshRenderer& object = *_draws[i].object;
			if (object._mesh != boundMesh) {
				boundMesh = object._mesh;
				const Mesh& used = *mesh(boundMesh);
				commandList.setVertexBuffer(used.vertices);
				commandList.setIndexBuffer(used.indices);
				indexCount = used.indexCount;
			}
			commandList.setConstants(kObjectSlot, _objectConstants[i]);
			commandList.drawIndexed(indexCount);
		}
	}

	void Renderer::drawColors(rhi::CommandList& commandList, float mipBias)
	{
		rhi::PipelineHandle pipeline;
		MaterialHandle boundMaterial;
		MeshHandle boundMesh;
		const ObjectLights* boundLights = nullptr;
		std::uint32_t indexCount = 0;
		for (std::size_t i = 0; i < _draws.size(); ++i) {
			const Draw& draw = _draws[i];
			// collectDraws checked that they exist. Only what changes is set again.
			if (draw.object->_material != boundMaterial) {
				boundMaterial = draw.object->_material;
				const Material& used = *material(boundMaterial);
				if (used.pipeline() != pipeline) {
					pipeline = used.pipeline();
					commandList.setPipeline(pipeline);
					++_stats.pipelineChanges;
				}
				used.bind(commandList, _device, mipBias);
				++_stats.materialChanges;
			}
			if (draw.object->_mesh != boundMesh) {
				boundMesh = draw.object->_mesh;
				const Mesh& used = *mesh(boundMesh);
				commandList.setVertexBuffer(used.vertices);
				commandList.setIndexBuffer(used.indices);
				indexCount = used.indexCount;
			}

			const ObjectLights& lights = _objectLights[draw.lights];
			if (boundLights == nullptr || lights.count != boundLights->count || lights.index != boundLights->index) {
				commandList.setConstants(kLocalLightsSlot, lightsOf(lights));
				boundLights = &lights;
			}

			commandList.setConstants(kObjectSlot, _objectConstants[i]);
			commandList.drawIndexed(indexCount);
			++_stats.draws;
		}
	}
}

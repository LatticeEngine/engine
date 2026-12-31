#pragma once

/// @file
/// Renderer: owns what the objects of a scene are drawn with, and draws them (ADR-0021).

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "Geometry/DynamicBVH.h"
#include "Geometry/Ray.h"
#include "Geometry/Frustum.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "RHI/Format.h"
#include "RHI/Handle.h"
#include "RHI/Pipeline.h"
#include "RHI/Pool.h"
#include "RHI/Shader.h"
#include "Renderer/Light.h"
#include "Renderer/Material.h"
#include "Renderer/Mesh.h"

namespace lattice::rhi {
	class CommandList;
	class Device;
}

namespace lattice::scene {
	class Node;
	class Scene;
}

namespace lattice::renderer {
	class AtmosphereImages;
	class Camera;
	class DepthPyramid;
	class GeometryBuffers;
	class ImagePyramid;
	class MeshComponent;
	class ShadowChanges;
	class ShadowPages;
	class ShadowPool;
	class Sky;
	class SkyLight;
	struct Clipmap;
	struct FrameConstants;
	struct LocalLight;
	struct LocalShadowMap;
	struct LocalLightsConstants;
	struct ObjectConstants;
	struct ShadowBlock;
	struct ShadowLightConstants;
	struct ShadowObjectConstants;
	struct SkyConstants;

	/// The formats of the images the Renderer draws into.
	struct RendererDesc {
		rhi::Format targetFormat{ rhi::Format::RGBA8UnormSrgb };	///< SwapChain::format() for a window
		rhi::Format depthFormat{ rhi::Format::D32Float };			///< of the depth target; Unknown: there is none, and nothing can be drawn on top with the depth of the scene
		bool keepsTriangles{ false };	///< also keeps the positions of the meshes in CPU memory, for Renderer::raycast: an editor needs it
	};

	/// What a ray meets first.
	struct RayHit {
		MeshComponent* object;
		float distance;		///< from the start of the ray, in metres
	};

	/// The images render() fills.
	struct RenderTargets {
		rhi::TextureHandle color;	///< of format RendererDesc::targetFormat, in the RenderTarget state
		rhi::TextureHandle depth;	///< of format RendererDesc::depthFormat, in the DepthWrite state; null if it is Unknown, or if nothing is drawn on top
		std::uint32_t width{ 0 };	///< of both, in pixels
		std::uint32_t height{ 0 };	///< of both, in pixels
		math::Vec4 clearColor{ 0.0f, 0.0f, 0.0f, 1.0f };	///< the background, linear; not used with a Sky
	};

	/// How the shadows are drawn (ADR-0024, section 1).
	struct ShadowSettings {
		/// The side of the texture that holds all the shadows, in texels: a power of 2, from 1024 to 16384. 8192
		/// takes 256 MB, 4096 takes 64 MB. If it is too small, all the shadows are less precise: see
		/// RenderStats::shadowCoarser.
		std::uint32_t poolSize{ 8192 };
		/// How far from the camera the directional lights have shadows, in metres. Finite, and above 0.
		float distance{ 500.0f };
		/// How many texels a soft edge reads, for each pixel and each light: from 1 to 64. More of them give less grain,
		/// which the temporal anti-aliasing removes as well.
		std::uint32_t samples{ 16 };
		/// Whether the parts of the shadows where nothing moved are kept from one frame to the next, instead of being drawn
		/// again. To look for an error: the shadows must be the same without it, only slower.
		bool cache{ true };
	};

	/// How the objects reflect the ones around them (ADR-0025, section 1). What they reflect of the sky is always there.
	struct ReflectionSettings {
		/// Whether a surface reflects the objects that are in the image, as they were in the image before: what is outside,
		/// or hidden, is missing, and the sky is seen instead. Without it, its textures do not exist: they take about 9 MB at
		/// 1280 x 720.
		bool screen{ true };
		/// Rougher surfaces only reflect the sky: from 0 to 1. The reflections fade before it.
		float maxRoughness{ 0.5f };
		/// How many times a ray can move through the image, for each pixel: from 1 to 256. With more of them, it goes further
		/// among small objects.
		std::uint32_t steps{ 48 };
	};

	/// What the last frame drew.
	struct RenderStats {
		std::uint32_t objects{ 0 };			///< enabled MeshComponents, seen or not
		std::uint32_t draws{ 0 };			///< objects drawn: the others are out of view, or miss a mesh
		std::uint32_t pipelineChanges{ 0 };	///< one per surface drawn: objects are sorted
		std::uint32_t materialChanges{ 0 };	///< one per material drawn
		std::uint32_t localLights{ 0 };		///< point and spot lights that can reach what is in view
		/// The parts of 128 x 128 texels of the shadow maps that the image needs, out of (ShadowSettings::poolSize / 128)
		/// squared. This one and the next one are those of a few frames before: the GPU counts them.
		std::uint32_t shadowPages{ 0 };
		/// How many times the precision of the shadows was divided by 2 for them to fit in the pool, from 0 to 4. If it is
		/// often above 0, ShadowSettings::poolSize is too small for the scene.
		std::uint32_t shadowCoarser{ 0 };
	};

	/// Owns the meshes and the materials, shared by the objects of a scene and designated by handles,
	/// and draws the MeshComponents its Camera sees (ADR-0021).
	///
	/// It is a system of the scene: Scene::addSystem gives it to the components, which make themselves
	/// known. It must outlive the scene. Application does all of this.
	class Renderer {
	public:
		/// Creates its GPU objects with device, which must outlive it.
		explicit Renderer(rhi::Device& device, const RendererDesc& desc = {});
		/// Destroys the meshes and the materials that are left.
		~Renderer();

		Renderer(const Renderer&) = delete;
		Renderer& operator=(const Renderer&) = delete;

		/// @name Meshes
		/// @{

		/// Copies data to the GPU, into buffers shared by the meshes (ADR-0024, section 2), and computes its
		/// box; data can go afterwards. name is for the log.
		///
		/// A null handle on failure, and an error in category Renderer: no vertex or no index, a number
		/// of indices that is not a multiple of 3, an index past the last vertex, a position that is
		/// not a finite number, or no memory left.
		[[nodiscard]] MeshHandle createMesh(const MeshData& data, std::string_view name = {});
		/// Destroys a mesh. Its handles become stale at once; its place is used again once no frame
		/// reads it. A null handle is ignored; a stale one logs an error.
		void destroy(MeshHandle mesh);
		/// The mesh, or nullptr if the handle is null or stale. Valid until the next createMesh or
		/// destroy: keep the handle, not the pointer.
		[[nodiscard]] const Mesh* mesh(MeshHandle handle) const noexcept;

		/// @}

		/// @name Materials
		/// @{

		/// A material of desc.surface, whose shader is loaded the first time it is asked for. Its values
		/// are 0, its textures a white pixel, its samplers linear, repeated, with an anisotropy of 8.
		///
		/// A null handle on failure; the reason is in the log. The program must have been built with
		/// lattice_add_surfaces.
		[[nodiscard]] MaterialHandle createMaterial(const MaterialDesc& desc);
		/// A material of the Standard surface with usable values: baseColor white, metallic 0,
		/// roughness 0.5, emissive black. Its textures, each multiplied by the values it goes with:
		/// - baseColorMap, loaded as a colour;
		/// - normalMap, loaded as linear data, whose green goes up (glTF, Blender, Unity);
		/// - ormMap, loaded as linear data: occlusion in red, roughness in green, metallic in blue (glTF, Unreal);
		/// - emissiveMap, loaded as a colour.
		///
		/// A value of 0 hides its image: set metallic to 1 with an ormMap, and emissive with an emissiveMap. The alpha of a
		/// masked one is that of baseColorMap, times that of baseColor.
		[[nodiscard]] MaterialHandle createStandardMaterial(std::string_view name = {});
		/// The same with the other settings of desc, whose surface must stay Standard.
		[[nodiscard]] MaterialHandle createStandardMaterial(const MaterialDesc& desc);
		/// Destroys a material, not the textures given to it. Its surface stays loaded. A null handle is
		/// ignored; a stale one logs an error.
		void destroy(MaterialHandle material);
		/// The material, or nullptr if the handle is null or stale. Valid until it is destroyed.
		[[nodiscard]] Material* material(MaterialHandle handle) noexcept;
		/// @overload
		[[nodiscard]] const Material* material(MaterialHandle handle) const noexcept;

		/// @}

		/// @name Lighting
		/// @{

		/// The light that comes from everywhere; the others are the Lights of the scene. None by default. It is added to the
		/// one of a Sky.
		[[nodiscard]] const AmbientLight& ambientLight() const noexcept { return _ambientLight; }
		/// Takes effect at the next frame drawn.
		void setAmbientLight(const AmbientLight& light) noexcept { _ambientLight = light; }

		/// @}

		/// @name Shadows
		/// @{

		[[nodiscard]] const ShadowSettings& shadowSettings() const noexcept { return _shadowSettings; }
		/// Takes effect at the next frame drawn.
		/// @pre Each value is in the range ShadowSettings gives.
		void setShadowSettings(const ShadowSettings& settings) noexcept;
		/// The page table of the last frame, in the ShaderRead state: for the tests, and to look for an error. Null if no
		/// light had shadows.
		[[nodiscard]] rhi::BufferHandle shadowPageTable() const noexcept { return _shadowTable; }
		/// The depths seen by the lights, in the pages of shadowPageTable(): a D32Float texture, in the DepthWrite state. Null
		/// if no light had shadows in the last frame.
		[[nodiscard]] rhi::TextureHandle shadowPool() const noexcept { return _shadowTexture; }

		/// @}

		/// @name Reflections
		/// @{

		[[nodiscard]] const ReflectionSettings& reflectionSettings() const noexcept { return _reflectionSettings; }
		/// Takes effect at the next frame drawn. After Camera::resetHistory(), a change of size or of camera, the first image
		/// has no screen reflections.
		/// @pre Each value is in the range ReflectionSettings gives.
		void setReflectionSettings(const ReflectionSettings& settings) noexcept;
		/// The depth of the last frame, smaller and smaller: an R32Float texture, in the ShaderRead state, whose first level has
		/// the size of sceneTexture(). For the tests, and to look for an error. Null without ReflectionSettings::screen.
		[[nodiscard]] rhi::TextureHandle depthPyramid() const noexcept;
		/// The last image drawn, before the tone mapping, from half its size and smaller and smaller: an RGBA16Float texture, in
		/// the ShaderRead state. Null without ReflectionSettings::screen.
		[[nodiscard]] rhi::TextureHandle imagePyramid() const noexcept;

		/// @}

		/// @name The frame
		/// @{

		/// Moves the boxes of the objects that Scene::changedTransforms() lists. That list only holds
		/// the last update: call it after each fixedUpdate and each update of the scene.
		void updateBoxes(const scene::Scene& scene);
		/// The first object that a ray meets, among the enabled ones that have a mesh, and whether one sees the front or the back of its
		/// triangles. Where they were at the last updateBoxes(). Nothing if it meets none.
		///
		/// Without RendererDesc::keepsTriangles, their boxes are all that is known: it stops there.
		[[nodiscard]] std::optional<RayHit> raycast(const geometry::Ray& ray) const;
		/// Fills targets with what the active camera sees (ADR-0021, section 9). The scene is first
		/// drawn into sceneTexture(), where its colours can be above 1; the tone mapping then brings
		/// them back between 0 and 1. The background goes through it too, but not through the exposure.
		///
		/// The camera chooses the anti-aliasing (ADR-0023). With the temporal one, an image depends on the ones
		/// before, and the scene can be smaller than targets. The depth of the scene is copied into
		/// targets.depth.
		///
		/// Without a camera, targets are only cleared, and the background is shown as it is.
		///
		/// Changes the render target, the viewport and the scissor of commandList: set them again to
		/// draw on top.
		/// With a camera in the Automatic exposure mode, also measures the brightness of the scene, for the
		/// next frames (ADR-0022, section 8). commandList must then be submitted, to the graphics queue.
		/// @param alpha Time::fixedAlpha, the position between the last two fixed steps, for what
		/// Transform::setInterpolated concerns: objects, camera and lights. 1 is where they are.
		/// @param deltaTime Time::deltaTime, for the automatic exposure: 0 only applies a first measure.
		/// @param camera sees the scene in place of the active camera. It can be in another scene, such as the one of an editor. Null: the
		/// active camera.
		void render(rhi::CommandList& commandList, const RenderTargets& targets, float alpha = 1.0f, float deltaTime = 0.0f, Camera* camera = nullptr);
		/// The last scene drawn, before the tone mapping: an RGBA16Float render target, in the
		/// RenderTarget state, before the temporal anti-aliasing too. It has the size of the targets times
		/// Camera::renderScale. Null before the first frame with a camera.
		[[nodiscard]] rhi::TextureHandle sceneTexture() const noexcept { return _sceneTexture; }
		/// Where each pixel of the last scene was in the previous image, minus where it is, in fractions of the
		/// image: an RG16Float render target of the size of sceneTexture(), in the RenderTarget state.
		[[nodiscard]] rhi::TextureHandle motionTexture() const noexcept { return _motionTexture; }
		/// The camera used by render(): the one with the highest priority, or nullptr.
		[[nodiscard]] const Camera* activeCamera() const noexcept;
		/// What the last render() did.
		[[nodiscard]] const RenderStats& stats() const noexcept { return _stats; }

		/// @}

	private:
		// They add and remove themselves when they are enabled and disabled.
		friend class Camera;
		friend class Light;
		friend class MeshComponent;
		friend class Sky;
		void add(Camera& camera);
		void remove(Camera& camera);
		void add(Light& light);
		void remove(Light& light);
		void add(Sky& sky);
		void remove(Sky& sky);
		void add(MeshComponent& object);
		void remove(MeshComponent& object);
		// Puts the box of the object where it is now, and where it was at the previous step if it is
		// interpolated; out of the tree if it has no mesh.
		void updateBox(MeshComponent& object);
		// Logs, once per object, that its mesh or its material was destroyed. A null handle is not an
		// error.
		void reportMissing(MeshComponent& object);
		// The material object is drawn with: its own, or the checkerboard if it has none or if it was destroyed. Null
		// if the checkerboard cannot be made either.
		[[nodiscard]] MaterialHandle materialOf(const MeshComponent& object);
		// Makes _checkerboard, once. false if it failed, which is logged the first time.
		bool createCheckerboard();

		// Gives the images of the scene their size, and the history the one of targets if temporal. false if one
		// of them, or a pipeline, cannot be created: the reason is logged once, not at each frame.
		bool prepareScene(const RenderTargets& targets, std::uint32_t width, std::uint32_t height, bool temporal);
		void destroyImages();
		// The pipelines of the depth and motion pass, of the tone mapping and of the copy of the depth.
		bool createPasses();
		// Creates the pipeline of blendHistory(), once. false if it failed, which is logged the first time.
		bool createTemporal();

		// activeCamera(), which can be changed.
		Camera* findCamera() const noexcept;
		// Creates what measureScene() needs, once. false if it failed, which is logged the first time.
		bool createHistogram();
		// Counts the pixels of _sceneTexture, in the ShaderRead state as its depth, by brightness. The CPU reads the result
		// a few frames later. Without a sky, the background does not count.
		void measureScene(rhi::CommandList& commandList, const Camera& camera, bool hasSky);
		// The newest brightness measured for camera, in EV100, if one arrived since the last call. The
		// images of other cameras, or older than its last resetExposure(), are forgotten.
		std::optional<float> takeMeasure(const Camera& camera);

		// Gives the pyramids of the reflections the sizes of the scene and of the window, or destroys them if the settings
		// say so. false if they cannot be used; a failure is logged once.
		bool prepareReflections(const RenderTargets& targets);

		// The Sky to draw, or nullptr: there is none, or what draws it cannot be created.
		const Sky* findSky();
		// Creates what draws the sky, once. false if it failed, which is logged the first time.
		bool createSky();
		// Where each pixel looks. frame is filled, jitter is in pixels of the scene.
		void aimSky(SkyConstants& constants, const FrameConstants& frame, const Camera& camera, float aspect, float alpha, const math::Vec2& jitter) const;
		// Covers what no object hides, in the target that is set, with the depth of the scene.
		void drawSky(rhi::CommandList& commandList, const SkyConstants& constants);
		void drawSkyMotion(rhi::CommandList& commandList, const SkyConstants& constants);

		// The ambient light, and the strongest directional ones. With a sky, the strongest of all is the sun: its place goes
		// to constants, and the air takes a part of its light.
		void fillLights(FrameConstants& frame, const Sky* sky, SkyConstants& constants, float alpha);
		// What the draws of the frame need: the constants, the lights, the sun in skyConstants if sky is not null, and the
		// objects camera sees. jitter is in
		// pixels of the scene. isNext: the previous image is the one before, from the same camera.
		void prepareObjects(FrameConstants& frame, const Sky* sky, SkyConstants& skyConstants, const Camera& camera, float aspect, float alpha, const math::Vec2& jitter, bool isNext);
		// Creates what the shadows need, and gives the pool its size. false if it failed, which is logged the first time.
		bool prepareShadows();
		// Gives maps to the points and the spots of _localLights that cast shadows, in _shadowLights and _localMaps: the
		// strongest ones if there are too many. firstMap is how many maps come before.
		void collectShadowLights(std::uint32_t firstMap);
		// The objects that cast shadows, in view or not, in _casters and _casterBlocks, and what
		// changed among them since the last call, in _shadowChanges.
		void collectCasters(float alpha);
		// Draws the pages of the shadow maps that the frame needs, found from _sceneDepth, in the DepthWrite state.
		// false if no light has shadows: nothing is changed. Otherwise the target, the viewport, the scissor and the
		// slots of the frame must be set again; frame then says which maps each light has.
		// isTemporal is whether the next images will hide the grain of this one.
		bool updateShadows(rhi::CommandList& commandList, FrameConstants& frame, float alpha, bool isTemporal);
		// The objects of the frame, into the target that is set: first their depth and their motion, then their
		// colours where the depth is the same.
		void drawMotion(rhi::CommandList& commandList, float mipBias);
		void drawColors(rhi::CommandList& commandList, float mipBias);
		// Blends the scene with the history, into the other history texture, which becomes the current one. The
		// images of the scene are in the ShaderRead state.
		void blendHistory(rhi::CommandList& commandList, const RenderTargets& targets, const math::Vec2& jitter, float exposure, bool hasHistory);

		// An object of the frame, and what it is sorted by.
		struct Draw {
			rhi::PipelineHandle pipeline;
			rhi::PipelineHandle motionPipeline;
			bool isMasked;
			std::uint32_t material;
			float distance;		// from the camera to the centre of its box, squared
			MeshComponent* object;
			std::uint32_t lights;	// its place in _objectLights
		};

		// The point and spot lights of an object of the frame, the strongest first.
		struct ObjectLights {
			std::array<std::uint32_t, Light::kMaxLocal> index{};	// in _localLights
			std::array<float, Light::kMaxLocal> strength{};
			std::uint32_t count = 0;
		};
		// The point and spot lights that reach frustum, in _localLights.
		void collectLocalLights(const geometry::Frustum& frustum, float exposure, float alpha);
		// Gives each object of _draws its strongest lights. Before they are sorted.
		void assignLights();
		// Adds light to an object, in place of a weaker one if it has kMaxLocal of them.
		static void keepStrongest(ObjectLights& lights, std::uint32_t light, float strength);
		LocalLightsConstants lightsOf(const ObjectLights& lights) const;
		// The objects in view that can be drawn, in _draws, in order.
		void collectDraws(const geometry::Frustum& frustum, const math::Vec3& eye, float alpha);

		// Draws the indices of mesh. bound is the vertex buffer that is set: it only changes with the block.
		static void drawMesh(rhi::CommandList& commandList, const Mesh& mesh, rhi::BufferHandle& bound);
		// The surface called name, for its masked materials or for the others, loaded if it is not yet; nullptr if it
		// cannot be.
		const Surface* surface(std::string_view name, bool isMasked);
		// Gives a surface what its masked materials need, besides what the others have. false on failure, which is logged.
		bool addMask(Surface& surface);
		void destroyPipelines(const Surface& surface);
		// What every surface needs: the vertex shader, the default texture and sampler. Once.
		bool createSurfaceResources();
		// _skySampler, once. false if it failed.
		bool createSkySampler();

		rhi::Device& _device;
		RendererDesc _desc;
		std::unique_ptr<GeometryBuffers> _geometry;	// what _meshes are made of
		rhi::Pool<MeshTag, Mesh> _meshes;

		std::optional<rhi::ShaderBytecode> _surfaceVertexShader;
		rhi::TextureHandle _whiteTexture;
		rhi::BufferHandle _noShadowTable;	// what the surfaces are given when there are no shadows: every slot must be set
		rhi::BufferHandle _noShadowMaps;
		rhi::TextureHandle _noSkyCube;		// the same without a sky
		rhi::SamplerHandle _defaultSampler;
		rhi::SamplerHandle _skySampler;		// linear and clamped
		std::vector<std::unique_ptr<Surface>> _surfaces;	// a few: searched by name, each one masked or not. Before _materials, which point to them
		rhi::Pool<MaterialTag, std::unique_ptr<Material>> _materials;	// unique_ptr: a Material never moves
		rhi::TextureHandle _checkerTexture;
		MaterialHandle _checkerboard;		// of what has no material; null until something needs it
		bool _checkerboardFailed = false;	// not tried again

		std::vector<Camera*> _cameras;		// enabled, in the order they were
		std::vector<Light*> _lights;		// enabled, in the order they were
		std::vector<const Light*> _directionalLights;	// of the frame; kept to avoid an allocation
		bool _tooManyLightsLogged = false;
		AmbientLight _ambientLight;
		std::vector<const Sky*> _skies;		// enabled, in the order they were
		bool _tooManySkiesLogged = false;
		std::unordered_multimap<const scene::Node*, MeshComponent*> _objects;	// enabled; found by node when one moves
		geometry::DynamicBVH _tree;			// their boxes in the world; the user data is the MeshComponent*
		std::vector<Draw> _draws;			// kept to avoid an allocation per frame, like the next one
		std::vector<ObjectConstants> _objectConstants;	// one per element of _draws, in the same order
		std::vector<LocalLight> _localLights;	// of the frame, like the next one
		std::vector<ObjectLights> _objectLights;
		RenderStats _stats;

		std::array<rhi::PipelineHandle, 3> _motionPipelines;	// by rhi::CullMode, like the ones of a Surface
		rhi::PipelineHandle _toneMapping;
		rhi::PipelineHandle _depthCopy;		// null without a depth format
		bool _passesFailed = false;			// not tried again
		rhi::TextureHandle _sceneTexture;	// null as well if its creation failed at this size
		rhi::TextureHandle _motionTexture;	// these two have the size of _sceneTexture
		rhi::TextureHandle _sceneDepth;
		std::uint32_t _sceneWidth = 0;
		std::uint32_t _sceneHeight = 0;

		// The temporal anti-aliasing (ADR-0023).
		rhi::ComputePipelineHandle _temporalPipeline;
		rhi::SamplerHandle _historySampler;
		bool _temporalFailed = false;		// not tried again
		std::array<rhi::TextureHandle, 2> _history;	// one is read while the other is written; null without anti-aliasing
		std::uint32_t _historyWidth = 0;
		std::uint32_t _historyHeight = 0;
		std::uint32_t _currentHistory = 0;	// the last one written
		bool _historyFilled = false;		// _currentHistory holds the previous image
		float _historyExposure = 1.0f;		// the exposure it was drawn with
		std::uint32_t _jitterIndex = 0;

		// The previous image, for the motion.
		const Camera* _previousCamera = nullptr;	// only compared; null: there is none
		std::uint32_t _previousVersion = 0;			// Camera::_historyVersion
		math::Mat4 _previousViewProjection;			// without the jitter
		std::uint64_t _frameNumber = 0;				// of the images with a camera, from 1

		// The sky (ADR-0025).
		std::unique_ptr<AtmosphereImages> _atmosphere;	// null until there is a Sky
		std::unique_ptr<SkyLight> _skyLight;	// null until there is a Sky, or screen reflections
		rhi::PipelineHandle _skyPipeline;
		rhi::PipelineHandle _skyMotionPipeline;
		bool _skyFailed = false;			// not tried again

		// The screen reflections (ADR-0025, section 5).
		ReflectionSettings _reflectionSettings;
		std::unique_ptr<DepthPyramid> _depthPyramid;	// null without them
		std::unique_ptr<ImagePyramid> _imagePyramid;	// null like _depthPyramid
		float _imageExposure = 1.0f;		// the one of the image in _imagePyramid
		bool _reflectionsFailed = false;	// not tried again

		// The shadows (ADR-0024).
		ShadowSettings _shadowSettings;
		std::unique_ptr<ShadowPages> _shadowPages;	// null until a light has shadows
		bool _shadowsFailed = false;		// not tried again
		rhi::BufferHandle _shadowTable;		// of _shadowPages, if the last frame used it
		std::unique_ptr<ShadowPool> _shadowPool;	// null like _shadowPages
		rhi::TextureHandle _shadowTexture;	// of _shadowPool, if the last frame used it
		std::vector<Clipmap> _clipmaps;		// of the frame; kept to avoid an allocation, like the next ones
		std::vector<ShadowLightConstants> _shadowLights;
		std::vector<LocalShadowMap> _localMaps;
		std::vector<std::uint32_t> _shadowOrder;	// places in _localLights
		bool _tooManyShadowsLogged = false;
		std::vector<ShadowObjectConstants> _casters;
		std::vector<ShadowBlock> _casterBlocks;
		std::unique_ptr<ShadowChanges> _shadowChanges;	// among _casters

		// The histogram of an image, on its way to the CPU.
		struct Measure {
			rhi::ReadbackHandle histogram;
			const Camera* camera;	// only compared
			std::uint32_t version;	// Camera::_exposureVersion of this image
		};
		std::vector<Measure> _measures;		// the oldest first
		rhi::ComputePipelineHandle _histogramPipeline;
		rhi::BufferHandle _histogram;		// a Histogram
		bool _histogramFailed = false;		// not tried again
	};
}

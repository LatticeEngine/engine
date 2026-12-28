#include "AssetTool/FbxReader.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <fstream>
#include <initializer_list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "Image/Image.h"

#include "ufbx.h"

namespace lattice::assettool {
	namespace {
		using asset::kNoIndex;
		using math::Vec3;

		/// Deeper than any real model: it protects the recursion from a damaged file.
		constexpr std::uint32_t kMaxDepth = 512;

		struct SceneDeleter {
			void operator()(ufbx_scene* scene) const noexcept { ufbx_free_scene(scene); }
		};
		using ScenePointer = std::unique_ptr<ufbx_scene, SceneDeleter>;

		std::string_view view(const ufbx_string& text) noexcept { return { text.data, text.length }; }

		std::string nameOr(const ufbx_string& name, std::string other) { return name.length > 0 ? std::string(view(name)) : std::move(other); }

		/// The path a file gives: with \ from Windows, and not always in UTF-8.
		std::filesystem::path toPath(std::string_view text)
		{
			std::string name(text);
			std::replace(name.begin(), name.end(), '\\', '/');
			try {
				return { std::u8string(name.begin(), name.end()) };
			} catch (const std::system_error&) {	// written by an old program, with the letters of its system
				return { name };
			}
		}

		std::string toUtf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return { text.begin(), text.end() };
		}

		/// The bytes of a file, which joins the list of the ones the build watches. Nothing if it cannot be read.
		std::optional<std::vector<std::byte>> readFile(const std::filesystem::path& path, std::vector<std::filesystem::path>& files)
		{
			std::error_code error;
			const std::uintmax_t size = std::filesystem::file_size(path, error);
			if (error)
				return std::nullopt;
			std::vector<std::byte> bytes(static_cast<std::size_t>(size));
			std::ifstream stream(path, std::ios::binary);
			if (!stream.is_open() || !stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size)))
				return std::nullopt;
			files.push_back(path);
			return bytes;
		}

		/// Opens the .mtl for ufbx, for the same reasons as in GltfReader. Called from C: nothing may be thrown.
		bool openFile(void* files, ufbx_stream* stream, const char* path, std::size_t length, const ufbx_open_file_info* info) noexcept
		{
			if (info->type != UFBX_OPEN_FILE_OBJ_MTL)
				return false;
			try {
				const std::optional<std::vector<std::byte>> bytes = readFile(toPath({ path, length }), *static_cast<std::vector<std::filesystem::path>*>(files));
				return bytes && ufbx_open_memory(stream, bytes->data(), bytes->size(), nullptr, nullptr);	// which copies them
			} catch (...) {
				return false;
			}
		}

		/// Writes the lines "s 0" of an OBJ file as "s off". Both mean flat faces, but ufbx takes the first one for
		/// a smooth group.
		std::vector<std::byte> withoutGroupZero(const std::vector<std::byte>& bytes)
		{
			constexpr std::string_view kGroupZero = "s 0";
			const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
			std::string result;
			std::size_t copied = 0;
			for (std::size_t at = text.find(kGroupZero); at != std::string_view::npos; at = text.find(kGroupZero, at + 1)) {
				const std::size_t end = at + kGroupZero.size();
				if ((at > 0 && text[at - 1] != '\n') || (end < text.size() && std::string_view(" \t\r\n").find(text[end]) == std::string_view::npos))
					continue;
				result.append(text.substr(copied, at - copied)).append("s off");
				copied = end;
			}
			result.append(text.substr(copied));
			const auto* data = reinterpret_cast<const std::byte*>(result.data());
			return { data, data + result.size() };
		}

		std::string describe(const ufbx_error& error)
		{
			switch (error.type) {
			case UFBX_ERROR_EMPTY_FILE:					return "it is empty";
			case UFBX_ERROR_TRUNCATED_FILE:				return "it is cut: some of its data is missing";
			case UFBX_ERROR_UNRECOGNIZED_FILE_FORMAT:	return "it is neither an FBX nor an OBJ file";
			case UFBX_ERROR_UNSUPPORTED_VERSION:		return "it is in a version of FBX the tool does not know";
			case UFBX_ERROR_NODE_DEPTH_LIMIT:			return std::format("its nodes are more than {} levels deep", kMaxDepth);
			case UFBX_ERROR_OUT_OF_MEMORY:				return "there is not enough memory";
			default:									return std::format("it is damaged ({})", view(error.description));
			}
		}

		/// From the axes and the unit of a file to the ones of a SourceModel. Applied to the vertices and to every
		/// transform, instead of turning the first nodes: a model gets the same nodes whatever its axes.
		class Conversion {
		public:
			explicit Conversion(const ufbx_scene_settings& settings)
			{
				if (settings.unit_meters > 0.0)	// an OBJ file has none
					_unit = settings.unit_meters;
				if (!ufbx_coordinate_axes_valid(settings.axes))
					return;
				const ufbx_coordinate_axis axes[3] = { settings.axes.right, settings.axes.up, settings.axes.front };
				for (int i = 0; i < 3; ++i) {
					_from[i] = static_cast<int>(axes[i]) / 2;	// x, -x, y, -y, z, -z
					_sign[i] = static_cast<int>(axes[i]) % 2 == 0 ? 1.0 : -1.0;
				}
				// Two axes exchanged are a mirror, and so is one turned over: both together are not.
				const bool isExchanged = (_from[1] - _from[0] + 3) % 3 != 1;
				const bool isTurnedOver = _sign[0] * _sign[1] * _sign[2] < 0.0;
				_isMirrored = isExchanged != isTurnedOver;
			}

			[[nodiscard]] Vec3 direction(const ufbx_vec3& v) const noexcept { return turned(v, 1.0); }
			[[nodiscard]] Vec3 position(const ufbx_vec3& v) const noexcept { return turned(v, _unit); }

			/// A scale has no sign to change: only its axes move.
			[[nodiscard]] Vec3 scale(const ufbx_vec3& v) const noexcept
			{
				return { static_cast<float>(v.v[_from[0]]), static_cast<float>(v.v[_from[1]]), static_cast<float>(v.v[_from[2]]) };
			}

			/// In a mirror, a rotation turns the other way round.
			[[nodiscard]] math::Quat rotation(const ufbx_quat& q) const noexcept
			{
				const Vec3 axis = turned({ { { q.x, q.y, q.z } } }, _isMirrored ? -1.0 : 1.0);
				return { axis.x, axis.y, axis.z, static_cast<float>(q.w) };
			}

			[[nodiscard]] bool isMirrored() const noexcept { return _isMirrored; }

		private:
			[[nodiscard]] Vec3 turned(const ufbx_vec3& v, double factor) const noexcept
			{
				return { static_cast<float>(v.v[_from[0]] * _sign[0] * factor), static_cast<float>(v.v[_from[1]] * _sign[1] * factor),
					static_cast<float>(v.v[_from[2]] * _sign[2] * factor) };
			}

			int _from[3]{ 0, 1, 2 };			///< for each axis of the result, the one of the file
			double _sign[3]{ 1.0, 1.0, 1.0 };
			double _unit{ 1.0 };				///< in metres
			bool _isMirrored{ false };
		};

		class SceneReader {
		public:
			/// path is the one of the model: the images beside it are found from there.
			SceneReader(const ufbx_scene& scene, const std::filesystem::path& path, std::vector<std::filesystem::path>& files, Report& report)
				: _scene(scene), _isObj(scene.metadata.file_format == UFBX_FILE_FORMAT_OBJ), _conversion(scene.settings), _folder(path.parent_path()),
				  _files(files), _report(report), _materials(scene.materials.count) {}

			std::optional<SourceModel> read()
			{
				// The root is a node ufbx adds above the ones of the file.
				for (const ufbx_node* node : _scene.root_node->children)
					if (!readNode(*node, kNoIndex))
						return std::nullopt;
				warnAboutWhatIsIgnored();
				return std::move(_model);
			}

		private:
			bool fail(std::string error)
			{
				_report.error = std::move(error);
				return false;
			}

			// --- Nodes and meshes ---

			/// Adds a node, then the ones below it: parents are always before their children.
			bool readNode(const ufbx_node& source, std::uint32_t parent)
			{
				SourceNode node;
				node.parent = parent;
				node.position = _conversion.position(source.local_transform.translation);
				node.rotation = _conversion.rotation(source.local_transform.rotation);
				node.scale = _conversion.scale(source.local_transform.scale);
				if (source.mesh != nullptr && !source.visible)
					_hasHiddenObjects = true;
				else if (source.mesh != nullptr && !readMesh(*source.mesh, source, node.mesh))
					return false;
				node.name = nameOr(source.name, node.mesh != kNoIndex ? _model.meshes[node.mesh].name : std::format("Node {}", source.typed_id));

				const std::uint32_t index = static_cast<std::uint32_t>(_model.nodes.size());
				_model.nodes.push_back(std::move(node));

				// The children of a group of levels of detail are the same object, from the finest to the coarsest.
				const bool hasLevels = source.attrib_type == UFBX_ELEMENT_LOD_GROUP && source.children.count > 1;
				_hasLevels |= hasLevels;
				for (std::size_t i = 0; i < (hasLevels ? 1 : source.children.count); ++i)
					if (!readNode(*source.children[i], index))
						return false;
				return true;
			}

			/// Gives in index the place in the model of a mesh with the materials of node: two nodes can show the
			/// same triangles with others.
			bool readMesh(const ufbx_mesh& source, const ufbx_node& node, std::uint32_t& index)
			{
				std::vector<std::uint32_t> materials(source.material_parts.count, kNoIndex);
				for (const ufbx_mesh_part& part : source.material_parts)
					if (part.num_triangles > 0 && part.index < node.materials.count && !readMaterial(*node.materials[part.index], materials[part.index]))
						return false;

				const auto [found, isNew] = _meshes.try_emplace({ source.typed_id, materials }, static_cast<std::uint32_t>(_model.meshes.size()));
				index = found->second;
				if (!isNew)
					return true;

				SourceMesh mesh;
				mesh.name = nameOr(source.name, nameOr(node.name, std::format("Mesh {}", source.typed_id)));
				for (const ufbx_mesh_part& part : source.material_parts)
					if (part.num_triangles > 0 && !readPart(source, part, materials[part.index], mesh))
						return false;
				_hasLines |= source.num_point_faces > 0 || source.num_line_faces > 0;
				_hasOtherUvs |= source.uv_sets.count > 1;
				_hasColors |= source.vertex_color.exists;
				_model.meshes.push_back(std::move(mesh));
				return true;
			}

			bool readPart(const ufbx_mesh& source, const ufbx_mesh_part& faces, std::uint32_t material, SourceMesh& mesh)
			{
				SourcePart part;
				part.material = material;
				part.hasNormals = source.vertex_normal.exists;
				part.hasUvs = source.vertex_uv.exists;

				// One vertex per corner: the converter merges the identical ones.
				std::vector<renderer::Vertex>& vertices = part.triangles.vertices;
				vertices.reserve(faces.num_triangles * 3);
				std::vector<std::uint32_t> corners(source.max_face_triangles * 3);
				for (const std::uint32_t face : faces.face_indices) {
					const std::size_t count = std::size_t{ ufbx_triangulate_face(corners.data(), corners.size(), &source, source.faces[face]) } * 3;
					for (std::size_t i = 0; i < count; ++i) {
						const std::uint32_t corner = corners[i];
						if (source.vertex_position.indices[corner] == UFBX_NO_INDEX)
							return fail(std::format("mesh \"{}\" uses vertices it does not have", mesh.name));
						renderer::Vertex& vertex = vertices.emplace_back();
						vertex.position = _conversion.position(ufbx_get_vertex_vec3(&source.vertex_position, corner));
						// ufbx gives 0 for what a corner does not have: such a normal is computed.
						if (part.hasNormals)
							vertex.normal = _conversion.direction(ufbx_get_vertex_vec3(&source.vertex_normal, corner));
						if (part.hasUvs) {
							// (0, 0) is at the bottom left of the image in these formats.
							const ufbx_vec2 uv = ufbx_get_vertex_vec2(&source.vertex_uv, corner);
							vertex.uv = { static_cast<float>(uv.x), static_cast<float>(1.0 - uv.y) };
						}
					}
				}
				std::vector<std::uint32_t>& indices = part.triangles.indices;
				indices.resize(vertices.size());
				for (std::size_t i = 0; i < indices.size(); ++i)
					indices[i] = static_cast<std::uint32_t>(i);
				if (_conversion.isMirrored())
					for (std::size_t i = 0; i < indices.size(); i += 3)
						std::swap(indices[i + 1], indices[i + 2]);
				mesh.parts.push_back(std::move(part));
				return true;
			}

			// --- Materials ---

			static const ufbx_texture* textureOf(const ufbx_material_map& map) noexcept { return map.texture_enabled ? map.texture : nullptr; }

			static const ufbx_texture* firstOf(std::initializer_list<const ufbx_texture*> textures) noexcept
			{
				for (const ufbx_texture* texture : textures)
					if (texture != nullptr)
						return texture;
				return nullptr;
			}

			/// What multiplies an image. In an FBX file, the image takes the place of the value, which often stays
			/// at the grey of a new material; in a .mtl, it is multiplied by it.
			[[nodiscard]] Vec3 colorOf(const ufbx_material_map& color, const ufbx_material_map& factor, float missing) const noexcept
			{
				const bool isReplaced = textureOf(color) != nullptr && !_isObj;
				const Vec3 value = color.has_value && !isReplaced ? Vec3(static_cast<float>(color.value_vec3.x), static_cast<float>(color.value_vec3.y),
					static_cast<float>(color.value_vec3.z)) : Vec3(missing, missing, missing);
				return value * (factor.has_value ? static_cast<float>(factor.value_real) : 1.0f);
			}

			/// ADR-0026, section 3.
			static float roughnessFromShininess(double shininess) noexcept
			{
				return static_cast<float>(std::sqrt(2.0 / (std::max(shininess, 0.0) + 2.0)));
			}

			/// Gives in index the place of a material in the model, read the first time: the ones no mesh uses are
			/// never read.
			bool readMaterial(const ufbx_material& source, std::uint32_t& index)
			{
				if (!_materials[source.typed_id]) {
					SourceMaterial material;
					material.name = nameOr(source.name, std::format("Material {}", source.typed_id));
					_read.clear();
					if (!readColors(source, material) || !(_isObj ? readMtlRoughness(source, material) : readFbxRoughness(source, material))
							|| !readRelief(source, material) || !readMap(textureOf(source.pbr.ambient_occlusion), material.occlusionMap))
						return false;
					for (const ufbx_material_texture& texture : source.textures)
						_hasOtherMaps |= !_read.contains(texture.texture);
					_materials[source.typed_id] = static_cast<std::uint32_t>(_model.materials.size());
					_model.materials.push_back(std::move(material));
				}
				index = *_materials[source.typed_id];
				return true;
			}

			bool readColors(const ufbx_material& source, SourceMaterial& material)
			{
				const bool hasMetal = source.features.pbr.enabled;
				const ufbx_material_map& color = hasMetal ? source.pbr.base_color : source.fbx.diffuse_color;
				const ufbx_material_map& emissive = hasMetal ? source.pbr.emission_color : source.fbx.emission_color;
				const Vec3 base = colorOf(color, hasMetal ? source.pbr.base_factor : source.fbx.diffuse_factor, 1.0f);
				material.baseColor = { base.x, base.y, base.z, 1.0f };
				material.emissive = colorOf(emissive, hasMetal ? source.pbr.emission_factor : source.fbx.emission_factor, textureOf(emissive) != nullptr ? 1.0f : 0.0f);
				if (!readMap(textureOf(color), material.baseColorMap) || !readMap(textureOf(emissive), material.emissiveMap))
					return false;

				// These formats do not say whether leaves have holes or a window lets the light through. An image makes holes
				// (ADR-0026, section 9); a value alone would make all of it disappear.
				const ufbx_texture* opacity = firstOf({ textureOf(source.pbr.opacity), textureOf(source.fbx.transparency_color), textureOf(source.fbx.transparency_factor) });
				if (!readMap(opacity, material.opacityMap))
					return false;
				if (material.opacityMap != kNoIndex) {
					material.masked = true;
					material.twoSided = true;	// they do not say this either, and leaves are often single planes
					_hasTransparency = true;
				} else {
					_hasGlass |= opacityOf(source) < 0.999;
				}
				return true;
			}

			/// From 0, invisible, to 1. Older FBX files say it in several ways, which do not always agree.
			static double opacityOf(const ufbx_material& source) noexcept
			{
				if (source.pbr.opacity.has_value)
					return source.pbr.opacity.value_real;
				if (const ufbx_prop* opacity = ufbx_find_prop(&source.props, "Opacity"))
					return opacity->value_real;
				const ufbx_material_map& color = source.fbx.transparency_color;
				if (!color.has_value)
					return 1.0;
				const double factor = source.fbx.transparency_factor.has_value ? source.fbx.transparency_factor.value_real : 1.0;
				return 1.0 - factor * (color.value_vec3.x + color.value_vec3.y + color.value_vec3.z) / 3.0;
			}

			bool readFbxRoughness(const ufbx_material& source, SourceMaterial& material)
			{
				if (!source.features.pbr.enabled) {
					if (source.fbx.specular_exponent.has_value && source.shader_type != UFBX_SHADER_FBX_LAMBERT)
						material.roughness = roughnessFromShininess(source.fbx.specular_exponent.value_real);
					else if (source.shader_type == UFBX_SHADER_FBX_LAMBERT)
						material.roughness = 1.0f;	// this kind of material has no reflections
					return true;
				}
				const ufbx_material_map& roughness = source.pbr.roughness;
				const ufbx_material_map& metalness = source.pbr.metalness;
				if (textureOf(roughness) != nullptr)
					material.roughness = 1.0f;
				else if (roughness.has_value)
					material.roughness = static_cast<float>(roughness.value_real);
				else if (source.pbr.glossiness.has_value)
					material.roughness = static_cast<float>(1.0 - source.pbr.glossiness.value_real);
				if (textureOf(metalness) != nullptr)
					material.metallic = 1.0f;
				else if (metalness.has_value)
					material.metallic = static_cast<float>(metalness.value_real);
				return readMap(textureOf(roughness), material.roughnessMap) && readMap(textureOf(metalness), material.metallicMap);
			}

			/// Pr and Pm were added to the format later: a file can have them, the older Ns, or both.
			bool readMtlRoughness(const ufbx_material& source, SourceMaterial& material)
			{
				const ufbx_texture* roughnessMap = ufbx_find_prop_texture(&source, "Pr");
				const ufbx_texture* metallicMap = ufbx_find_prop_texture(&source, "Pm");
				if (const ufbx_prop* roughness = ufbx_find_prop(&source.props, "Pr"))
					material.roughness = static_cast<float>(roughness->value_real);
				else if (roughnessMap != nullptr)
					material.roughness = 1.0f;
				else if (source.fbx.specular_exponent.has_value)
					material.roughness = roughnessFromShininess(source.fbx.specular_exponent.value_real);
				if (const ufbx_prop* metallic = ufbx_find_prop(&source.props, "Pm"))
					material.metallic = static_cast<float>(metallic->value_real);
				else if (metallicMap != nullptr)
					material.metallic = 1.0f;
				return readMap(roughnessMap, material.roughnessMap) && readMap(metallicMap, material.metallicMap);
			}

			/// Programs write a normal map where these formats expect heights: only the image tells which one it is.
			bool readRelief(const ufbx_material& source, SourceMaterial& material)
			{
				const ufbx_texture* texture = firstOf({ textureOf(source.pbr.normal_map), textureOf(source.fbx.normal_map), textureOf(source.fbx.bump) });
				std::uint32_t map = kNoIndex;
				if (!readMap(texture, map))
					return false;
				if (map == kNoIndex)
					return true;
				if (isGrey(map)) {
					_hasHeights = true;
					return true;
				}
				material.normalMap = map;
				if (_isObj)
					material.normalScale = static_cast<float>(ufbx_find_real(&texture->props, "bm", 1.0));
				else if (source.shader_type == UFBX_SHADER_BLENDER_PHONG && source.fbx.bump_factor.has_value)
					material.normalScale = static_cast<float>(source.fbx.bump_factor.value_real);	// others count it in heights
				return true;
			}

			/// Whether an image is made of greys: a normal map is mostly blue.
			bool isGrey(std::uint32_t index)
			{
				if (const auto known = _greys.find(index); known != _greys.end())
					return known->second;
				const SourceImage& source = _model.images[index];
				const std::optional<image::Image> image = image::decodeImage(source.file, source.name, image::ColorSpace::Linear);
				bool isGrey = image.has_value();	// a damaged one is refused later, as for every material
				if (image) {
					constexpr int kTolerance = 8;	// a JPEG file moves the colours a little
					const std::vector<std::byte>& pixels = image->levels[0];
					for (std::size_t i = 0; i < pixels.size() && isGrey; i += 4) {
						const auto [low, high] = std::minmax({ std::to_integer<int>(pixels[i]), std::to_integer<int>(pixels[i + 1]), std::to_integer<int>(pixels[i + 2]) });
						isGrey = high - low <= kTolerance;
					}
				}
				_greys.emplace(index, isGrey);
				return isGrey;
			}

			// --- Images ---

			/// Gives in index the place of an image in the model, read the first time; kNoIndex if there is none.
			bool readMap(const ufbx_texture* texture, std::uint32_t& index)
			{
				if (texture == nullptr)
					return true;
				_read.insert(texture);
				if (texture->file_textures.count == 0) {
					_hasOtherImages = true;	// computed by the program that made the model
					return true;
				}
				_hasLayers |= texture->file_textures.count > 1;
				const ufbx_texture& file = *texture->file_textures[0];
				_hasMovedImages |= file.has_uv_transform || (_isObj && (ufbx_find_prop(&file.props, "s") != nullptr || ufbx_find_prop(&file.props, "o") != nullptr));

				// Several materials name the same image, each in a texture of its own.
				const std::string_view name = view(file.relative_filename.length > 0 ? file.relative_filename : file.absolute_filename);
				const std::string key = !name.empty() ? std::string(name) : std::format("\n{}", file.typed_id);	// no path has a line break
				const auto known = _images.find(key);
				if (known != _images.end()) {
					index = known->second;
					return true;
				}
				SourceImage image;
				if (!readImage(file, name, image))
					return false;
				index = static_cast<std::uint32_t>(_model.images.size());
				_images.emplace(key, index);
				_model.images.push_back(std::move(image));
				return true;
			}

			/// An image is inside the .fbx, or in a file of its own.
			bool readImage(const ufbx_texture& source, std::string_view name, SourceImage& image)
			{
				const std::filesystem::path given = toPath(name);
				image.name = name.empty() ? nameOr(source.name, std::format("Image {}", source.typed_id)) : toUtf8(given.filename());
				if (source.content.size > 0) {
					const auto* bytes = static_cast<const std::byte*>(source.content.data);
					image.file.assign(bytes, bytes + source.content.size);
					return true;
				}
				// A path of the artist's computer is never tried, even if it exists here: the build would work on this
				// computer only.
				std::optional<std::vector<std::byte>> bytes;
				if (!name.empty() && !given.has_root_path())
					bytes = readFile((_folder / given).lexically_normal(), _files);
				if (!bytes && !name.empty())
					bytes = readFile(_folder / given.filename(), _files);
				if (!bytes)
					return fail(std::format("image \"{}\": the file does not exist", image.name));
				image.file = std::move(*bytes);
				return true;
			}

			/// ADR-0026, section 9.
			void warnAboutWhatIsIgnored()
			{
				const auto warnIf = [this](bool isIgnored, std::string_view what) {
					if (isIgnored)
						_report.warnings.push_back(std::format("{} ignored", what));
				};
				warnIf(_scene.anim_curves.count > 0, "its animations are");
				warnIf(_scene.skin_deformers.count > 0, "its skeletons are");
				warnIf(_scene.blend_deformers.count > 0, "its morph targets are");
				warnIf(_scene.cameras.count > 0, "its cameras are");
				warnIf(_scene.lights.count > 0, "its lights are");
				warnIf(_hasLines, "its points and lines are");
				warnIf(_scene.nurbs_curves.count > 0 || _scene.nurbs_surfaces.count > 0 || _scene.line_curves.count > 0, "its curves and its curved surfaces are");
				warnIf(_hasHiddenObjects, "its hidden objects are");
				warnIf(_hasLevels, "its lower levels of detail are");
				warnIf(_hasOtherUvs, "its second set of texture coordinates is");
				warnIf(_hasColors, "the colours of its vertices are");
				warnIf(_hasMovedImages, "the moves and the scales of its images are");
				warnIf(_hasLayers, "all but the first image of its layered textures are");
				warnIf(_hasOtherImages, "its textures that are not images are");
				warnIf(_hasHeights, "its images of heights, instead of normals, are");
				warnIf(_hasOtherMaps, "the images of its materials for something else than colour, relief, roughness, metal and holes are");
				if (_hasTransparency)
					_report.warnings.push_back("its transparent materials are solid where their alpha is 0.5 or more, and have holes elsewhere");
				if (_hasGlass)
					_report.warnings.push_back("its transparent materials without an image for it are solid");
			}

			const ufbx_scene& _scene;
			bool _isObj;
			Conversion _conversion;
			std::filesystem::path _folder;
			std::vector<std::filesystem::path>& _files;
			Report& _report;
			SourceModel _model;
			// Their place in the model once read: a mesh with its materials, a material, and an image by the name the
			// file gives it.
			std::map<std::pair<std::uint32_t, std::vector<std::uint32_t>>, std::uint32_t> _meshes;
			std::vector<std::optional<std::uint32_t>> _materials;
			std::map<std::string, std::uint32_t> _images;
			std::map<std::uint32_t, bool> _greys;		///< for the images of relief
			std::set<const ufbx_texture*> _read;		///< of the material being read
			bool _hasLines = false;
			bool _hasHiddenObjects = false;
			bool _hasLevels = false;
			bool _hasOtherUvs = false;
			bool _hasColors = false;
			bool _hasMovedImages = false;
			bool _hasLayers = false;
			bool _hasOtherImages = false;
			bool _hasHeights = false;
			bool _hasOtherMaps = false;
			bool _hasTransparency = false;
			bool _hasGlass = false;
		};
	}

	std::optional<SourceModel> readFbx(const std::filesystem::path& path, std::vector<std::filesystem::path>& files, Report& report)
	{
		std::optional<std::vector<std::byte>> bytes = readFile(path, files);
		if (!bytes) {
			report.error = "the file does not exist, or cannot be read";
			return std::nullopt;
		}
		if (path.extension() == ".obj" || path.extension() == ".OBJ")
			bytes = withoutGroupZero(*bytes);

		const std::string name = toUtf8(path);
		ufbx_load_opts options{};
		options.filename = { name.c_str(), name.size() };	// to find the .mtl, and the format when the contents do not say it
		options.load_external_files = true;
		options.ignore_missing_external_files = true;		// said below, with our words
		options.obj_search_mtl_by_filename = true;
		options.open_file_cb.fn = &openFile;
		options.open_file_cb.user = &files;
		options.node_depth_limit = kMaxDepth;
		options.use_blender_pbr_material = true;
		// Our nodes have no transform for their mesh alone, and all pass their whole scale to their children.
		options.geometry_transform_handling = UFBX_GEOMETRY_TRANSFORM_HANDLING_MODIFY_GEOMETRY;
		options.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_COMPENSATE;
		// Without normals, these formats can still say which edges are smooth: the others get flat ones.
		options.generate_missing_normals = true;
		options.index_error_handling = UFBX_INDEX_ERROR_HANDLING_NO_INDEX;

		ufbx_error error{};
		const ScenePointer scene(ufbx_load_memory(bytes->data(), bytes->size(), &options, &error));
		if (!scene) {
			report.error = describe(error);
			return std::nullopt;
		}
		const ufbx_metadata& metadata = scene->metadata;
		if (metadata.has_warning[UFBX_WARNING_MISSING_EXTERNAL_FILE] && !metadata.has_warning[UFBX_WARNING_IMPLICIT_MTL]) {
			report.error = "its .mtl file does not exist, neither under the name it gives nor under its own";
			return std::nullopt;
		}
		return SceneReader(*scene, path, files, report).read();
	}
}

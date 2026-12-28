#include "AssetTool/GltfReader.h"

#include <array>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <memory>
#include <string_view>
#include <system_error>
#include <utility>

#include "cgltf.h"

namespace lattice::assettool {
	namespace {
		using asset::kNoIndex;

		/// The extensions a file may require: the others would change what it shows.
		constexpr std::array<std::string_view, 2> kKnownExtensions{ "KHR_mesh_quantization", "KHR_materials_emissive_strength" };

		struct GltfDeleter {
			void operator()(cgltf_data* data) const noexcept { cgltf_free(data); }
		};
		using GltfPointer = std::unique_ptr<cgltf_data, GltfDeleter>;

		/// Opens the files for cgltf. Its own function reads UTF-8 paths wrong on Windows, and we want the list
		/// of the files: the build watches them.
		cgltf_result readFile(const cgltf_memory_options*, const cgltf_file_options* options, const char* path, cgltf_size* size, void** data)
		{
			const std::filesystem::path file{ std::u8string(reinterpret_cast<const char8_t*>(path)) };
			static_cast<std::vector<std::filesystem::path>*>(options->user_data)->push_back(file);

			std::error_code error;
			const std::uintmax_t fileSize = std::filesystem::file_size(file, error);
			if (error)
				return cgltf_result_file_not_found;
			// 0: the whole file. A .bin may be longer than what the model says, not shorter.
			const std::size_t wanted = *size != 0 ? *size : static_cast<std::size_t>(fileSize);
			if (wanted > fileSize)
				return cgltf_result_data_too_short;

			std::ifstream stream(file, std::ios::binary);
			void* bytes = std::malloc(wanted != 0 ? wanted : 1);
			if (bytes == nullptr)
				return cgltf_result_out_of_memory;
			if (!stream.read(static_cast<char*>(bytes), static_cast<std::streamsize>(wanted))) {
				std::free(bytes);
				return cgltf_result_io_error;
			}
			*size = wanted;
			*data = bytes;
			return cgltf_result_success;
		}

		void releaseFile(const cgltf_memory_options*, const cgltf_file_options*, void* data) { std::free(data); }

		const char* describe(cgltf_result result) noexcept
		{
			switch (result) {
			case cgltf_result_data_too_short:  return "it is cut: some of its data is missing";
			case cgltf_result_unknown_format:  return "it is not a glTF file, or its data is in a form the tool does not know";
			case cgltf_result_invalid_json:    return "its JSON is not valid";
			case cgltf_result_invalid_gltf:    return "it is not a valid glTF file";
			case cgltf_result_file_not_found:  return "the file does not exist";
			case cgltf_result_io_error:        return "the file cannot be read";
			case cgltf_result_out_of_memory:   return "there is not enough memory";
			case cgltf_result_legacy_gltf:     return "it is a glTF 1 file, the tool reads glTF 2";
			default:                           return "it cannot be read";
			}
		}

		/// A name of the file, or other if it has none. JSON can hide characters behind \u codes.
		std::string nameOr(const char* name, std::string other)
		{
			if (name == nullptr || *name == '\0')
				return other;
			std::string decoded(name);
			decoded.resize(cgltf_decode_string(decoded.data()));
			return decoded;
		}

		class SceneReader {
		public:
			/// path is the one of the model: the images beside it are found from there.
			SceneReader(const cgltf_data& data, const cgltf_options& options, const std::filesystem::path& path, Report& report)
				: _data(data), _options(options), _folder(path.parent_path()), _report(report), _materials(data.materials_count), _images(data.images_count) {}

			std::optional<SourceModel> read()
			{
				for (std::size_t i = 0; i < _data.meshes_count; ++i)
					if (!readMesh(_data.meshes[i], i))
						return std::nullopt;

				// The scene the file asks for, or its first one. Without any, every node.
				const cgltf_scene* scene = _data.scene != nullptr ? _data.scene : (_data.scenes_count > 0 ? _data.scenes : nullptr);
				if (scene != nullptr) {
					for (std::size_t i = 0; i < scene->nodes_count; ++i)
						readNode(*scene->nodes[i], kNoIndex);
				} else {
					for (std::size_t i = 0; i < _data.nodes_count; ++i)
						if (_data.nodes[i].parent == nullptr)
							readNode(_data.nodes[i], kNoIndex);
				}
				warnAboutWhatIsIgnored();
				return std::move(_model);
			}

		private:
			bool fail(std::string error)
			{
				_report.error = std::move(error);
				return false;
			}

			bool readMesh(const cgltf_mesh& source, std::size_t number)
			{
				SourceMesh mesh;
				mesh.name = nameOr(source.name, std::format("Mesh {}", number));
				for (std::size_t i = 0; i < source.primitives_count; ++i)
					if (!readPart(source.primitives[i], i, mesh))
						return false;
				_model.meshes.push_back(std::move(mesh));
				return true;
			}

			/// Reads an attribute into the same member of every vertex, which has Count floats.
			template<std::size_t Count, typename Member>
			bool readAttribute(const cgltf_accessor& accessor, Member renderer::Vertex::* member, std::vector<renderer::Vertex>& vertices)
			{
				static_assert(sizeof(Member) == Count * sizeof(float));
				if (cgltf_num_components(accessor.type) != Count)
					return false;
				std::vector<float> values(vertices.size() * Count);
				if (cgltf_accessor_unpack_floats(&accessor, values.data(), values.size()) != values.size())
					return false;
				for (std::size_t i = 0; i < vertices.size(); ++i)
					std::memcpy(&(vertices[i].*member), values.data() + i * Count, sizeof(Member));
				return true;
			}

			bool readPart(const cgltf_primitive& source, std::size_t number, SourceMesh& mesh)
			{
				if (source.type == cgltf_primitive_type_points || source.type == cgltf_primitive_type_lines
						|| source.type == cgltf_primitive_type_line_loop || source.type == cgltf_primitive_type_line_strip) {
					_hasLines = true;
					return true;
				}

				const cgltf_accessor* position = cgltf_find_accessor(&source, cgltf_attribute_type_position, 0);
				if (position == nullptr)
					return true;	// allowed by the format: there is nothing to draw

				SourcePart part;
				std::vector<renderer::Vertex>& vertices = part.triangles.vertices;
				vertices.resize(position->count);
				bool isRight = readAttribute<3>(*position, &renderer::Vertex::position, vertices);
				if (const cgltf_accessor* normal = cgltf_find_accessor(&source, cgltf_attribute_type_normal, 0)) {
					isRight = isRight && readAttribute<3>(*normal, &renderer::Vertex::normal, vertices);
					part.hasNormals = true;
				}
				if (const cgltf_accessor* uv = cgltf_find_accessor(&source, cgltf_attribute_type_texcoord, 0)) {
					isRight = isRight && readAttribute<2>(*uv, &renderer::Vertex::uv, vertices);
					part.hasUvs = true;
				}
				if (const cgltf_accessor* tangent = cgltf_find_accessor(&source, cgltf_attribute_type_tangent, 0)) {
					isRight = isRight && readAttribute<4>(*tangent, &renderer::Vertex::tangent, vertices);
					part.hasTangents = true;
				}
				if (!isRight)
					return fail(std::format("part {} of mesh \"{}\" has vertices that cannot be read", number, mesh.name));

				if (!readIndices(source, part.triangles))
					return fail(std::format("part {} of mesh \"{}\" uses vertices it does not have, or does not make whole triangles", number, mesh.name));

				if (source.material != nullptr && !readMaterial(*source.material, part.material))
					return false;
				_hasTargets |= source.targets_count > 0;
				_hasOtherUvs |= cgltf_find_accessor(&source, cgltf_attribute_type_texcoord, 1) != nullptr;
				_hasColors |= cgltf_find_accessor(&source, cgltf_attribute_type_color, 0) != nullptr;
				mesh.parts.push_back(std::move(part));
				return true;
			}

			// --- Materials ---

			/// Gives in index the place of a material in the model, read the first time: the ones no mesh uses are
			/// never read.
			bool readMaterial(const cgltf_material& source, std::uint32_t& index)
			{
				const std::size_t number = static_cast<std::size_t>(&source - _data.materials);
				if (!_materials[number]) {
					const cgltf_pbr_metallic_roughness& values = source.pbr_metallic_roughness;	// 1 for all that the file does not say
					SourceMaterial material;
					material.name = nameOr(source.name, std::format("Material {}", number));
					material.baseColor = { values.base_color_factor[0], values.base_color_factor[1], values.base_color_factor[2], values.base_color_factor[3] };
					material.metallic = values.metallic_factor;
					material.roughness = values.roughness_factor;
					material.twoSided = source.double_sided != 0;
					// A transparent one is masked too, with the default cutoff (ADR-0026, section 9).
					material.masked = source.alpha_mode != cgltf_alpha_mode_opaque;
					if (source.alpha_mode == cgltf_alpha_mode_mask)
						material.alphaCutoff = source.alpha_cutoff;
					const float strength = source.has_emissive_strength ? source.emissive_strength.emissive_strength : 1.0f;
					material.emissive = math::Vec3(source.emissive_factor[0], source.emissive_factor[1], source.emissive_factor[2]) * strength;
					if (!readMap(values.base_color_texture, material.baseColorMap) || !readMap(values.metallic_roughness_texture, material.metallicRoughnessMap)
							|| !readMap(source.normal_texture, material.normalMap) || !readMap(source.occlusion_texture, material.occlusionMap)
							|| !readMap(source.emissive_texture, material.emissiveMap))
						return false;
					if (material.normalMap != kNoIndex)
						material.normalScale = source.normal_texture.scale;
					if (material.occlusionMap != kNoIndex)
						material.occlusionStrength = source.occlusion_texture.scale;	// cgltf gives both the same name

					_hasTransparency |= source.alpha_mode == cgltf_alpha_mode_blend;
					_hasOldMaterials |= source.has_pbr_specular_glossiness && !source.has_pbr_metallic_roughness;
					_materials[number] = static_cast<std::uint32_t>(_model.materials.size());
					_model.materials.push_back(std::move(material));
				}
				index = *_materials[number];
				return true;
			}

			/// Gives in index the place of an image in the model, read the first time; kNoIndex if there is none.
			bool readMap(const cgltf_texture_view& view, std::uint32_t& index)
			{
				if (view.texture == nullptr)
					return true;
				if (view.texture->image == nullptr) {
					_hasOtherImages = true;	// WebP or KTX2, without a PNG or a JPEG beside it
					return true;
				}
				_hasMovedImages |= view.has_transform != 0;
				_hasOtherUvs |= view.texcoord != 0;

				const std::size_t number = static_cast<std::size_t>(view.texture->image - _data.images);
				if (!_images[number]) {
					SourceImage image;
					if (!readImage(_data.images[number], number, image))
						return false;
					_images[number] = static_cast<std::uint32_t>(_model.images.size());
					_model.images.push_back(std::move(image));
				}
				index = *_images[number];
				return true;
			}

			/// An image is inside the .glb or the .bin, in the JSON as text, or in a file of its own.
			bool readImage(const cgltf_image& source, std::size_t number, SourceImage& image)
			{
				const std::string_view uri = source.uri != nullptr ? std::string_view(source.uri) : std::string_view();
				const bool isText = uri.starts_with("data:");
				image.name = nameOr(source.name, !uri.empty() && !isText ? decodeUri(uri) : std::format("Image {}", number));

				if (source.buffer_view != nullptr) {
					const auto* bytes = reinterpret_cast<const std::byte*>(cgltf_buffer_view_data(source.buffer_view));
					if (bytes == nullptr)
						return fail(std::format("image \"{}\" has no data", image.name));
					image.file.assign(bytes, bytes + source.buffer_view->size);
					return true;
				}
				if (uri.empty())
					return fail(std::format("image \"{}\" has no data", image.name));

				cgltf_size size = 0;
				void* data = nullptr;
				cgltf_result result = cgltf_result_unknown_format;
				if (isText) {
					constexpr std::string_view kBase64 = ";base64,";
					const std::size_t start = uri.find(kBase64);
					if (start != std::string_view::npos) {
						// 4 characters for 3 bytes; the = at the end only fill the last four.
						const std::string_view text = uri.substr(start + kBase64.size());
						size = text.substr(0, text.find('=')).size() * 3 / 4;
						result = cgltf_load_buffer_base64(&_options, size, text.data(), &data);
					}
				} else {
					const std::string relative = decodeUri(uri);
					const std::u8string file = (_folder / std::u8string(relative.begin(), relative.end())).u8string();
					result = readFile(nullptr, &_options.file, reinterpret_cast<const char*>(file.c_str()), &size, &data);
				}
				if (result != cgltf_result_success)
					return fail(std::format("image \"{}\": {}", image.name, describe(result)));
				const auto* bytes = static_cast<const std::byte*>(data);
				image.file.assign(bytes, bytes + size);
				std::free(data);
				return true;
			}

			/// "Bois%20clair.png" is "Bois clair.png".
			static std::string decodeUri(std::string_view uri)
			{
				std::string decoded(uri);
				decoded.resize(cgltf_decode_string(decoded.data()));
				decoded.resize(cgltf_decode_uri(decoded.data()));
				return decoded;
			}

			/// Three indices per triangle, whatever the way the file lists them.
			static bool readIndices(const cgltf_primitive& source, renderer::MeshData& mesh)
			{
				std::vector<std::uint32_t> list(source.indices != nullptr ? source.indices->count : mesh.vertices.size());
				for (std::size_t i = 0; i < list.size(); ++i) {
					const std::size_t index = source.indices != nullptr ? cgltf_accessor_read_index(source.indices, i) : i;
					if (index >= mesh.vertices.size())
						return false;
					list[i] = static_cast<std::uint32_t>(index);
				}

				if (source.type == cgltf_primitive_type_triangles) {
					mesh.indices = std::move(list);
					return mesh.indices.size() % 3 == 0;
				}
				const bool isFan = source.type == cgltf_primitive_type_triangle_fan;
				for (std::size_t i = 2; i < list.size(); ++i) {
					// In a strip, every other triangle goes the other way round.
					const bool isTurned = !isFan && i % 2 != 0;
					mesh.indices.push_back(isFan ? list[0] : list[i - 2]);
					mesh.indices.push_back(isTurned ? list[i] : list[i - 1]);
					mesh.indices.push_back(isTurned ? list[i - 1] : list[i]);
				}
				return true;
			}

			/// Adds a node, then the ones below it: parents are always before their children.
			void readNode(const cgltf_node& source, std::uint32_t parent)
			{
				SourceNode node;
				node.parent = parent;
				if (source.mesh != nullptr)
					node.mesh = static_cast<std::uint32_t>(cgltf_mesh_index(&_data, source.mesh));
				node.name = nameOr(source.name, node.mesh != kNoIndex ? _model.meshes[node.mesh].name
					: std::format("Node {}", cgltf_node_index(&_data, &source)));

				if (source.has_matrix) {
					const cgltf_float* m = source.matrix;	// column by column
					node.position = { m[12], m[13], m[14] };
					node.linear = math::Mat3::fromColumns({ m[0], m[1], m[2] }, { m[4], m[5], m[6] }, { m[8], m[9], m[10] });
				} else {
					if (source.has_translation)
						node.position = { source.translation[0], source.translation[1], source.translation[2] };
					if (source.has_rotation)
						node.rotation = math::Quat(source.rotation[0], source.rotation[1], source.rotation[2], source.rotation[3]);
					if (source.has_scale)
						node.scale = { source.scale[0], source.scale[1], source.scale[2] };
				}
				_hasSkins |= source.skin != nullptr;
				_hasCameras |= source.camera != nullptr;
				_hasLights |= source.light != nullptr;

				const std::uint32_t index = static_cast<std::uint32_t>(_model.nodes.size());
				_model.nodes.push_back(std::move(node));
				for (std::size_t i = 0; i < source.children_count; ++i)
					readNode(*source.children[i], index);
			}

			/// ADR-0026, section 9.
			void warnAboutWhatIsIgnored()
			{
				const auto warnIf = [this](bool isIgnored, std::string_view what) {
					if (isIgnored)
						_report.warnings.push_back(std::format("{} ignored", what));
				};
				warnIf(_data.animations_count > 0, "its animations are");
				warnIf(_hasSkins, "its skeletons are");
				warnIf(_hasTargets, "its morph targets are");
				warnIf(_hasCameras, "its cameras are");
				warnIf(_hasLights, "its lights are");
				warnIf(_hasLines, "its points and lines are");
				warnIf(_hasOtherUvs, "its second set of texture coordinates is");
				warnIf(_hasColors, "the colours of its vertices are");
				warnIf(_hasMovedImages, "the moves and the scales of its images are");
				warnIf(_hasOtherImages, "its images that are neither PNG nor JPEG are");
				warnIf(_hasOldMaterials, "its materials made of specular and glossiness are");
				if (_hasTransparency)
					_report.warnings.push_back("its transparent materials are solid where their alpha is 0.5 or more, and have holes elsewhere");
			}

			const cgltf_data& _data;
			const cgltf_options& _options;
			std::filesystem::path _folder;
			Report& _report;
			SourceModel _model;
			// Per material and per image of the file, its place in the model once read.
			std::vector<std::optional<std::uint32_t>> _materials;
			std::vector<std::optional<std::uint32_t>> _images;
			bool _hasSkins = false;
			bool _hasTargets = false;
			bool _hasCameras = false;
			bool _hasLights = false;
			bool _hasLines = false;
			bool _hasOtherUvs = false;
			bool _hasColors = false;
			bool _hasMovedImages = false;
			bool _hasOtherImages = false;
			bool _hasOldMaterials = false;
			bool _hasTransparency = false;
		};
	}

	std::optional<SourceModel> readGltf(const std::filesystem::path& path, std::vector<std::filesystem::path>& files, Report& report)
	{
		cgltf_options options{};
		options.file.read = &readFile;
		options.file.release = &releaseFile;
		options.file.user_data = &files;
		const std::u8string utf8 = path.u8string();
		const char* name = reinterpret_cast<const char*>(utf8.c_str());

		cgltf_data* parsed = nullptr;
		if (const cgltf_result result = cgltf_parse_file(&options, name, &parsed); result != cgltf_result_success) {
			report.error = describe(result);
			return std::nullopt;
		}
		const GltfPointer data(parsed);

		for (std::size_t i = 0; i < data->extensions_required_count; ++i) {
			const std::string_view extension = data->extensions_required[i];
			bool isKnown = false;
			for (const std::string_view known : kKnownExtensions)
				isKnown |= extension == known;
			if (!isKnown) {
				report.error = std::format("it needs the glTF extension {}, which the tool does not know", extension);
				return std::nullopt;
			}
		}

		const std::size_t filesBefore = files.size();
		if (const cgltf_result result = cgltf_load_buffers(&options, data.get(), name); result != cgltf_result_success) {
			// The last file opened is the one at fault, if there is one: the data can also be inside the model.
			if (files.size() > filesBefore) {
				const std::u8string file = files.back().filename().u8string();
				report.error = std::format("its data file {}: {}", std::string(file.begin(), file.end()), describe(result));
			} else {
				report.error = describe(result);
			}
			return std::nullopt;
		}
		if (const cgltf_result result = cgltf_validate(data.get()); result != cgltf_result_success) {
			report.error = describe(result);
			return std::nullopt;
		}
		return SceneReader(*data, options, path, report).read();
	}
}

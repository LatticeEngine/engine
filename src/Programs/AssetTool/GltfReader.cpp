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
		constexpr std::array<std::string_view, 1> kKnownExtensions{ "KHR_mesh_quantization" };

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
			SceneReader(const cgltf_data& data, Report& report) : _data(data), _report(report) {}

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

				_hasTargets |= source.targets_count > 0;
				_hasOtherUvs |= cgltf_find_accessor(&source, cgltf_attribute_type_texcoord, 1) != nullptr;
				_hasColors |= cgltf_find_accessor(&source, cgltf_attribute_type_color, 0) != nullptr;
				mesh.parts.push_back(std::move(part));
				return true;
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
			}

			const cgltf_data& _data;
			Report& _report;
			SourceModel _model;
			bool _hasSkins = false;
			bool _hasTargets = false;
			bool _hasCameras = false;
			bool _hasLights = false;
			bool _hasLines = false;
			bool _hasOtherUvs = false;
			bool _hasColors = false;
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
		return SceneReader(*data, report).read();
	}
}

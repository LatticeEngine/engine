#include "AssetTool/ModelConverter.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <format>
#include <unordered_map>
#include <utility>

#include "AssetTool/MaterialConverter.h"

#include "mikktspace.h"

namespace lattice::assettool {
	namespace {
		using asset::kNoIndex;
		using math::Mat3;
		using math::Quat;
		using math::Vec3;
		using math::Vec4;
		using renderer::MeshData;
		using renderer::Vertex;

		bool isFinite(const Vec3& v) noexcept { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

		/// v with a length of 1, or 0 if it has no direction.
		Vec3 normalisedOrZero(const Vec3& v) noexcept
		{
			const float length = v.length();
			return length > 0.0f && std::isfinite(length) ? v * (1.0f / length) : Vec3(0.0f, 0.0f, 0.0f);
		}

		// --- Transforms ---

		/// The rotation and the scale of a node as a matrix.
		Mat3 linearOf(const SourceNode& node) noexcept
		{
			if (node.linear)
				return *node.linear;
			return Mat3::fromColumns(node.rotation * Vec3(node.scale.x, 0.0f, 0.0f), node.rotation * Vec3(0.0f, node.scale.y, 0.0f),
				node.rotation * Vec3(0.0f, 0.0f, node.scale.z));
		}

		/// Finds the rotation and the scale that make linear. Returns false if there are none: its columns are
		/// not perpendicular (a skew), or one of them is 0.
		bool split(const Mat3& linear, Quat& rotation, Vec3& scale) noexcept
		{
			constexpr float kTolerance = 1e-4f;	// files round their numbers
			const Vec3 x = linear.column(0);
			const Vec3 y = linear.column(1);
			const Vec3 z = linear.column(2);
			scale = Vec3(x.length(), y.length(), z.length());
			if (scale.x == 0.0f || scale.y == 0.0f || scale.z == 0.0f)
				return false;
			if (std::abs(x.dotProduct(y)) > kTolerance * scale.x * scale.y || std::abs(y.dotProduct(z)) > kTolerance * scale.y * scale.z
					|| std::abs(z.dotProduct(x)) > kTolerance * scale.z * scale.x)
				return false;
			// A mirror is not a rotation: it goes into the scale.
			if (linear.determinant() < 0.0f)
				scale.x = -scale.x;
			rotation = Quat::fromRotationMatrix(Mat3::fromColumns(x * (1.0f / scale.x), y * (1.0f / scale.y), z * (1.0f / scale.z)));
			return true;
		}

		// --- Triangles ---

		/// One vertex for each corner of each triangle. Everything is then computed per corner; mergeVertices
		/// puts the indices back.
		std::vector<Vertex> separateCorners(const MeshData& mesh)
		{
			std::vector<Vertex> corners;
			corners.reserve(mesh.indices.size());
			for (const std::uint32_t index : mesh.indices)
				corners.push_back(mesh.vertices[index]);
			return corners;
		}

		/// Removes the triangles without area: nothing of them is seen, and they have no normal.
		void removeFlatTriangles(std::vector<Vertex>& corners)
		{
			std::size_t kept = 0;
			for (std::size_t i = 0; i < corners.size(); i += 3) {
				const Vec3& a = corners[i].position;
				const Vec3 across = (corners[i + 1].position - a).crossProduct(corners[i + 2].position - a);
				if (across.x == 0.0f && across.y == 0.0f && across.z == 0.0f)
					continue;
				for (std::size_t j = 0; j < 3; ++j)
					corners[kept++] = corners[i + j];
			}
			corners.resize(kept);
		}

		/// Makes the normals of length 1. The missing ones become the one of their triangle.
		void fixNormals(std::vector<Vertex>& corners, bool hasNormals) noexcept
		{
			for (std::size_t i = 0; i < corners.size(); i += 3) {
				// Made of length 1 first: the product of two small edges could be too small for a float.
				const Vec3 first = normalisedOrZero(corners[i + 1].position - corners[i].position);
				const Vec3 second = normalisedOrZero(corners[i + 2].position - corners[i].position);
				const Vec3 flat = normalisedOrZero(first.crossProduct(second));
				for (std::size_t j = i; j < i + 3; ++j) {
					const Vec3 normal = hasNormals ? normalisedOrZero(corners[j].normal) : Vec3(0.0f, 0.0f, 0.0f);
					corners[j].normal = normal.length() > 0.0f ? normal : flat;
				}
			}
		}

		/// Computes the tangents with MikkTSpace, as Blender does when it makes a normal map.
		void computeTangents(std::vector<Vertex>& corners)
		{
			using Context = SMikkTSpaceContext;
			static constexpr auto corner = [](const Context* context, int face, int vertex) -> Vertex& {
				return (*static_cast<std::vector<Vertex>*>(context->m_pUserData))[static_cast<std::size_t>(face) * 3 + static_cast<std::size_t>(vertex)];
			};
			SMikkTSpaceInterface callbacks{};
			callbacks.m_getNumFaces = [](const Context* context) {
				return static_cast<int>(static_cast<const std::vector<Vertex>*>(context->m_pUserData)->size() / 3);
			};
			callbacks.m_getNumVerticesOfFace = [](const Context*, int) { return 3; };
			callbacks.m_getPosition = [](const Context* context, float* out, int face, int vertex) {
				const Vec3& position = corner(context, face, vertex).position;
				out[0] = position.x;
				out[1] = position.y;
				out[2] = position.z;
			};
			callbacks.m_getNormal = [](const Context* context, float* out, int face, int vertex) {
				const Vec3& normal = corner(context, face, vertex).normal;
				out[0] = normal.x;
				out[1] = normal.y;
				out[2] = normal.z;
			};
			callbacks.m_getTexCoord = [](const Context* context, float* out, int face, int vertex) {
				const math::Vec2& uv = corner(context, face, vertex).uv;
				out[0] = uv.x;
				out[1] = 1.0f - uv.y;	// MikkTSpace wants the top of the image where v is large
			};
			callbacks.m_setTSpaceBasic = [](const Context* context, const float* tangent, float sign, int face, int vertex) {
				corner(context, face, vertex).tangent = Vec4(tangent[0], tangent[1], tangent[2], sign);
			};
			Context context{};
			context.m_pInterface = &callbacks;
			context.m_pUserData = &corners;
			genTangSpaceDefault(&context);
		}

		/// Makes the tangents of length 1, and removes the ones a shader could not use: along the normal, there
		/// is no direction left on the surface.
		void fixTangents(std::vector<Vertex>& corners) noexcept
		{
			for (Vertex& vertex : corners) {
				const Vec3 tangent = normalisedOrZero(Vec3(vertex.tangent.x, vertex.tangent.y, vertex.tangent.z));
				const Vec3 onSurface = tangent - vertex.normal * vertex.normal.dotProduct(tangent);
				if (onSurface.length() < 0.001f)
					vertex.tangent = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
				else
					vertex.tangent = Vec4(tangent.x, tangent.y, tangent.z, vertex.tangent.w < 0.0f ? -1.0f : 1.0f);
			}
		}

		/// Applies to the vertices what the transform of their node cannot hold.
		void deform(std::vector<Vertex>& corners, const Mat3& linear) noexcept
		{
			// The normals follow the inverse transpose, here without its division: it exists even for a flat
			// matrix. A mirror turns them inside out, and the image over.
			const Vec3 x = linear.column(0);
			const Vec3 y = linear.column(1);
			const Vec3 z = linear.column(2);
			const float side = linear.determinant() < 0.0f ? -1.0f : 1.0f;
			const Mat3 normals = Mat3::fromColumns(y.crossProduct(z) * side, z.crossProduct(x) * side, x.crossProduct(y) * side);
			for (Vertex& vertex : corners) {
				vertex.position = linear * vertex.position;
				vertex.normal = normalisedOrZero(normals * vertex.normal);
				const Vec3 tangent = normalisedOrZero(linear * Vec3(vertex.tangent.x, vertex.tangent.y, vertex.tangent.z));
				vertex.tangent = Vec4(tangent.x, tangent.y, tangent.z, vertex.tangent.w * side);
			}
			if (side < 0.0f)
				for (std::size_t i = 0; i < corners.size(); i += 3)
					std::swap(corners[i + 1], corners[i + 2]);
		}

		/// From the conventions of a SourceModel to the ones of the engine: everything is mirrored along x.
		void toEngine(std::vector<Vertex>& corners, float scale) noexcept
		{
			for (Vertex& vertex : corners) {
				vertex.position = Vec3(-vertex.position.x, vertex.position.y, vertex.position.z) * scale;
				vertex.normal.x = -vertex.normal.x;
				vertex.tangent.x = -vertex.tangent.x;
				vertex.tangent.w = -vertex.tangent.w;
			}
			for (std::size_t i = 0; i < corners.size(); i += 3)
				std::swap(corners[i + 1], corners[i + 2]);
		}

		/// The bits of a vertex: two vertices are the same if all of them are.
		using VertexKey = std::array<std::uint32_t, sizeof(Vertex) / sizeof(std::uint32_t)>;

		struct VertexKeyHash {
			std::size_t operator()(const VertexKey& key) const noexcept
			{
				std::uint64_t hash = 14695981039346656037u;	// FNV-1a
				for (const std::uint32_t part : key)
					hash = (hash ^ part) * 1099511628211u;
				return static_cast<std::size_t>(hash ^ (hash >> 32));
			}
		};

		/// Keeps one copy of each vertex.
		MeshData mergeVertices(std::vector<Vertex>& corners)
		{
			MeshData mesh;
			mesh.indices.reserve(corners.size());
			std::unordered_map<VertexKey, std::uint32_t, VertexKeyHash> known;
			known.reserve(corners.size());
			for (Vertex& vertex : corners) {
				// -0 and 0 are the same place, with different bits.
				for (float* value : { &vertex.position.x, &vertex.position.y, &vertex.position.z, &vertex.normal.x, &vertex.normal.y, &vertex.normal.z,
						&vertex.uv.x, &vertex.uv.y, &vertex.tangent.x, &vertex.tangent.y, &vertex.tangent.z, &vertex.tangent.w })
					*value += 0.0f;
				const auto [found, isNew] = known.try_emplace(std::bit_cast<VertexKey>(vertex), static_cast<std::uint32_t>(mesh.vertices.size()));
				if (isNew)
					mesh.vertices.push_back(vertex);
				mesh.indices.push_back(found->second);
			}
			return mesh;
		}

		// --- The model ---

		class Converter {
		public:
			Converter(const SourceModel& model, const ConvertOptions& options, Report& report)
				: _model(model), _options(options), _report(report), _shared(model.meshes.size()) {}

			std::optional<asset::MotifData> convert()
			{
				if (!areNumbersFinite())
					return std::nullopt;
				_deformations.reserve(_model.nodes.size());
				_motif.nodes.reserve(_model.nodes.size());
				for (const SourceNode& node : _model.nodes)
					addNode(node);
				if (_motif.meshes.empty())
					_report.warnings.push_back("it has no triangles to show");
				if (!convertMaterials(_model, _options.flipGreen, _motif, _report))
					return std::nullopt;
				return std::move(_motif);
			}

		private:
			bool areNumbersFinite()
			{
				for (const SourceMesh& mesh : _model.meshes)
					for (const SourcePart& part : mesh.parts)
						for (const Vertex& vertex : part.triangles.vertices)
							if (!isFinite(vertex.position) || !std::isfinite(vertex.uv.x) || !std::isfinite(vertex.uv.y)) {
								_report.error = std::format("mesh \"{}\" has a vertex that is infinite or not a number", mesh.name);
								return false;
							}
				for (const SourceNode& node : _model.nodes) {
					const Mat3 linear = linearOf(node);
					if (!isFinite(node.position) || !isFinite(linear.column(0)) || !isFinite(linear.column(1)) || !isFinite(linear.column(2))) {
						_report.error = std::format("the transform of \"{}\" is infinite or not a number", node.name);
						return false;
					}
				}
				return true;
			}

			void addNode(const SourceNode& source)
			{
				// What the parent could not hold: its children have to follow it as well.
				const std::optional<Mat3> inherited = source.parent != kNoIndex ? _deformations[source.parent] : std::nullopt;
				std::optional<Mat3> deformation;
				Vec3 position = source.position;
				Quat rotation = source.rotation.length() > 0.0f ? source.rotation.normalisedCopy() : Quat();
				Vec3 scale = source.scale;
				if (inherited || source.linear) {
					Mat3 linear = linearOf(source);
					if (inherited) {
						position = *inherited * position;
						linear = *inherited * linear;
					}
					if (!split(linear, rotation, scale)) {
						rotation = Quat();
						scale = Vec3(1.0f, 1.0f, 1.0f);
						deformation = linear;
					}
				}

				asset::MotifNode node;
				node.name = shorten(source.name);
				node.parent = source.parent;
				if (source.mesh != kNoIndex)
					node.mesh = meshFor(source.mesh, deformation);
				// Mirrored along x, like the vertices: a rotation then turns the other way around y and z.
				// With 0 instead of -0, so that the same model gives the same file whatever its format.
				node.position = Vec3(0.0f - position.x, position.y + 0.0f, position.z + 0.0f) * _options.scale;
				node.rotation = Quat(rotation.x + 0.0f, 0.0f - rotation.y, 0.0f - rotation.z, rotation.w);
				node.scale = scale;
				_motif.nodes.push_back(std::move(node));
				_deformations.push_back(deformation);
			}

			/// The mesh of the motif for a mesh of the model: the same for every node, unless one deforms it.
			std::uint32_t meshFor(std::uint32_t source, const std::optional<Mat3>& deformation)
			{
				if (deformation)
					return addMesh(_model.meshes[source], deformation);
				if (!_shared[source])
					_shared[source] = addMesh(_model.meshes[source], std::nullopt);
				return *_shared[source];
			}

			/// kNoIndex if there is nothing to draw in it.
			std::uint32_t addMesh(const SourceMesh& source, const std::optional<Mat3>& deformation)
			{
				asset::MotifMesh mesh;
				mesh.name = shorten(source.name);
				for (const SourcePart& part : source.parts) {
					std::vector<Vertex> corners = separateCorners(part.triangles);
					removeFlatTriangles(corners);
					fixNormals(corners, part.hasNormals);
					// Tangents without normals were made for others than the flat ones.
					if (part.hasUvs && !(part.hasTangents && part.hasNormals))
						computeTangents(corners);
					if (part.hasUvs)
						fixTangents(corners);
					else
						for (Vertex& vertex : corners)
							vertex.tangent = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
					if (deformation) {
						deform(corners, *deformation);
						removeFlatTriangles(corners);	// a scale of 0 can make some
					}
					if (corners.empty())
						continue;
					toEngine(corners, _options.scale);
					mesh.parts.push_back({ mergeVertices(corners), part.material });
				}
				if (mesh.parts.empty())
					return kNoIndex;
				_motif.meshes.push_back(std::move(mesh));
				return static_cast<std::uint32_t>(_motif.meshes.size() - 1);
			}

			const SourceModel& _model;
			const ConvertOptions& _options;
			Report& _report;
			asset::MotifData _motif;
			std::vector<std::optional<std::uint32_t>> _shared;	///< per mesh of the model, the one of the motif
			std::vector<std::optional<Mat3>> _deformations;		///< per node, what its transform cannot hold
		};
	}

	std::optional<asset::MotifData> convertModel(const SourceModel& model, const ConvertOptions& options, Report& report)
	{
		return Converter(model, options, report).convert();
	}
}

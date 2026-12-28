#include "Asset/MotifFile.h"

#include <algorithm>
#include <cassert>
#include <utility>

#include "IO/ByteReader.h"
#include "IO/ByteWriter.h"
#include "Logging/Logger.h"
#include "RHI/Texture.h"

namespace lattice::asset {
	namespace {
		// Sizes of the fixed parts of the layout (see MotifFile.h).
		constexpr std::size_t kHeaderSize = 24;
		constexpr std::size_t kNameSize = 2;	///< of an empty name: its length
		constexpr std::size_t kNodeSize = 48;	///< without the name
		constexpr std::size_t kMeshSize = 4;	///< without the name nor the parts
		constexpr std::size_t kPartSize = 12;	///< without the vertices nor the indices
		constexpr std::size_t kVertexSize = 48;
		constexpr std::size_t kIndexSize = 4;
		constexpr std::size_t kMaterialSize = 56;	///< without the name
		constexpr std::size_t kTextureSize = 24;	///< without the name nor the levels
		constexpr std::uint32_t kTwoSided = 1;		///< a flag of a material
		constexpr std::uint32_t kMasked = 2;		///< another one
		constexpr std::uint32_t kBlockSide = 4;		///< of a compressed block, in pixels

		void writeCount(io::ByteWriter& out, std::size_t count)
		{
			assert(count <= std::numeric_limits<std::uint32_t>::max());
			out.writeU32(static_cast<std::uint32_t>(count));
		}

		void writeVec3(io::ByteWriter& out, const math::Vec3& value)
		{
			out.writeFloat(value.x);
			out.writeFloat(value.y);
			out.writeFloat(value.z);
		}

		void writeNode(io::ByteWriter& out, const MotifNode& node)
		{
			out.writeName(node.name);
			out.writeU32(node.parent);
			out.writeU32(node.mesh);
			writeVec3(out, node.position);
			out.writeFloat(node.rotation.x);
			out.writeFloat(node.rotation.y);
			out.writeFloat(node.rotation.z);
			out.writeFloat(node.rotation.w);
			writeVec3(out, node.scale);
		}

		void writeVertex(io::ByteWriter& out, const renderer::Vertex& vertex)
		{
			writeVec3(out, vertex.position);
			writeVec3(out, vertex.normal);
			out.writeFloat(vertex.uv.x);
			out.writeFloat(vertex.uv.y);
			out.writeFloat(vertex.tangent.x);
			out.writeFloat(vertex.tangent.y);
			out.writeFloat(vertex.tangent.z);
			out.writeFloat(vertex.tangent.w);
		}

		void writePart(io::ByteWriter& out, const MotifPart& part)
		{
			out.writeU32(part.material);
			writeCount(out, part.triangles.vertices.size());
			writeCount(out, part.triangles.indices.size());
			for (const renderer::Vertex& vertex : part.triangles.vertices)
				writeVertex(out, vertex);
			for (const std::uint32_t index : part.triangles.indices)
				out.writeU32(index);
		}

		void writeMaterial(io::ByteWriter& out, const MotifMaterial& material)
		{
			out.writeName(material.name);
			out.writeFloat(material.baseColor.x);
			out.writeFloat(material.baseColor.y);
			out.writeFloat(material.baseColor.z);
			out.writeFloat(material.baseColor.w);
			writeVec3(out, material.emissive);
			out.writeFloat(material.metallic);
			out.writeFloat(material.roughness);
			out.writeU32(material.baseColorMap);
			out.writeU32(material.normalMap);
			out.writeU32(material.ormMap);
			out.writeU32(material.emissiveMap);
			out.writeFloat(material.alphaCutoff);
			out.writeU32((material.twoSided ? kTwoSided : 0) | (material.masked ? kMasked : 0));
		}

		void writeTexture(io::ByteWriter& out, const MotifTexture& texture)
		{
			out.writeName(texture.name);
			out.writeU64(texture.hash);
			out.writeU32(static_cast<std::uint32_t>(texture.format));
			out.writeU32(texture.width);
			out.writeU32(texture.height);
			writeCount(out, texture.levels.size());
			for (const std::vector<std::byte>& level : texture.levels)
				out.writeBytes(level);	// its size comes from the one of the texture
		}

		/// The bytes of a level of a compressed texture. On 64 bits: a damaged file can give any size.
		std::uint64_t levelSize(rhi::Format format, std::uint32_t width, std::uint32_t height, std::uint32_t level) noexcept
		{
			const std::uint64_t columns = (std::max(1u, width >> level) + kBlockSide - 1) / kBlockSide;
			const std::uint64_t rows = (std::max(1u, height >> level) + kBlockSide - 1) / kBlockSide;
			return columns * rows * rhi::blockSize(format);
		}

		/// About the size of the file: everything but the names and a few counts, which are small.
		std::size_t estimateSize(const MotifData& motif) noexcept
		{
			std::size_t size = kHeaderSize + motif.nodes.size() * kNodeSize;
			for (const MotifMesh& mesh : motif.meshes)
				for (const MotifPart& part : mesh.parts)
					size += part.triangles.vertices.size() * kVertexSize + part.triangles.indices.size() * kIndexSize;
			for (const MotifTexture& texture : motif.textures)
				for (const std::vector<std::byte>& level : texture.levels)
					size += level.size();
			return size;
		}

		/// Whether count elements of at least size bytes each can still be in the file. To check before
		/// making room for them: a damaged file could ask for more memory than the machine has.
		bool canHold(const io::ByteReader& reader, std::uint32_t count, std::size_t size) noexcept
		{
			return count <= reader.remaining() / size;
		}

		math::Vec3 readVec3(io::ByteReader& reader) noexcept
		{
			// One by one: the order in which the arguments of a call are computed is not fixed.
			const float x = reader.readFloat();
			const float y = reader.readFloat();
			const float z = reader.readFloat();
			return { x, y, z };
		}

		MotifNode readNode(io::ByteReader& reader)
		{
			MotifNode node;
			node.name = reader.readName();
			node.parent = reader.readU32();
			node.mesh = reader.readU32();
			node.position = readVec3(reader);
			node.rotation.x = reader.readFloat();
			node.rotation.y = reader.readFloat();
			node.rotation.z = reader.readFloat();
			node.rotation.w = reader.readFloat();
			node.scale = readVec3(reader);
			return node;
		}

		renderer::Vertex readVertex(io::ByteReader& reader) noexcept
		{
			renderer::Vertex vertex;
			vertex.position = readVec3(reader);
			vertex.normal = readVec3(reader);
			vertex.uv.x = reader.readFloat();
			vertex.uv.y = reader.readFloat();
			vertex.tangent.x = reader.readFloat();
			vertex.tangent.y = reader.readFloat();
			vertex.tangent.z = reader.readFloat();
			vertex.tangent.w = reader.readFloat();
			return vertex;
		}

		/// Reads the nodes into motif. Logs an error and returns false if one is wrong.
		bool readNodes(io::ByteReader& reader, std::uint32_t count, std::uint32_t meshCount, MotifData& motif, std::string_view sourceName)
		{
			if (!canHold(reader, count, kNameSize + kNodeSize)) {
				LATTICE_LOG_ERROR(Asset, "Motif file {} is too small for the {} nodes it announces", sourceName, count);
				return false;
			}
			motif.nodes.reserve(count);
			for (std::uint32_t i = 0; i < count; ++i) {
				MotifNode node = readNode(reader);
				if (reader.isPastEnd()) {
					LATTICE_LOG_ERROR(Asset, "Motif file {} ends in the middle of node {} of {}", sourceName, i, count);
					return false;
				}
				if (node.parent != kNoIndex && node.parent >= i) {
					LATTICE_LOG_ERROR(Asset, "Motif file {}: the parent of node {} ({}) is node {}, which is not before it",
						sourceName, i, node.name, node.parent);
					return false;
				}
				if (node.mesh != kNoIndex && node.mesh >= meshCount) {
					LATTICE_LOG_ERROR(Asset, "Motif file {}: node {} ({}) shows mesh {}, the file has {}",
						sourceName, i, node.name, node.mesh, meshCount);
					return false;
				}
				motif.nodes.push_back(std::move(node));
			}
			return true;
		}

		/// Reads the next part of mesh. Logs an error and returns false if it is wrong.
		bool readPart(io::ByteReader& reader, std::uint32_t materialCount, MotifMesh& mesh, std::string_view sourceName)
		{
			const std::size_t number = mesh.parts.size();
			const std::uint32_t material = reader.readU32();
			const std::uint32_t vertexCount = reader.readU32();
			const std::uint32_t indexCount = reader.readU32();
			// On 64 bits: two large counts would otherwise come back to a small size.
			const std::uint64_t size = std::uint64_t{ vertexCount } * kVertexSize + std::uint64_t{ indexCount } * kIndexSize;
			if (reader.isPastEnd() || size > reader.remaining()) {
				LATTICE_LOG_ERROR(Asset, "Motif file {} ends in the middle of part {} of mesh {}", sourceName, number, mesh.name);
				return false;
			}
			if (indexCount % 3 != 0) {
				LATTICE_LOG_ERROR(Asset, "Motif file {}: part {} of mesh {} has {} indices, which do not make whole triangles",
					sourceName, number, mesh.name, indexCount);
				return false;
			}

			if (material != kNoIndex && material >= materialCount) {
				LATTICE_LOG_ERROR(Asset, "Motif file {}: part {} of mesh {} has material {}, the file has {}",
					sourceName, number, mesh.name, material, materialCount);
				return false;
			}

			renderer::MeshData part;
			part.vertices.reserve(vertexCount);
			for (std::uint32_t i = 0; i < vertexCount; ++i)
				part.vertices.push_back(readVertex(reader));
			part.indices.reserve(indexCount);
			for (std::uint32_t i = 0; i < indexCount; ++i)
				part.indices.push_back(reader.readU32());

			const auto largest = std::max_element(part.indices.begin(), part.indices.end());
			if (largest != part.indices.end() && *largest >= vertexCount) {
				LATTICE_LOG_ERROR(Asset, "Motif file {}: part {} of mesh {} uses vertex {}, it has {}",
					sourceName, number, mesh.name, *largest, vertexCount);
				return false;
			}
			mesh.parts.push_back({ std::move(part), material });
			return true;
		}

		/// Reads the meshes into motif. Logs an error and returns false if one is wrong.
		bool readMeshes(io::ByteReader& reader, std::uint32_t count, std::uint32_t materialCount, MotifData& motif, std::string_view sourceName)
		{
			if (!canHold(reader, count, kNameSize + kMeshSize)) {
				LATTICE_LOG_ERROR(Asset, "Motif file {} is too small for the {} meshes it announces", sourceName, count);
				return false;
			}
			motif.meshes.reserve(count);
			for (std::uint32_t i = 0; i < count; ++i) {
				MotifMesh mesh;
				mesh.name = reader.readName();
				const std::uint32_t partCount = reader.readU32();
				if (reader.isPastEnd() || !canHold(reader, partCount, kPartSize)) {
					LATTICE_LOG_ERROR(Asset, "Motif file {} ends in the middle of mesh {} of {}", sourceName, i, count);
					return false;
				}
				mesh.parts.reserve(partCount);
				for (std::uint32_t part = 0; part < partCount; ++part)
					if (!readPart(reader, materialCount, mesh, sourceName))
						return false;
				motif.meshes.push_back(std::move(mesh));
			}
			return true;
		}

		/// Reads the materials into motif. Logs an error and returns false if one is wrong.
		bool readMaterials(io::ByteReader& reader, std::uint32_t count, std::uint32_t textureCount, MotifData& motif, std::string_view sourceName)
		{
			if (!canHold(reader, count, kNameSize + kMaterialSize)) {
				LATTICE_LOG_ERROR(Asset, "Motif file {} is too small for the {} materials it announces", sourceName, count);
				return false;
			}
			motif.materials.reserve(count);
			for (std::uint32_t i = 0; i < count; ++i) {
				MotifMaterial material;
				material.name = reader.readName();
				material.baseColor.x = reader.readFloat();
				material.baseColor.y = reader.readFloat();
				material.baseColor.z = reader.readFloat();
				material.baseColor.w = reader.readFloat();
				material.emissive = readVec3(reader);
				material.metallic = reader.readFloat();
				material.roughness = reader.readFloat();
				for (std::uint32_t* map : { &material.baseColorMap, &material.normalMap, &material.ormMap, &material.emissiveMap })
					*map = reader.readU32();
				material.alphaCutoff = reader.readFloat();
				const std::uint32_t flags = reader.readU32();
				material.twoSided = (flags & kTwoSided) != 0;
				material.masked = (flags & kMasked) != 0;
				if (reader.isPastEnd()) {
					LATTICE_LOG_ERROR(Asset, "Motif file {} ends in the middle of material {} of {}", sourceName, i, count);
					return false;
				}
				for (const std::uint32_t map : { material.baseColorMap, material.normalMap, material.ormMap, material.emissiveMap })
					if (map != kNoIndex && map >= textureCount) {
						LATTICE_LOG_ERROR(Asset, "Motif file {}: material {} ({}) uses texture {}, the file has {}",
							sourceName, i, material.name, map, textureCount);
						return false;
					}
				if ((flags & ~(kTwoSided | kMasked)) != 0) {
					LATTICE_LOG_ERROR(Asset, "Motif file {}: material {} ({}) has flags {}, some of which do not exist", sourceName, i, material.name, flags);
					return false;
				}
				motif.materials.push_back(std::move(material));
			}
			return true;
		}

		/// Reads the textures into motif. Logs an error and returns false if one is wrong.
		bool readTextures(io::ByteReader& reader, std::uint32_t count, MotifData& motif, std::string_view sourceName)
		{
			if (!canHold(reader, count, kNameSize + kTextureSize)) {
				LATTICE_LOG_ERROR(Asset, "Motif file {} is too small for the {} textures it announces", sourceName, count);
				return false;
			}
			motif.textures.reserve(count);
			for (std::uint32_t i = 0; i < count; ++i) {
				MotifTexture texture;
				texture.name = reader.readName();
				texture.hash = reader.readU64();
				const std::uint32_t format = reader.readU32();
				texture.width = reader.readU32();
				texture.height = reader.readU32();
				const std::uint32_t levelCount = reader.readU32();
				if (reader.isPastEnd()) {
					LATTICE_LOG_ERROR(Asset, "Motif file {} ends in the middle of texture {} of {}", sourceName, i, count);
					return false;
				}
				for (const rhi::Format known : { rhi::Format::BC5Unorm, rhi::Format::BC7Unorm, rhi::Format::BC7UnormSrgb })
					if (format == static_cast<std::uint32_t>(known))
						texture.format = known;
				const auto isRight = [](std::uint32_t side) { return side != 0 && side <= rhi::kMaxTextureSize && side % kBlockSide == 0; };
				if (texture.format == rhi::Format::Unknown || !isRight(texture.width) || !isRight(texture.height)
						|| levelCount == 0 || levelCount > rhi::maxTextureLevels(texture.width, texture.height)) {
					LATTICE_LOG_ERROR(Asset, "Motif file {}: texture {} ({}) is of {} x {} pixels, {} levels and format {}, which the GPU would refuse",
						sourceName, i, texture.name, texture.width, texture.height, levelCount, format);
					return false;
				}
				for (std::uint32_t level = 0; level < levelCount; ++level) {
					const std::uint64_t size = levelSize(texture.format, texture.width, texture.height, level);
					if (size > reader.remaining()) {
						LATTICE_LOG_ERROR(Asset, "Motif file {} ends in the middle of texture {} of {}", sourceName, i, count);
						return false;
					}
					const std::span<const std::byte> blocks = reader.readBytes(static_cast<std::size_t>(size));
					texture.levels.emplace_back(blocks.begin(), blocks.end());
				}
				motif.textures.push_back(std::move(texture));
			}
			return true;
		}
	}

	std::vector<std::byte> encodeMotifFile(const MotifData& motif)
	{
		io::ByteWriter out;
		out.reserve(estimateSize(motif));

		// Header
		for (const char c : kMotifFileMagic)
			out.writeU8(static_cast<std::uint8_t>(c));
		out.writeU32(kMotifFileVersion);
		writeCount(out, motif.nodes.size());
		writeCount(out, motif.meshes.size());
		writeCount(out, motif.materials.size());
		writeCount(out, motif.textures.size());

		for (const MotifNode& node : motif.nodes)
			writeNode(out, node);

		for (const MotifMesh& mesh : motif.meshes) {
			out.writeName(mesh.name);
			writeCount(out, mesh.parts.size());
			for (const MotifPart& part : mesh.parts)
				writePart(out, part);
		}
		for (const MotifMaterial& material : motif.materials)
			writeMaterial(out, material);
		for (const MotifTexture& texture : motif.textures)
			writeTexture(out, texture);
		return out.take();
	}

	std::optional<MotifData> decodeMotifFile(std::span<const std::byte> bytes, std::string_view sourceName)
	{
		if (bytes.size() < kHeaderSize) {
			LATTICE_LOG_ERROR(Asset, "Motif file {} is {} bytes, too small for its {}-byte header", sourceName, bytes.size(), kHeaderSize);
			return std::nullopt;
		}
		io::ByteReader reader{ bytes };

		// Header
		for (const char c : kMotifFileMagic) {
			if (reader.readU8() != static_cast<std::uint8_t>(c)) {
				LATTICE_LOG_ERROR(Asset, "{} is not a motif file: its magic is not LTMO", sourceName);
				return std::nullopt;
			}
		}
		const std::uint32_t version = reader.readU32();
		if (version != kMotifFileVersion) {
			LATTICE_LOG_ERROR(Asset, "Motif file {} has version {}, the engine reads version {}: build the project again",
				sourceName, version, kMotifFileVersion);
			return std::nullopt;
		}
		const std::uint32_t nodeCount = reader.readU32();
		const std::uint32_t meshCount = reader.readU32();
		const std::uint32_t materialCount = reader.readU32();
		const std::uint32_t textureCount = reader.readU32();

		MotifData motif;
		if (!readNodes(reader, nodeCount, meshCount, motif, sourceName) || !readMeshes(reader, meshCount, materialCount, motif, sourceName)
				|| !readMaterials(reader, materialCount, textureCount, motif, sourceName) || !readTextures(reader, textureCount, motif, sourceName))
			return std::nullopt;

		if (reader.remaining() != 0) {
			LATTICE_LOG_ERROR(Asset, "Motif file {} has {} bytes after its end", sourceName, reader.remaining());
			return std::nullopt;
		}
		return motif;
	}
}

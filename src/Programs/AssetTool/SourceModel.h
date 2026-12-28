#pragma once

/// @file
/// A model as its file describes it, before it becomes a motif (ADR-0026, section 3). Each format has a
/// reader that fills a SourceModel; what comes after is written once, in ModelConverter.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Asset/MotifFile.h"
#include "Math/Matrix.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "Renderer/Mesh.h"

namespace lattice::assettool {
	/// The triangles of one material.
	struct SourcePart {
		renderer::MeshData triangles;
		// What the file gives. The converter computes the missing normals and tangents.
		bool hasNormals{ false };
		bool hasUvs{ false };
		bool hasTangents{ false };
		std::uint32_t material{ asset::kNoIndex };	///< in SourceModel::materials
	};

	struct SourceMesh {
		std::string name;
		std::vector<SourcePart> parts;
	};

	/// An image file, still compressed: PNG, JPEG...
	struct SourceImage {
		std::string name;
		std::vector<std::byte> file;
	};

	/// Each image multiplies the value of the same name; the maps are indices in SourceModel::images.
	struct SourceMaterial {
		std::string name;
		math::Vec4 baseColor{ 1.0f, 1.0f, 1.0f, 1.0f };	///< linear
		math::Vec3 emissive{ 0.0f, 0.0f, 0.0f };		///< in cd/m2
		float metallic{ 0.0f };
		float roughness{ 0.5f };
		std::uint32_t baseColorMap{ asset::kNoIndex };			///< a colour
		std::uint32_t emissiveMap{ asset::kNoIndex };			///< a colour
		std::uint32_t normalMap{ asset::kNoIndex };				///< its green goes up
		std::uint32_t metallicRoughnessMap{ asset::kNoIndex };	///< roughness in green, metallic in blue
		// FBX and OBJ files have one image for each: these two replace metallicRoughnessMap. In red.
		std::uint32_t roughnessMap{ asset::kNoIndex };
		std::uint32_t metallicMap{ asset::kNoIndex };
		/// Replaces the alpha of baseColorMap, which can be the same image: its alpha, or its red if it has none.
		std::uint32_t opacityMap{ asset::kNoIndex };
		std::uint32_t occlusionMap{ asset::kNoIndex };			///< in red; can be the same image as the one before
		float normalScale{ 1.0f };			///< how steep the relief of normalMap is
		float occlusionStrength{ 1.0f };	///< 0: occlusionMap does nothing, 1: all it says
		bool twoSided{ false };				///< its triangles are seen from behind too
		bool masked{ false };				///< there are holes where the alpha of the colour is below alphaCutoff
		float alphaCutoff{ 0.5f };
	};

	struct SourceNode {
		std::string name;
		std::uint32_t parent{ asset::kNoIndex };	///< always before this one
		std::uint32_t mesh{ asset::kNoIndex };
		math::Vec3 position{ 0.0f, 0.0f, 0.0f };
		math::Quat rotation{};
		math::Vec3 scale{ 1.0f, 1.0f, 1.0f };
		/// If the file gives a matrix: it replaces rotation and scale, and may hold what they cannot.
		std::optional<math::Mat3> linear;
	};

	/// In the conventions of glTF, which the other readers convert to: right-handed, y up, (0, 0) of an image
	/// at its top left, triangles counter-clockwise, and cross(normal, tangent) * w towards the top of the
	/// image. The unit is the metre, or the one of the file if it does not say which one it is.
	struct SourceModel {
		std::vector<SourceNode> nodes;
		std::vector<SourceMesh> meshes;
		std::vector<SourceMaterial> materials;
		std::vector<SourceImage> images;
	};

	/// What there is to say about a model. Without the name of the file, which main() adds.
	struct Report {
		std::vector<std::string> warnings;	///< what is ignored: the build goes on
		std::string error;					///< why it stopped; empty if it did not
	};
}

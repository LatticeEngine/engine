#pragma once

/// @file
/// A model as its file describes it, before it becomes a motif (ADR-0026, section 3). Each format has a
/// reader that fills a SourceModel; what comes after is written once, in ModelConverter.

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
	};

	struct SourceMesh {
		std::string name;
		std::vector<SourcePart> parts;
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
	/// image. The unit is the one of the file.
	struct SourceModel {
		std::vector<SourceNode> nodes;
		std::vector<SourceMesh> meshes;
	};

	/// What there is to say about a model. Without the name of the file, which main() adds.
	struct Report {
		std::vector<std::string> warnings;	///< what is ignored: the build goes on
		std::string error;					///< why it stopped; empty if it did not
	};
}

#pragma once

/// @file
/// Materials: a surface shader with the values, textures and samplers it reads, set by name (ADR-0021,
/// section 6).

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "Math/Vector.h"
#include "RHI/Handle.h"
#include "RHI/Pipeline.h"
#include "RHI/Shader.h"

namespace lattice::rhi {
	class CommandList;
	class Device;
}

namespace lattice::renderer {
	struct Surface;

	/// Everything needed to create a material.
	struct MaterialDesc {
		std::string_view surface{ "Standard" };	///< "Crate" for Crate.surface.hlsl, compiled by lattice_add_surfaces
		std::string_view name;					///< shown in the log; optional
		/// Draws the triangles from both sides: for what has no thickness, such as a leaf or a flag. From
		/// behind, the normal is turned over. Otherwise, only their front is drawn, which is faster.
		bool twoSided{ false };
		/// Cuts holes where the alpha of the surface is below Material::setAlphaCutoff: for leaves or a fence. On the
		/// screen and in the shadows. Slower than without: only for what has holes.
		bool masked{ false };
	};

	/// A value of a material, with the name that it has in the HLSL.
	struct NamedValue {
		std::string name;
		std::variant<float, math::Vec2, math::Vec3, math::Vec4> value;
	};

	/// The look of a surface. Made by Renderer::createMaterial, which owns it; many objects can share it.
	///
	/// The names are those of the HLSL. A name the surface does not have, or a value of another type,
	/// logs an error in category Renderer with the names that exist, and changes nothing. The compiler
	/// removes a texture the shader never uses, or a whole cbuffer: their names then no longer exist.
	///
	/// What only the alpha of a surface reads exists for its masked materials alone (MaterialDesc::masked).
	///
	/// A change is seen at the next frame drawn, on every object that uses the material. A change of a masked one also
	/// draws the shadows of these objects again: one at each frame has a cost.
	class Material {
	public:
		/// For the Renderer: every value is 0, every texture and sampler the default one of surface,
		/// which must outlive the material.
		Material(const Surface& surface, std::string name, bool twoSided = false);

		/// Its own name, given by MaterialDesc::name.
		[[nodiscard]] const std::string& name() const noexcept { return _name; }
		/// The name of its surface.
		[[nodiscard]] const std::string& surfaceName() const noexcept;
		/// MaterialDesc::twoSided: it cannot change.
		[[nodiscard]] bool isTwoSided() const noexcept { return _twoSided; }
		/// MaterialDesc::masked: it cannot change.
		[[nodiscard]] bool isMasked() const noexcept;

		/// @name Values, textures and samplers
		/// @{

		/// Sets a member of the cbuffer Material: a float, here.
		void set(std::string_view name, float value);
		/// @overload
		void set(std::string_view name, const math::Vec2& value);
		/// @overload
		void set(std::string_view name, const math::Vec3& value);
		/// @overload
		void set(std::string_view name, const math::Vec4& value);

		/// Sets a Texture2D. The material does not own it: destroy it after the material, or give
		/// another one first. A null handle puts back the default one, a white pixel.
		void setTexture(std::string_view name, rhi::TextureHandle texture);
		/// Sets a SamplerState. A null handle puts back the default one: linear, repeated, with an
		/// anisotropy of 8.
		void setSampler(std::string_view name, rhi::SamplerHandle sampler);

		/// The values of its surface and what they are now, in the order of the HLSL, for an editor. Without the ones that set() cannot change.
		[[nodiscard]] std::vector<NamedValue> namedValues() const;
		/// The names that setTexture() accepts.
		[[nodiscard]] std::vector<std::string> textureNames() const;

		/// The alpha below which there is a hole, 0.5 by default. Does nothing if the material is not masked.
		void setAlphaCutoff(float cutoff) noexcept;
		[[nodiscard]] float alphaCutoff() const noexcept { return _alphaCutoff; }

		/// @}

		/// @name Drawing
		/// @{

		/// The side of the triangles that is not drawn. isMirrored is for an object with a negative scale, whose
		/// triangles are turned over.
		[[nodiscard]] rhi::CullMode cullMode(bool isMirrored = false) const noexcept;
		/// The pipeline of its surface that hides this side, shared by its materials.
		[[nodiscard]] rhi::PipelineHandle pipeline(bool isMirrored = false) const noexcept;
		/// The one that draws its depth and its motion, with its holes. Null if it is not masked.
		[[nodiscard]] rhi::PipelineHandle motionPipeline(bool isMirrored = false) const noexcept;
		/// The one that draws it into the shadow maps, with its holes. Null if it is not masked.
		[[nodiscard]] rhi::PipelineHandle shadowPipeline() const noexcept;
		/// Another number after each change.
		[[nodiscard]] std::uint64_t version() const noexcept { return _version; }
		/// Sets the values, the textures and the samplers for the following draws of commandList, whose
		/// pipeline must be one of those above. The values are copied: they can change right after.
		void bind(rhi::CommandList& commandList) const;
		/// The same, with mipBias added to the one of its samplers: for a scene drawn smaller than the window
		/// (ADR-0023, section 7). Other samplers of device are used; the ones of the material do not change.
		void bind(rhi::CommandList& commandList, rhi::Device& device, float mipBias) const;
		/// The bytes of the cbuffer Material, as the shader reads them.
		[[nodiscard]] std::span<const std::byte> values() const noexcept { return _values; }

		/// @}

	private:
		// Copies a value of this type to its place, or logs why not.
		void write(std::string_view name, rhi::ShaderValueType type, const void* value);

		const Surface* _surface;
		std::string _name;
		bool _twoSided;
		float _alphaCutoff{ 0.5f };
		std::uint64_t _version{ 0 };
		std::vector<std::byte> _values;
		std::vector<rhi::TextureHandle> _textures;	// one per Surface::textures, never null
		std::vector<rhi::SamplerHandle> _samplers;	// one per Surface::samplers, never null
	};

	struct MaterialTag;	///< tag of MaterialHandle

	/// A reference to a material of the Renderer: a slot and a generation, like MeshHandle.
	using MaterialHandle = rhi::Handle<MaterialTag>;
}

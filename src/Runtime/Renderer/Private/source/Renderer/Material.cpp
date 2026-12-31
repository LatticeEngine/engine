#include "Renderer/Material.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <utility>

#include "Logging/Logger.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Sampler.h"
#include "Renderer/Surface.h"
#include "Renderer/SurfaceConstants.h"

namespace lattice::renderer {
	namespace {
		// Copied as bytes into the cbuffer.
		static_assert(sizeof(math::Vec2) == 8 && sizeof(math::Vec3) == 12 && sizeof(math::Vec4) == 16);

		std::string_view typeName(rhi::ShaderValueType type)
		{
			switch (type) {
			case rhi::ShaderValueType::Other:  return "other";
			case rhi::ShaderValueType::Float:  return "float";
			case rhi::ShaderValueType::Float2: return "float2";
			case rhi::ShaderValueType::Float3: return "float3";
			case rhi::ShaderValueType::Float4: return "float4";
			}
			return "unknown";
		}

		/// "baseColor (float4), roughness (float)", for the messages.
		std::string list(const std::vector<rhi::ShaderMember>& values)
		{
			std::string text;
			for (const rhi::ShaderMember& value : values) {
				if (!text.empty())
					text += ", ";
				text += value.name;
				text += " (";
				text += typeName(value.type);
				text += ')';
			}
			return text.empty() ? "none" : text;
		}

		/// "baseColorMap, normalMap", for the messages.
		std::string list(const std::vector<SurfaceResource>& resources)
		{
			std::string text;
			for (const SurfaceResource& resource : resources) {
				if (!text.empty())
					text += ", ";
				text += resource.name;
			}
			return text.empty() ? "none" : text;
		}

		/// The place of the element called name; the size of the list if there is none.
		template<typename T>
		std::size_t find(const std::vector<T>& elements, std::string_view name)
		{
			const auto it = std::find_if(elements.begin(), elements.end(), [&](const T& element) { return element.name == name; });
			return static_cast<std::size_t>(it - elements.begin());
		}
	}

	Material::Material(const Surface& surface, std::string name, bool twoSided)
		: _surface(&surface)
		, _name(std::move(name))
		, _twoSided(twoSided)
		, _values(surface.valuesSize)
		, _textures(surface.textures.size(), surface.defaultTexture)
		, _samplers(surface.samplers.size(), surface.defaultSampler)
	{
	}

	const std::string& Material::surfaceName() const noexcept
	{
		return _surface->name;
	}

	bool Material::isMasked() const noexcept
	{
		return _surface->isMasked;
	}

	void Material::set(std::string_view name, float value)
	{
		write(name, rhi::ShaderValueType::Float, &value);
	}

	void Material::set(std::string_view name, const math::Vec2& value)
	{
		write(name, rhi::ShaderValueType::Float2, &value);
	}

	void Material::set(std::string_view name, const math::Vec3& value)
	{
		write(name, rhi::ShaderValueType::Float3, &value);
	}

	void Material::set(std::string_view name, const math::Vec4& value)
	{
		write(name, rhi::ShaderValueType::Float4, &value);
	}

	void Material::write(std::string_view name, rhi::ShaderValueType type, const void* value)
	{
		const std::size_t index = find(_surface->values, name);
		if (index == _surface->values.size()) {
			LATTICE_LOG_ERROR(Renderer, "Material \"{}\": the surface {} has no value {}. Its values: {}",
				_name, _surface->name, name, list(_surface->values));
			return;
		}
		const rhi::ShaderMember& member = _surface->values[index];
		if (member.type != type) {
			LATTICE_LOG_ERROR(Renderer, "Material \"{}\": the value {} of the surface {} is a {}, not a {}. Its values: {}",
				_name, name, _surface->name, typeName(member.type), typeName(type), list(_surface->values));
			return;
		}
		// Inside the buffer: decodeShaderFile checked it.
		std::byte* place = _values.data() + member.offset;
		if (std::memcmp(place, value, rhi::valueSize(type)) == 0)
			return;
		std::memcpy(place, value, rhi::valueSize(type));
		++_version;
	}

	std::vector<NamedValue> Material::namedValues() const
	{
		std::vector<NamedValue> result;
		for (const rhi::ShaderMember& member : _surface->values)
		{
			const auto add = [&]<typename T>(T value) {
				std::memcpy(&value, _values.data() + member.offset, sizeof(T));
				result.push_back({ member.name, value });
			};
			switch (member.type) {
			case rhi::ShaderValueType::Other: break;
			case rhi::ShaderValueType::Float: add(0.0f); break;
			case rhi::ShaderValueType::Float2: add(math::Vec2()); break;
			case rhi::ShaderValueType::Float3: add(math::Vec3()); break;
			case rhi::ShaderValueType::Float4: add(math::Vec4()); break;
			}
		}
		return result;
	}

	std::vector<std::string> Material::textureNames() const
	{
		std::vector<std::string> names;
		for (const SurfaceResource& texture : _surface->textures)
			names.push_back(texture.name);
		return names;
	}

	void Material::setTexture(std::string_view name, rhi::TextureHandle texture)
	{
		const std::size_t index = find(_surface->textures, name);
		if (index == _surface->textures.size()) {
			LATTICE_LOG_ERROR(Renderer, "Material \"{}\": the surface {} has no texture {}. Its textures: {}",
				_name, _surface->name, name, list(_surface->textures));
			return;
		}
		const rhi::TextureHandle used = texture.isNull() ? _surface->defaultTexture : texture;
		if (_textures[index] == used)
			return;
		_textures[index] = used;
		++_version;
	}

	void Material::setSampler(std::string_view name, rhi::SamplerHandle sampler)
	{
		const std::size_t index = find(_surface->samplers, name);
		if (index == _surface->samplers.size()) {
			LATTICE_LOG_ERROR(Renderer, "Material \"{}\": the surface {} has no sampler {}. Its samplers: {}",
				_name, _surface->name, name, list(_surface->samplers));
			return;
		}
		const rhi::SamplerHandle used = sampler.isNull() ? _surface->defaultSampler : sampler;
		if (_samplers[index] == used)
			return;
		_samplers[index] = used;
		++_version;
	}

	void Material::setAlphaCutoff(float cutoff) noexcept
	{
		if (_alphaCutoff == cutoff)
			return;
		_alphaCutoff = cutoff;
		++_version;
	}

	rhi::CullMode Material::cullMode(bool isMirrored) const noexcept
	{
		if (_twoSided)
			return rhi::CullMode::None;
		return isMirrored ? rhi::CullMode::Front : rhi::CullMode::Back;
	}

	rhi::PipelineHandle Material::pipeline(bool isMirrored) const noexcept
	{
		return _surface->pipelines[static_cast<std::size_t>(cullMode(isMirrored))];
	}

	rhi::PipelineHandle Material::motionPipeline(bool isMirrored) const noexcept
	{
		return _surface->motionPipelines[static_cast<std::size_t>(cullMode(isMirrored))];
	}

	rhi::PipelineHandle Material::shadowPipeline() const noexcept
	{
		return _surface->shadowPipeline;
	}

	void Material::bind(rhi::CommandList& commandList) const
	{
		if (!_values.empty())
			commandList.setConstants(kMaterialSlot, _values.data(), static_cast<std::uint32_t>(_values.size()));
		for (std::size_t i = 0; i < _textures.size(); ++i)
			commandList.setTexture(_surface->textures[i].slot, _textures[i]);
		for (std::size_t i = 0; i < _samplers.size(); ++i)
			commandList.setSampler(_surface->samplers[i].slot, _samplers[i]);
	}

	void Material::bind(rhi::CommandList& commandList, rhi::Device& device, float mipBias) const
	{
		bind(commandList);
		if (mipBias == 0.0f)
			return;
		for (std::size_t i = 0; i < _samplers.size(); ++i) {
			const rhi::SamplerDesc* own = device.samplerDesc(_samplers[i]);
			if (own == nullptr)
				continue;
			// A copy: createSampler can move the original.
			rhi::SamplerDesc desc = *own;
			desc.mipBias = std::clamp(desc.mipBias + mipBias, -rhi::kMaxMipBias, rhi::kMaxMipBias);
			commandList.setSampler(_surface->samplers[i].slot, device.createSampler(desc));	// created once
		}
	}
}

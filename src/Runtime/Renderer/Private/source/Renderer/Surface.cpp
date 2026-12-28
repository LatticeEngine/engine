#include "Renderer/Surface.h"

#include <algorithm>

#include "Renderer/SurfaceConstants.h"

namespace lattice::renderer {
	namespace {
		void addOnce(std::vector<SurfaceResource>& resources, const rhi::ShaderBinding& binding)
		{
			if (std::none_of(resources.begin(), resources.end(), [&](const SurfaceResource& known) { return known.slot == binding.slot; }))
				resources.push_back({ binding.name, binding.slot });
		}
	}

	void readBindings(Surface& surface, const std::vector<rhi::ShaderBinding>& bindings)
	{
		for (const rhi::ShaderBinding& binding : bindings) {
			switch (binding.kind) {
			case rhi::ShaderBindingKind::ConstantBuffer:
				if (binding.slot == kMaterialSlot) {
					surface.valuesSize = binding.size;
					surface.values = binding.members;
				}
				break;
			case rhi::ShaderBindingKind::Texture:
				if (binding.slot < kSurfaceTextureSlots)
					addOnce(surface.textures, binding);
				break;
			case rhi::ShaderBindingKind::Sampler:
				if (binding.slot < kSurfaceSamplerSlots)
					addOnce(surface.samplers, binding);
				break;
			}
		}
	}
}

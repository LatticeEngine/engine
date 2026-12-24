#include "Renderer/Surface.h"

#include "Renderer/SurfaceConstants.h"

namespace lattice::renderer {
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
					surface.textures.push_back({ binding.name, binding.slot });
				break;
			case rhi::ShaderBindingKind::Sampler:
				if (binding.slot < kSurfaceSamplerSlots)
					surface.samplers.push_back({ binding.name, binding.slot });
				break;
			}
		}
	}
}

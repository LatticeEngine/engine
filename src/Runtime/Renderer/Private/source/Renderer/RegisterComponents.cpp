#include "Renderer/RegisterComponents.h"

#include "Renderer/Camera.h"
#include "Renderer/Light.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/Sky.h"
#include "Scene/ComponentTypes.h"

namespace lattice::renderer {
	void registerComponents(scene::ComponentTypes& types)
	{
		types.add<Light>("Light");
		types.add<Camera>("Camera");
		types.add<Sky>("Sky");
		types.add<MeshComponent>("MeshComponent");
	}
}

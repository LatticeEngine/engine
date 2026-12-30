#include "LiveComponent.h"

#include <utility>

#include "Logging/Logger.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Node.h"

namespace sandbox {
	LiveComponent::LiveComponent(std::filesystem::path file, std::filesystem::path copyFolder, lattice::scene::Scene& scene,
		lattice::scene::NodeHandle node, std::string type)
		: _library(std::move(file), std::move(copyFolder)), _scene(&scene), _node(node), _type(std::move(type))
	{
	}

	LiveComponent::~LiveComponent()
	{
		remove();	// then _library closes the DLL
	}

	bool LiveComponent::update()
	{
		if (!_library.hasChanged())
			return false;

		remove();		// before load(), which closes the old DLL
		if (!_library.load())
			return false;

		lattice::scene::Node* node = _scene->get(_node);
		const lattice::scene::ComponentType* type = _library.types().find(_type);
		if (node == nullptr || type == nullptr)
		{
			LATTICE_LOG_WARN(Core, "LiveComponent: no node, or no component named {} in the game", _type);
			return false;
		}
		_component = &type->addTo(*node);
		return true;
	}

	void LiveComponent::remove()
	{
		if (_component == nullptr)
			return;

		lattice::scene::Node* node = _scene->get(_node);
		if (node != nullptr)		// otherwise the component went with it
		{
			node->removeComponent(*_component);
			_scene->flushDestroyed();		// now: its code is about to go
		}
		_component = nullptr;
	}
}

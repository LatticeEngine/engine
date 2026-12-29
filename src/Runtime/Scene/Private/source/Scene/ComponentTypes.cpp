#include "Scene/ComponentTypes.h"

#include <typeinfo>

#include "Scene/Fields.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

namespace lattice::scene {
	const ComponentType* ComponentTypes::find(std::string_view name) const noexcept
	{
		for (const ComponentType& type : _types)
			if (type.name == name)
				return &type;
		return nullptr;
	}

	const ComponentType* ComponentTypes::find(const Component& component) const noexcept
	{
		for (const ComponentType& type : _types)
			if (type.type == typeid(component))
				return &type;
		return nullptr;
	}

	void registerComponents(ComponentTypes& types)
	{
		types.add<Transform>("Transform");
	}

	std::string summary(const ComponentType& type)
	{
		Scene scene;	// only to have a component to ask
		Node& node = scene.createNode("sample");
		Component& component = type.addTo(node);

		Fields fields;
		component.describe(fields);

		std::string text = type.name;
		std::string separator = ": ";
		for (const Field& field : fields.all())
		{
			text += separator;
			text += field.name();
			separator = ", ";
		}
		return text;
	}
}

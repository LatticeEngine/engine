#pragma once

/// @file
/// The component types known by name: what a scene file and the editor can create (ADR-0029, section 3).

#include <string>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <utility>
#include <vector>

#include "LatticeAssert.h"
#include "Scene/Component.h"
#include "Scene/Node.h"

namespace lattice::scene {
	/// One type of component, and how to make one without knowing its class.
	struct ComponentType {
		/// Its name in the editor and in the files.
		std::string name;
		/// Its class.
		std::type_index type;
		/// Adds a new one to a node, as Node::addComponent.
		Component& (*addTo)(Node& node);
	};

	/// The list of the types. A module or a game gives it its own, one line for each:
	///
	/// ```cpp
	/// types.add<Light>("Light");
	/// ...
	/// const ComponentType* type = types.find("Light");	// a name read from a file
	/// if (type != nullptr)
	/// 	type->addTo(node);
	/// ```
	class ComponentTypes {
	public:
		/// Makes T known under this name. T must have a constructor without argument.
		/// @pre The name is not already in the list.
		template<typename T>
		void add(std::string name)
		{
			static_assert(std::is_base_of_v<Component, T>, "ComponentTypes::add: T must derive from lattice::scene::Component");
			static_assert(std::is_default_constructible_v<T>, "ComponentTypes::add: T needs a constructor without argument");
			LATTICE_ASSERT(find(name) == nullptr, Core, "ComponentTypes::add: this name is already taken");
			_types.push_back({ std::move(name), typeid(T), &addNew<T> });
		}

		/// The type with this name, or nullptr: the name can come from a file. Valid until the next add.
		[[nodiscard]] const ComponentType* find(std::string_view name) const noexcept;
		/// The type of this component, or nullptr if it is not in the list. Valid until the next add.
		[[nodiscard]] const ComponentType* find(const Component& component) const noexcept;
		/// All of them, in the order they were added.
		[[nodiscard]] const std::vector<ComponentType>& all() const noexcept { return _types; }

	private:
		// Adds a T to the node: what ComponentType::addTo points to.
		template<typename T>
		static Component& addNew(Node& node)
		{
			return node.addComponent<T>();
		}

		std::vector<ComponentType> _types;
	};

	/// Adds the components of this module: Transform.
	void registerComponents(ComponentTypes& types);

	/// Its name and the ones of its fields, for the log: `Transform: position, rotation, scale, interpolated`, or its name alone if
	/// it has no field. Makes one in a scene of its own, to ask it.
	[[nodiscard]] std::string summary(const ComponentType& type);
}

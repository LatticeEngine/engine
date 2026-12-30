#pragma once

/// @file
/// LiveComponent: a component whose code changes while the program runs (ADR-0029, section 9).

#include <filesystem>
#include <string>

#include "Engine/GameLibrary.h"
#include "Scene/Component.h"
#include "Scene/NodeHandle.h"
#include "Scene/Scene.h"

namespace sandbox {
	/// One component of a game, kept on a node: taken off before the DLL is closed, and a new one put back after.
	///
	/// The new one starts again from the beginning: nothing of the old one is kept.
	class LiveComponent {
	public:
		/// Loads nothing yet: the first update() does.
		/// @param file, copyFolder as for GameLibrary.
		/// @param scene must outlive this object.
		/// @param node the one that receives the component.
		/// @param type the name that the game gives to the component.
		LiveComponent(std::filesystem::path file, std::filesystem::path copyFolder, lattice::scene::Scene& scene,
			lattice::scene::NodeHandle node, std::string type);
		/// Takes the component off the node, then closes the DLL.
		~LiveComponent();

		LiveComponent(const LiveComponent&) = delete;
		LiveComponent& operator=(const LiveComponent&) = delete;

		/// Loads the game again if its file has changed. Once per frame, never from a component: it destroys one.
		/// @return true if a new component was put on the node. false if nothing has changed, or if there is no component any more:
		/// the game cannot be loaded or does not have this type, which the log says, or the node was destroyed.
		bool update();

	private:
		// Destroys the component at once, if there is one: none may be left when the DLL is closed.
		void remove();

		lattice::engine::GameLibrary _library;
		lattice::scene::Scene* _scene;
		lattice::scene::NodeHandle _node;
		std::string _type;
		lattice::scene::Component* _component = nullptr;	// belongs to the node, and goes with it
	};
}

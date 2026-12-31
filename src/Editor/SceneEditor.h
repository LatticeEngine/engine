#pragma once

/// @file
/// SceneEditor: every change of the scene being edited, each one of which can be undone (ADR-0029, section 8).

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Asset/SceneFile.h"
#include "Math/Vector.h"
#include "Scene/Fields.h"

namespace lattice::scene {
	class Component;
	class ComponentTypes;
	class Node;
	class Scene;
}

namespace lattice::editor {
	/// Changes a scene, and remembers how to go back. The panels change nothing by themselves: they ask it.
	///
	/// A node is designated by its Node::id(), which stays the same when it is destroyed then made again by undo(). An id that designates
	/// nothing any more is ignored.
	///
	/// It is never called while the scene runs its components: between two frames, or in an event.
	class SceneEditor {
	public:
		/// @param scene must outlive it, as types.
		SceneEditor(scene::Scene& scene, const scene::ComponentTypes& types) noexcept : _scene(scene), _types(types) {}

		[[nodiscard]] scene::Scene& scene() noexcept { return _scene; }
		[[nodiscard]] const scene::ComponentTypes& types() const noexcept { return _types; }

		/// @name What is selected
		/// @{

		/// 0 if there is none. Selecting is not a change: it cannot be undone.
		[[nodiscard]] std::uint64_t selected() const noexcept { return _selected; }
		/// Null if there is none.
		[[nodiscard]] scene::Node* selectedNode() noexcept;
		void select(std::uint64_t id) noexcept { _selected = id; }

		/// @}

		/// @name Nodes
		/// @{

		/// Adds a node with a Transform, the last child of parent, and selects it.
		/// @param parent 0 for the top of the scene.
		/// @param position in the space of its parent.
		/// @param components in place of a Transform alone, as in a file. position is then given to its Transform.
		/// @return Its id.
		std::uint64_t createNode(std::string name, std::uint64_t parent, const math::Vec3& position = {}, std::vector<asset::ComponentData> components = {});
		/// Adds nodes that were captured, with new ids, below parent, and selects the first one.
		/// @param what the name of the change: "Paste".
		void addNodes(asset::SceneData nodes, std::uint64_t parent, std::string what);
		/// With all those below it.
		void remove(std::uint64_t id);
		/// Beside it, with all those below it. Selects the copy.
		void duplicate(std::uint64_t id);
		void rename(std::uint64_t id, std::string name);
		void setActive(std::uint64_t id, bool isActive);
		/// Moves it below another one. It stays where it is in the world.
		/// @param parent 0 for the top of the scene. Nothing happens if it is id, or below it.
		/// @param index its place among the children of parent, once it is there.
		void move(std::uint64_t id, std::uint64_t parent, std::size_t index);

		/// @}

		/// @name Components
		/// A component is designated by its place on its node, from 0: see componentsOf().
		/// @{

		/// The ones of a node, in the order of their places.
		[[nodiscard]] static std::vector<scene::Component*> componentsOf(scene::Node& node);
		/// Adds a component, with its default values.
		/// @param type its name in types().
		void addComponent(std::uint64_t id, std::string_view type);
		/// Nothing happens, and the log says why, if another component of the node requires it.
		void removeComponent(std::uint64_t id, std::size_t component);
		/// Gives a value to a field.
		/// @param isDone false while the user still changes it, as with a slider: all the values until the next true are one change.
		/// @return false if the component refuses the value.
		bool setField(std::uint64_t id, std::size_t component, std::string_view field, const scene::FieldValue& value, bool isDone = true);

		/// @}

		/// @name Undo
		/// @{

		void undo();
		void redo();
		[[nodiscard]] bool canUndo() const noexcept { return _done > 0; }
		[[nodiscard]] bool canRedo() const noexcept { return _done < _commands.size(); }
		/// What undo() would undo: "Move Lamp". Empty if there is nothing.
		[[nodiscard]] std::string_view undoName() const noexcept;
		[[nodiscard]] std::string_view redoName() const noexcept;
		/// Whether the scene is not the one that markSaved() saw.
		[[nodiscard]] bool isModified() const noexcept;
		/// Keeps a change of something else than the scene, already made: a material. undo() goes back through it like the others, but the scene
		/// is not modified.
		void addChange(std::string name, std::function<void()> undo, std::function<void()> redo);
		void markSaved() noexcept;
		/// Forgets the changes and the selection: the scene is another one.
		void reset() noexcept;
		/// The scene is not the one of its file any more, whatever undo() does: it was found again after a crash.
		void markModified() noexcept { _saved = kNever; }

		/// @}

		/// @name When something else changes the scene
		/// @{

		/// The nodes were made again, with the same ids, or some were added or removed by the game: the panels must read them again. What can
		/// be undone stays.
		void sceneReplaced();
		/// From now on, the changes are only a trial: the scene runs.
		void beginTrial();
		/// Forgets the changes made since beginTrial(), and finds what could be undone before it. The scene must already be the one of
		/// that time.
		void endTrial();

		/// @}

		/// Another number each time that nodes or components are added, removed, renamed or moved: the panels show something else.
		/// The value of a field does not change it.
		[[nodiscard]] std::uint64_t version() const noexcept { return _version; }

	private:
		// Holds ids and bytes, never pointers: the nodes can be destroyed and made again in between.
		struct Command {
			std::string name;
			std::string key;	// the next one with the same key joins it, if it is open; empty: never
			bool isOpen;
			std::function<void()> undo;
			std::function<void()> redo;
			bool isScene{ true };	// false: addChange()
		};

		// Runs redo, then keeps the command. What was undone is forgotten.
		void run(std::string name, std::function<void()> undo, std::function<void()> redo);
		void keep(Command command);
		// 0 gives the root. Null if there is none.
		scene::Node* find(std::uint64_t id) noexcept;
		static std::string nameOf(scene::Node* node);
		// Makes the nodes, below the parent and at the place they had.
		void build(const asset::SceneData& nodes, std::uint64_t parent, std::size_t index);
		void destroy(std::uint64_t id);
		// Below another parent, without a change of its local values.
		void place(std::uint64_t id, std::uint64_t parent, std::size_t index, const std::vector<asset::FieldData>& transform);
		void replace(std::uint64_t id, const std::vector<asset::ComponentData>& components);
		bool write(std::uint64_t id, std::size_t component, const std::string& field, const scene::FieldValue& value);

		scene::Scene& _scene;
		const scene::ComponentTypes& _types;
		std::uint64_t _selected{ 0 };
		std::uint64_t _version{ 1 };
		std::vector<Command> _commands;
		std::size_t _done{ 0 };	// how many of them are done: the others were undone
		// What beginTrial() keeps.
		struct Memory {
			std::uint64_t selected;
			std::vector<Command> commands;
			std::size_t done;
			std::size_t saved;
		};
		std::optional<Memory> _memory;
		std::size_t _saved{ 0 };	// the value of _done when the scene was saved; kNever if undo cannot go back there

		static constexpr std::size_t kNever = static_cast<std::size_t>(-1);
	};
}

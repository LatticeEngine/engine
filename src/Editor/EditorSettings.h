#pragma once

/// @file
/// EditorSettings: what the editor keeps from one run to the next, on this computer (ADR-0029, section 9).

#include <filesystem>
#include <optional>
#include <utility>

#include "Asset/SceneFile.h"

namespace lattice::editor {
	/// The files of the editor in a folder of the user, never in a project: a project could otherwise say that it is trusted.
	class EditorSettings {
	public:
		/// @param folder made when it is needed. Empty: nothing is kept.
		explicit EditorSettings(std::filesystem::path folder) : _folder(std::move(folder)) {}

		/// Whether the user accepted to run the code of a project.
		[[nodiscard]] bool isTrusted(const std::filesystem::path& project) const;
		void trust(const std::filesystem::path& project);

		/// A scene that was kept in case the program stops, and the file that it comes from, empty for a new one.
		struct Recovery {
			asset::SceneData scene;
			std::filesystem::path file;
		};
		/// Keeps a scene, in place of the last one. Before the code of a game runs: it can take the editor with it.
		void keepScene(const asset::SceneData& scene, const std::filesystem::path& file) const;
		/// The code of the game did no harm.
		void forgetScene() const;
		/// What the last run had to keep, and never forgot: it stopped too early.
		[[nodiscard]] std::optional<Recovery> keptScene() const;

	private:
		std::filesystem::path _folder;
	};
}

#include <cstddef>
#include <filesystem>
#include <memory>
#include <span>
#include <utility>

#include "EditorApp.h"
#include "Logging/LogHistory.h"
#include "Logging/Logger.h"
#include "Logging/Sink/HistorySink.h"
#include "RHI/Backend.h"

// The editor of Lattice (ADR-0029).
//
//     lattice_editor [-d3d12 | -vulkan] [file.lattice | file.lscene]
//
// Without a file, it opens the project of the sandbox. CMake gives the LATTICE_EDITOR_... names.
int main(int argc, char** argv)
{
	// Before anything else: the Console has every message.
	const auto history = std::make_shared<lattice::logging::LogHistory>();
	lattice::Logger::getInstance().addSink(std::make_unique<lattice::logging::HistorySink>(history));

	lattice::engine::ApplicationDesc desc;
	desc.logName = "lattice_editor";
	desc.window.title = "Lattice Editor";
	desc.window.width = 1600;
	desc.window.height = 900;
	if (const auto backend = lattice::rhi::parseBackend(std::span<const char* const>(argv, static_cast<std::size_t>(argc))))
		desc.backend = *backend;

	std::filesystem::path file = LATTICE_EDITOR_PROJECT;
	for (int i = 1; i < argc; ++i)
		if (argv[i][0] != '-')
			file = argv[i];

	const lattice::editor::BuildTools tools{ .cmake = LATTICE_EDITOR_CMAKE, .folder = LATTICE_EDITOR_BUILD_FOLDER, .configuration = LATTICE_EDITOR_CONFIGURATION,
		.options = { LATTICE_EDITOR_BUILD_OPTIONS } };
	lattice::editor::EditorApp app(desc, std::move(file), history, tools);
	return app.run();
}

/// @file
/// lattice_asset_tool (ADR-0026, section 2): reads a model made by an artist and writes the .lmotif file
/// that the engine loads.
///
///     lattice_asset_tool --input <file.gltf|file.glb|file.fbx|file.obj> --output <file.lmotif>
///                        [--depfile <file.d>] [--scale <metres in one unit of the file>]
///                        [--flip-green]
///
/// --depfile receives the list of the files it read, in the format of make: the build then runs the tool
/// again when one of them changes.
///
/// --scale is for a file in other units than its format says: an OBJ file is taken in metres, an FBX file in the
/// unit it gives.
///
/// --flip-green is for a model whose normal maps were made for DirectX or Unreal: their relief looks inside out
/// without it.
///
/// It runs inside the build: errors go to stderr as "<file>: error: <message>", which Visual Studio shows
/// in its error list, and the exit code 1 fails the build.

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "Asset/MotifFile.h"
#include "AssetTool/FbxReader.h"
#include "AssetTool/GltfReader.h"
#include "AssetTool/ModelConverter.h"

namespace {
	using lattice::assettool::ConvertOptions;
	using lattice::assettool::Report;
	using lattice::assettool::SourceModel;

	/// What the command line asks for.
	struct ToolOptions {
		std::filesystem::path input;
		std::filesystem::path output;
		std::filesystem::path depfile;	///< optional
		ConvertOptions convert;
	};

	void printMessage(const std::filesystem::path& file, std::string_view kind, std::string_view message)
	{
		std::fprintf(stderr, "%s: %.*s: %.*s\n", file.string().c_str(), static_cast<int>(kind.size()), kind.data(),
			static_cast<int>(message.size()), message.data());
	}

	void printError(const std::filesystem::path& file, std::string_view message) { printMessage(file, "error", message); }

	std::optional<ToolOptions> parseArguments(std::span<char*> arguments)
	{
		ToolOptions options;
		for (std::size_t i = 1; i < arguments.size(); i += 2) {
			const std::string_view name = arguments[i];
			if (name == "--flip-green") {
				options.convert.flipGreen = true;
				--i;	// the only one without a value
				continue;
			}
			if (i + 1 == arguments.size()) {
				std::fprintf(stderr, "lattice_asset_tool: error: %s has no value\n", arguments[i]);
				return std::nullopt;
			}
			const std::string_view value = arguments[i + 1];
			if (name == "--input") {
				options.input = value;
			} else if (name == "--output") {
				options.output = value;
			} else if (name == "--depfile") {
				options.depfile = value;
			} else if (name == "--scale") {
				float& scale = options.convert.scale;
				const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), scale);
				if (error != std::errc() || end != value.data() + value.size() || !(scale > 0.0f) || !std::isfinite(scale)) {
					std::fprintf(stderr, "lattice_asset_tool: error: --scale is \"%s\", it must be a number above 0\n", arguments[i + 1]);
					return std::nullopt;
				}
			} else {
				std::fprintf(stderr, "lattice_asset_tool: error: unknown option %s\n", arguments[i]);
				return std::nullopt;
			}
		}
		if (options.input.empty() || options.output.empty()) {
			std::fprintf(stderr, "lattice_asset_tool: error: --input and --output are needed\n");
			return std::nullopt;
		}
		return options;
	}

	bool writeFile(const std::filesystem::path& path, std::span<const std::byte> bytes)
	{
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		file.close();	// a full disk can only be seen here
		return !file.fail();
	}

	/// A path as make reads it: some characters have a meaning there.
	std::string escapeForMake(const std::filesystem::path& path)
	{
		const std::u8string name = path.generic_u8string();
		std::string escaped;
		for (const char8_t c : name) {
			if (c == u8' ' || c == u8'#')
				escaped += '\\';
			else if (c == u8'$')
				escaped += '$';
			escaped += static_cast<char>(c);
		}
		return escaped;
	}

	bool writeDepfile(const ToolOptions& options, const std::vector<std::filesystem::path>& files)
	{
		std::string text = escapeForMake(options.output) + ":";
		for (const std::filesystem::path& file : files)
			text += " \\\n  " + escapeForMake(std::filesystem::absolute(file));
		text += "\n";
		return writeFile(options.depfile, std::as_bytes(std::span(text)));
	}

	int run(const ToolOptions& options)
	{
		std::string extension = options.input.extension().string();
		std::transform(extension.begin(), extension.end(), extension.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
		const bool isGltf = extension == ".gltf" || extension == ".glb";
		if (!isGltf && extension != ".fbx" && extension != ".obj") {
			printError(options.input, "the tool reads .gltf, .glb, .fbx and .obj files");
			return 1;
		}

		std::vector<std::filesystem::path> files;
		Report report;
		std::optional<lattice::asset::MotifData> motif;
		if (const std::optional<SourceModel> model = isGltf ? lattice::assettool::readGltf(options.input, files, report) : lattice::assettool::readFbx(options.input, files, report))
			motif = lattice::assettool::convertModel(*model, options.convert, report);
		if (!motif) {
			printError(options.input, report.error);
			return 1;
		}
		for (const std::string& warning : report.warnings)
			printMessage(options.input, "warning", warning);

		if (!options.depfile.empty() && !writeDepfile(options, files)) {
			printError(options.depfile, "could not write the list of the files read");
			return 1;
		}
		// Written last, in one go: a failed run leaves no partial file for the build to trust.
		if (!writeFile(options.output, lattice::asset::encodeMotifFile(*motif))) {
			printError(options.output, "could not write the motif");
			std::error_code ignored;
			std::filesystem::remove(options.output, ignored);
			return 1;
		}
		return 0;
	}
}

int main(int argc, char** argv)
{
	const std::optional<ToolOptions> options = parseArguments({ argv, static_cast<std::size_t>(argc) });
	if (!options)
		return 1;
	try {
		return run(*options);
	} catch (const std::exception& exception) {	// no memory left, a path the system refuses...
		printError(options->input, exception.what());
		return 1;
	}
}

#pragma once

/// @file
/// What a game includes to give its components, to the editor and to its own program (ADR-0029, sections 9 and 10).

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>

#include "Platform/Input.h"
#include "Renderer/Camera.h"
#include "Renderer/Light.h"
#include "Renderer/MeshComponent.h"
#include "Scene/Component.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

namespace lattice::engine {
	/// A number that changes with the compiler, with Debug or Release, and with the size of what a game and the engine share.
	///
	/// The editor and the DLL each have their own, made when they were compiled: if they are not the same, one of them would read the objects
	/// of the other at the wrong places. It does not see everything: two fields of the same size that change places keep the same number.
	constexpr std::uint64_t kBuild = [] {
#if defined(_MSC_FULL_VER)
		constexpr std::uint64_t kCompiler = _MSC_FULL_VER;
		constexpr std::uint64_t kDebug = _ITERATOR_DEBUG_LEVEL;
#else
		constexpr std::uint64_t kCompiler = 0;
		constexpr std::uint64_t kDebug = 0;
#endif
		std::uint64_t result = 14695981039346656037ull;		// FNV-1a
		for (const std::uint64_t value : std::initializer_list<std::uint64_t>{ kCompiler, kDebug, sizeof(std::string), sizeof(scene::Scene), sizeof(scene::Node),
			sizeof(scene::Component), sizeof(scene::Transform), sizeof(scene::ComponentType), sizeof(scene::Field), sizeof(renderer::Camera),
			sizeof(renderer::Light), sizeof(renderer::MeshComponent), sizeof(platform::Input) })
			result = (result ^ value) * 1099511628211ull;
		return result;
	}();
}

#if defined(LATTICE_GAME_PROGRAM) || !defined(_WIN32)
#define LATTICE_GAME_EXPORT
#else
#define LATTICE_GAME_EXPORT __declspec(dllexport)
#endif

/// Gives the components of a game. Once, in one of its .cpp, outside any namespace. The same file is compiled in the DLL that the editor
/// loads and in the program of the players, by lattice_add_game.
///
/// ```cpp
/// LATTICE_GAME(types)
/// {
/// 	types.add<Door>("Door");
/// }
/// ```
#define LATTICE_GAME(types) \
	extern "C" LATTICE_GAME_EXPORT std::uint64_t latticeBuild(); \
	extern "C" LATTICE_GAME_EXPORT std::uint64_t latticeBuild() { return lattice::engine::kBuild; } \
	extern "C" LATTICE_GAME_EXPORT void latticeRegisterComponents(lattice::scene::ComponentTypes& types)

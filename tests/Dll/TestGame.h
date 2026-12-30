#pragma once

#include <cstddef>

// A small DLL that uses the engine, as the one of a game will.

#ifdef TEST_GAME_BUILD
	#define TEST_GAME_API __declspec(dllexport)
#else
	#define TEST_GAME_API __declspec(dllimport)
#endif

namespace lattice::scene {
	class ComponentTypes;
	class Node;
}

namespace testgame {
	// The logger, seen from the DLL.
	TEST_GAME_API const void* loggerAddress();
	TEST_GAME_API void logHello();
	// Adds one component: Spinner.
	TEST_GAME_API void registerComponents(lattice::scene::ComponentTypes& types);
	// Whether the DLL finds a Light on the node.
	TEST_GAME_API bool seesALight(lattice::scene::Node& node);
}

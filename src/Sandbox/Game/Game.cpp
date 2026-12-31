#include "Engine/Game.h"
#include "SandboxComponents.h"

// The game of the sandbox, a DLL that is loaded again each time it is compiled (ADR-0029, section 9): by the editor, and by
// lattice_app_live, whose crate it turns. While one of them runs, change SandboxComponents.cpp, such as Spin::move, then press "Build code" in
// the editor, or:
//
//   cmake --build build/cmake --config Debug --target lattice_sandbox_game

LATTICE_GAME(types)
{
	sandbox::registerComponents(types);
}

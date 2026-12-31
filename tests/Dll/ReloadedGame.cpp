#include "Engine/Game.h"
#include "Scene/Component.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Fields.h"

// A game compiled three times, with GAME_VERSION 1, 2 and 3: the crate turns the other way in the second one, which also has a new component.

namespace {
	class Spinner final : public lattice::scene::Component {
	public:
		void describe(lattice::scene::Fields& fields) override
		{
			fields.add("speed", _speed, [this](float value) { _speed = value; });
		}

	private:
		float _speed = GAME_VERSION == 1 ? 1.0f : -1.0f;
	};

#if GAME_VERSION == 2
	class Door final : public lattice::scene::Component {};
#endif
}

#if GAME_VERSION == 3
// As if it had been compiled with another version of the engine.
extern "C" __declspec(dllexport) std::uint64_t latticeBuild() { return lattice::engine::kBuild + 1; }
extern "C" __declspec(dllexport) void latticeRegisterComponents(lattice::scene::ComponentTypes& types)
#else
LATTICE_GAME(types)
#endif
{
	types.add<Spinner>("Spinner");
#if GAME_VERSION == 2
	types.add<Door>("Door");
#endif
}

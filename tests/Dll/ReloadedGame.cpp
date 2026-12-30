#include "Scene/Component.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Fields.h"

// A game compiled twice, with GAME_VERSION 1 and 2: the crate turns the other way in the second one, which also has a new component.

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

extern "C" __declspec(dllexport) void latticeRegisterComponents(lattice::scene::ComponentTypes& types)
{
	types.add<Spinner>("Spinner");
#if GAME_VERSION == 2
	types.add<Door>("Door");
#endif
}

#include "TestGame.h"

#include "Logging/Logger.h"
#include "Renderer/Light.h"
#include "Scene/Component.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"

namespace testgame {
	namespace {
		class Spinner final : public lattice::scene::Component {
		public:
			void describe(lattice::scene::Fields& fields) override
			{
				fields.add("speed", _speed, [this](float value) { _speed = value; });
			}

		private:
			float _speed = 1.0f;
		};
	}

	const void* loggerAddress()
	{
		return &lattice::Logger::getInstance();
	}

	void logHello()
	{
		LATTICE_LOG_WARN(Core, "hello from the game");
	}

	void registerComponents(lattice::scene::ComponentTypes& types)
	{
		types.add<Spinner>("Spinner");
	}

	bool seesALight(lattice::scene::Node& node)
	{
		return node.getComponent<lattice::renderer::Light>() != nullptr;
	}
}

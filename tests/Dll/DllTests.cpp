#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "Logging/Sink/Sink.h"
#include "Renderer/Light.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "TestGame.h"

// ADR-0029, section 9: this program and the DLL of a game use the same engine, Lattice.dll.

namespace {
	using lattice::logging::Category;
	using lattice::logging::Level;

	class ListSink final : public lattice::logging::Sink {
	public:
		explicit ListSink(std::vector<std::string>& messages) : _messages(messages) {}
		void write(Level, Category, std::string_view message, std::string_view) override { _messages.emplace_back(message); }

	private:
		std::vector<std::string>& _messages;
	};
}

TEST(Dll, TheLoggerExistsOnce)
{
	EXPECT_EQ(testgame::loggerAddress(), &lattice::Logger::getInstance());
}

TEST(Dll, TheGameWritesInOurLog)
{
	std::vector<std::string> messages;
	lattice::Logger& logger = lattice::Logger::getInstance();
	logger.clearSinks();
	logger.addSink(std::make_unique<ListSink>(messages));
	testgame::logHello();
	logger.clearSinks();	// messages is about to be destroyed
	EXPECT_EQ(messages, std::vector<std::string>{ "hello from the game" });
}

TEST(Dll, AComponentOfTheGameIsMadeFromItsName)
{
	lattice::scene::ComponentTypes types;
	testgame::registerComponents(types);
	const lattice::scene::ComponentType* type = types.find("Spinner");
	ASSERT_NE(type, nullptr);
	EXPECT_EQ(lattice::scene::summary(*type), "Spinner: speed");
	lattice::scene::Scene scene;
	lattice::scene::Component& component = type->addTo(scene.createNode("crate"));
	EXPECT_EQ(types.find(component), type);
}

// A class of the engine is the same one on both sides.
TEST(Dll, TheGameFindsAComponentOfTheEngine)
{
	lattice::scene::Scene scene;
	lattice::scene::Node& node = scene.createNode("lamp");
	EXPECT_FALSE(testgame::seesALight(node));
	node.addComponent<lattice::renderer::Light>();
	EXPECT_TRUE(testgame::seesALight(node));
}

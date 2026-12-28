#include <gtest/gtest.h>

#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "RHI/Backend.h"

// ADR-0016, section 4, and ADR-0027, section 4: the backend chosen on the command line.

namespace {
	using lattice::rhi::Backend;

	// The arguments as main() gets them: each text at an address of its own, never the one of a literal.
	std::optional<Backend> parse(std::initializer_list<const char*> options)
	{
		std::vector<std::string> texts{ "C:\\Games\\lattice_app.exe" };
		texts.insert(texts.end(), options.begin(), options.end());
		std::vector<const char*> arguments;
		for (const std::string& text : texts)
			arguments.push_back(text.c_str());
		return lattice::rhi::parseBackend(arguments);
	}
}

TEST(ParseBackend, EachBackendHasItsOption)
{
	EXPECT_EQ(parse({ "-d3d12" }), Backend::D3D12);
	EXPECT_EQ(parse({ "-vulkan" }), Backend::Vulkan);
	EXPECT_EQ(parse({ "-opengl" }), Backend::OpenGL);
}

TEST(ParseBackend, NothingAskedGivesNothing)
{
	EXPECT_EQ(parse({}), std::nullopt);
	EXPECT_EQ(lattice::rhi::parseBackend({}), std::nullopt);	// not even the path of the program
}

TEST(ParseBackend, TheLastOptionWins)
{
	EXPECT_EQ(parse({ "-vulkan", "-d3d12" }), Backend::D3D12);
	EXPECT_EQ(parse({ "-d3d12", "-opengl", "-vulkan" }), Backend::Vulkan);
}

TEST(ParseBackend, TheOtherArgumentsAreIgnored)
{
	EXPECT_EQ(parse({ "-windowed", "level.map", "" }), std::nullopt);
	EXPECT_EQ(parse({ "-vulkan", "-windowed" }), Backend::Vulkan);
}

TEST(ParseBackend, OnlyTheWholeNameCounts)
{
	for (const char* option : { "vulkan", "--vulkan", "-vulkan2", "-vulk", "-Vulkan", "-d3d11", "-" })
		EXPECT_EQ(parse({ option }), std::nullopt) << option;
}

#include <gtest/gtest.h>

#include <cstdint>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

#include "Platform/Event.h"

// ADR-0013, section 4 and its amendment: Event is a std::variant of plain structs, read once per
// frame. Key and MouseButton name physical positions; Count closes each enum.

namespace {
	using namespace lattice::platform;

	// The classic helper to build a visitor from lambdas.
	template<typename... Fs>
	struct Overloaded : Fs... {
		using Fs::operator()...;
	};
	template<typename... Fs>
	Overloaded(Fs...) -> Overloaded<Fs...>;

	std::string_view nameOf(const Event& event)
	{
		return std::visit(Overloaded{
			[](const WindowClosed&) { return std::string_view("WindowClosed"); },
			[](const WindowResized&) { return std::string_view("WindowResized"); },
			[](const WindowFocusChanged&) { return std::string_view("WindowFocusChanged"); },
			[](const WindowMinimized&) { return std::string_view("WindowMinimized"); },
			[](const WindowRestored&) { return std::string_view("WindowRestored"); },
			[](const DpiChanged&) { return std::string_view("DpiChanged"); },
			[](const KeyPressed&) { return std::string_view("KeyPressed"); },
			[](const KeyReleased&) { return std::string_view("KeyReleased"); },
			[](const TextInput&) { return std::string_view("TextInput"); },
			[](const MouseMoved&) { return std::string_view("MouseMoved"); },
			[](const MouseButtonPressed&) { return std::string_view("MouseButtonPressed"); },
			[](const MouseButtonReleased&) { return std::string_view("MouseButtonReleased"); },
			[](const MouseWheel&) { return std::string_view("MouseWheel"); },
		}, event);
	}
}

// =============================================================================================
// Key and MouseButton
// =============================================================================================

static_assert(std::is_enum_v<Key> && !std::is_convertible_v<Key, int>, "Key is an enum class");
static_assert(std::is_same_v<std::underlying_type_t<Key>, std::uint16_t>);
static_assert(static_cast<int>(Key::Unknown) == 0, "Unknown is the zero value");
static_assert(static_cast<int>(Key::W) < static_cast<int>(Key::Count));
static_assert(static_cast<int>(Key::LeftShift) < static_cast<int>(Key::Count));

static_assert(std::is_enum_v<MouseButton> && !std::is_convertible_v<MouseButton, int>);
static_assert(static_cast<int>(MouseButton::Left) == 0);
static_assert(static_cast<int>(MouseButton::Count) == 5, "Left, Right, Middle, X1, X2");

TEST(PlatformKey, LettersAreDistinct)
{
	EXPECT_NE(Key::W, Key::A);
	EXPECT_NE(Key::W, Key::S);
	EXPECT_NE(Key::W, Key::D);
	EXPECT_NE(Key::W, Key::Unknown);
}

// =============================================================================================
// Event
// =============================================================================================

static_assert(std::variant_size_v<Event> == 13, "one alternative per event of ADR-0013, section 4");
static_assert(std::is_trivially_copyable_v<Event>, "no allocation, no ownership: events are plain data");

// The field types of the amendment.
static_assert(std::is_same_v<decltype(WindowResized::width), std::uint32_t>);
static_assert(std::is_same_v<decltype(WindowResized::height), std::uint32_t>);
static_assert(std::is_same_v<decltype(WindowFocusChanged::focused), bool>);
static_assert(std::is_same_v<decltype(DpiChanged::scale), float>);
static_assert(std::is_same_v<decltype(KeyPressed::key), Key>);
static_assert(std::is_same_v<decltype(KeyPressed::repeat), bool>);
static_assert(std::is_same_v<decltype(KeyReleased::key), Key>);
static_assert(std::is_same_v<decltype(TextInput::codepoint), char32_t>);
static_assert(std::is_same_v<decltype(MouseMoved::x), float>);
static_assert(std::is_same_v<decltype(MouseMoved::y), float>);
static_assert(std::is_same_v<decltype(MouseButtonPressed::button), MouseButton>);
static_assert(std::is_same_v<decltype(MouseButtonReleased::button), MouseButton>);
static_assert(std::is_same_v<decltype(MouseWheel::delta), float>);

TEST(PlatformEvent, KeyPressedIsNotARepeatByDefault)
{
	const KeyPressed pressed{Key::W};
	EXPECT_EQ(pressed.key, Key::W);
	EXPECT_FALSE(pressed.repeat);
}

TEST(PlatformEvent, AStructConvertsToAnEvent)
{
	const Event event = KeyPressed{Key::Space, true};
	ASSERT_TRUE(std::holds_alternative<KeyPressed>(event));
	EXPECT_EQ(std::get<KeyPressed>(event).key, Key::Space);
	EXPECT_TRUE(std::get<KeyPressed>(event).repeat);
}

TEST(PlatformEvent, FieldsAreKept)
{
	const Event resized = WindowResized{1920, 1080};
	EXPECT_EQ(std::get<WindowResized>(resized).width, 1920u);
	EXPECT_EQ(std::get<WindowResized>(resized).height, 1080u);

	const Event text = TextInput{char32_t{0x00EA}};	// e with a circumflex, from the dead key ^ then e
	EXPECT_EQ(std::get<TextInput>(text).codepoint, char32_t{0x00EA});

	const Event moved = MouseMoved{12.5f, -3.0f};
	EXPECT_FLOAT_EQ(std::get<MouseMoved>(moved).x, 12.5f);
	EXPECT_FLOAT_EQ(std::get<MouseMoved>(moved).y, -3.0f);

	const Event wheel = MouseWheel{-1.0f};
	EXPECT_FLOAT_EQ(std::get<MouseWheel>(wheel).delta, -1.0f);
}

TEST(PlatformEvent, VisitReachesEveryAlternative)
{
	EXPECT_EQ(nameOf(WindowClosed{}), "WindowClosed");
	EXPECT_EQ(nameOf(WindowResized{800, 600}), "WindowResized");
	EXPECT_EQ(nameOf(WindowFocusChanged{false}), "WindowFocusChanged");
	EXPECT_EQ(nameOf(WindowMinimized{}), "WindowMinimized");
	EXPECT_EQ(nameOf(WindowRestored{}), "WindowRestored");
	EXPECT_EQ(nameOf(DpiChanged{1.5f}), "DpiChanged");
	EXPECT_EQ(nameOf(KeyPressed{Key::A}), "KeyPressed");
	EXPECT_EQ(nameOf(KeyReleased{Key::A}), "KeyReleased");
	EXPECT_EQ(nameOf(TextInput{U'a'}), "TextInput");
	EXPECT_EQ(nameOf(MouseMoved{1.0f, 2.0f}), "MouseMoved");
	EXPECT_EQ(nameOf(MouseButtonPressed{MouseButton::Left}), "MouseButtonPressed");
	EXPECT_EQ(nameOf(MouseButtonReleased{MouseButton::Right}), "MouseButtonReleased");
	EXPECT_EQ(nameOf(MouseWheel{1.0f}), "MouseWheel");
}

TEST(PlatformEvent, AnEventListIsAPlainVector)
{
	std::vector<Event> events;
	events.push_back(KeyPressed{Key::W});
	events.push_back(MouseMoved{10.0f, 20.0f});
	events.push_back(WindowClosed{});
	ASSERT_EQ(events.size(), 3u);
	EXPECT_TRUE(std::holds_alternative<KeyPressed>(events[0]));
	EXPECT_TRUE(std::holds_alternative<MouseMoved>(events[1]));
	EXPECT_TRUE(std::holds_alternative<WindowClosed>(events[2]));
}

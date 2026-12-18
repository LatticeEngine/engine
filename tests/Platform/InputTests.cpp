#include <gtest/gtest.h>

#include <initializer_list>

#include "Platform/Input.h"

// ADR-0013, section 5 and its amendment: Input is pure state, built from the events of the frame.
//
//   void beginFrame()                        "this frame" flags, mouse delta and wheel cleared
//   void apply(const Event&)                 one call per event of the frame
//   bool isKeyDown(Key), wasKeyPressed(Key), wasKeyReleased(Key)
//   bool isMouseButtonDown(MouseButton), wasMouseButtonPressed(...), wasMouseButtonReleased(...)
//   math::Vec2 mousePosition(), mouseDelta()
//   float wheelDelta()

namespace {
	using namespace lattice::platform;

	// One frame of Application::run(): beginFrame, then every event.
	void frame(Input& input, std::initializer_list<Event> events)
	{
		input.beginFrame();
		for (const Event& event : events)
			input.apply(event);
	}
}

// =============================================================================================
// Construction
// =============================================================================================

TEST(PlatformInput, StartsWithNothingDown)
{
	const Input input;
	EXPECT_FALSE(input.isKeyDown(Key::W));
	EXPECT_FALSE(input.wasKeyPressed(Key::W));
	EXPECT_FALSE(input.wasKeyReleased(Key::W));
	EXPECT_FALSE(input.isMouseButtonDown(MouseButton::Left));
	EXPECT_FALSE(input.wasMouseButtonPressed(MouseButton::Left));
	EXPECT_FALSE(input.wasMouseButtonReleased(MouseButton::Left));
	EXPECT_FLOAT_EQ(input.mousePosition().x, 0.0f);
	EXPECT_FLOAT_EQ(input.mousePosition().y, 0.0f);
	EXPECT_FLOAT_EQ(input.mouseDelta().x, 0.0f);
	EXPECT_FLOAT_EQ(input.mouseDelta().y, 0.0f);
	EXPECT_FLOAT_EQ(input.wheelDelta(), 0.0f);
}

// =============================================================================================
// Keys
// =============================================================================================

TEST(PlatformInput, PressPutsTheKeyDown)
{
	Input input;
	frame(input, {KeyPressed{Key::W}});
	EXPECT_TRUE(input.isKeyDown(Key::W));
	EXPECT_TRUE(input.wasKeyPressed(Key::W));
	EXPECT_FALSE(input.wasKeyReleased(Key::W));
}

TEST(PlatformInput, PressedIsTrueForOneFrameOnly)
{
	Input input;
	frame(input, {KeyPressed{Key::W}});
	frame(input, {});
	EXPECT_TRUE(input.isKeyDown(Key::W));		// still held
	EXPECT_FALSE(input.wasKeyPressed(Key::W));	// but not pressed again
}

TEST(PlatformInput, ReleasePutsTheKeyUp)
{
	Input input;
	frame(input, {KeyPressed{Key::W}});
	frame(input, {KeyReleased{Key::W}});
	EXPECT_FALSE(input.isKeyDown(Key::W));
	EXPECT_FALSE(input.wasKeyPressed(Key::W));
	EXPECT_TRUE(input.wasKeyReleased(Key::W));
}

TEST(PlatformInput, ReleasedIsTrueForOneFrameOnly)
{
	Input input;
	frame(input, {KeyPressed{Key::W}});
	frame(input, {KeyReleased{Key::W}});
	frame(input, {});
	EXPECT_FALSE(input.isKeyDown(Key::W));
	EXPECT_FALSE(input.wasKeyReleased(Key::W));
}

TEST(PlatformInput, ATapInOneFrameIsNotLost)
{
	// Press and release between two frames: the key is up, but both happened.
	Input input;
	frame(input, {KeyPressed{Key::Space}, KeyReleased{Key::Space}});
	EXPECT_FALSE(input.isKeyDown(Key::Space));
	EXPECT_TRUE(input.wasKeyPressed(Key::Space));
	EXPECT_TRUE(input.wasKeyReleased(Key::Space));
}

TEST(PlatformInput, ReleaseThenPressInOneFrameEndsDown)
{
	Input input;
	frame(input, {KeyPressed{Key::Space}});
	frame(input, {KeyReleased{Key::Space}, KeyPressed{Key::Space}});
	EXPECT_TRUE(input.isKeyDown(Key::Space));
	EXPECT_TRUE(input.wasKeyPressed(Key::Space));
	EXPECT_TRUE(input.wasKeyReleased(Key::Space));
}

TEST(PlatformInput, RepeatIsNotAPress)
{
	Input input;
	frame(input, {KeyPressed{Key::W}});
	frame(input, {KeyPressed{Key::W, true}, KeyPressed{Key::W, true}});
	EXPECT_TRUE(input.isKeyDown(Key::W));
	EXPECT_FALSE(input.wasKeyPressed(Key::W));
}

TEST(PlatformInput, RepeatOfAKeyNotDownPutsItDownWithoutAPress)
{
	// The window got the focus while the key was already held: only repeats arrive.
	Input input;
	frame(input, {KeyPressed{Key::W, true}});
	EXPECT_TRUE(input.isKeyDown(Key::W));
	EXPECT_FALSE(input.wasKeyPressed(Key::W));
}

TEST(PlatformInput, ReleaseOfAKeyNotDownIsIgnored)
{
	Input input;
	frame(input, {KeyReleased{Key::W}});
	EXPECT_FALSE(input.isKeyDown(Key::W));
	EXPECT_FALSE(input.wasKeyReleased(Key::W));
}

TEST(PlatformInput, KeysAreIndependent)
{
	Input input;
	frame(input, {KeyPressed{Key::W}, KeyPressed{Key::LeftShift}});
	frame(input, {KeyReleased{Key::W}});
	EXPECT_FALSE(input.isKeyDown(Key::W));
	EXPECT_TRUE(input.isKeyDown(Key::LeftShift));
	EXPECT_FALSE(input.wasKeyReleased(Key::LeftShift));
	EXPECT_FALSE(input.isKeyDown(Key::A));
	EXPECT_FALSE(input.isKeyDown(Key::S));
	EXPECT_FALSE(input.isKeyDown(Key::D));
}

TEST(PlatformInput, UnknownKeyIsIgnored)
{
	Input input;
	frame(input, {KeyPressed{Key::Unknown}});
	EXPECT_FALSE(input.isKeyDown(Key::Unknown));
	EXPECT_FALSE(input.wasKeyPressed(Key::Unknown));
}

TEST(PlatformInput, BeginFrameKeepsHeldKeys)
{
	Input input;
	frame(input, {KeyPressed{Key::W}, KeyPressed{Key::Escape}});
	for (int i = 0; i < 10; ++i)
		frame(input, {});
	EXPECT_TRUE(input.isKeyDown(Key::W));
	EXPECT_TRUE(input.isKeyDown(Key::Escape));
}

TEST(PlatformInput, StateIsTheSameUntilTheNextFrame)
{
	// Every fixed step of a frame and its update see the same Input (ADR-0013, section 5).
	Input input;
	frame(input, {KeyPressed{Key::W}});
	for (int step = 0; step < 5; ++step)
		EXPECT_TRUE(input.wasKeyPressed(Key::W)) << "step " << step;
}

// =============================================================================================
// Mouse buttons
// =============================================================================================

TEST(PlatformInput, ButtonPressPutsItDown)
{
	Input input;
	frame(input, {MouseButtonPressed{MouseButton::Left}});
	EXPECT_TRUE(input.isMouseButtonDown(MouseButton::Left));
	EXPECT_TRUE(input.wasMouseButtonPressed(MouseButton::Left));
	EXPECT_FALSE(input.isMouseButtonDown(MouseButton::Right));
}

TEST(PlatformInput, ButtonPressedIsTrueForOneFrameOnly)
{
	Input input;
	frame(input, {MouseButtonPressed{MouseButton::Right}});
	frame(input, {});
	EXPECT_TRUE(input.isMouseButtonDown(MouseButton::Right));
	EXPECT_FALSE(input.wasMouseButtonPressed(MouseButton::Right));
}

TEST(PlatformInput, ButtonReleasePutsItUp)
{
	Input input;
	frame(input, {MouseButtonPressed{MouseButton::Middle}});
	frame(input, {MouseButtonReleased{MouseButton::Middle}});
	EXPECT_FALSE(input.isMouseButtonDown(MouseButton::Middle));
	EXPECT_TRUE(input.wasMouseButtonReleased(MouseButton::Middle));
	frame(input, {});
	EXPECT_FALSE(input.wasMouseButtonReleased(MouseButton::Middle));
}

TEST(PlatformInput, AClickInOneFrameIsNotLost)
{
	Input input;
	frame(input, {MouseButtonPressed{MouseButton::Left}, MouseButtonReleased{MouseButton::Left}});
	EXPECT_FALSE(input.isMouseButtonDown(MouseButton::Left));
	EXPECT_TRUE(input.wasMouseButtonPressed(MouseButton::Left));
	EXPECT_TRUE(input.wasMouseButtonReleased(MouseButton::Left));
}

TEST(PlatformInput, ButtonReleaseOfAButtonNotDownIsIgnored)
{
	Input input;
	frame(input, {MouseButtonReleased{MouseButton::X1}});
	EXPECT_FALSE(input.wasMouseButtonReleased(MouseButton::X1));
}

TEST(PlatformInput, EveryButtonWorks)
{
	Input input;
	frame(input, {
		MouseButtonPressed{MouseButton::Left}, MouseButtonPressed{MouseButton::Right},
		MouseButtonPressed{MouseButton::Middle}, MouseButtonPressed{MouseButton::X1},
		MouseButtonPressed{MouseButton::X2},
	});
	EXPECT_TRUE(input.isMouseButtonDown(MouseButton::Left));
	EXPECT_TRUE(input.isMouseButtonDown(MouseButton::Right));
	EXPECT_TRUE(input.isMouseButtonDown(MouseButton::Middle));
	EXPECT_TRUE(input.isMouseButtonDown(MouseButton::X1));
	EXPECT_TRUE(input.isMouseButtonDown(MouseButton::X2));
}

// =============================================================================================
// Mouse position, delta and wheel
// =============================================================================================

TEST(PlatformInput, MoveSetsThePosition)
{
	Input input;
	frame(input, {MouseMoved{100.0f, 50.0f}});
	EXPECT_FLOAT_EQ(input.mousePosition().x, 100.0f);
	EXPECT_FLOAT_EQ(input.mousePosition().y, 50.0f);
}

TEST(PlatformInput, TheFirstMoveGivesNoDelta)
{
	// The previous position is unknown: a delta from (0, 0) would jerk a camera.
	Input input;
	frame(input, {MouseMoved{400.0f, 300.0f}});
	EXPECT_FLOAT_EQ(input.mouseDelta().x, 0.0f);
	EXPECT_FLOAT_EQ(input.mouseDelta().y, 0.0f);
}

TEST(PlatformInput, DeltaIsTheMoveSinceThePreviousPosition)
{
	Input input;
	frame(input, {MouseMoved{100.0f, 100.0f}});
	frame(input, {MouseMoved{110.0f, 95.0f}});
	EXPECT_FLOAT_EQ(input.mouseDelta().x, 10.0f);
	EXPECT_FLOAT_EQ(input.mouseDelta().y, -5.0f);
}

TEST(PlatformInput, DeltaIsTheSumOfTheMovesOfTheFrame)
{
	Input input;
	frame(input, {MouseMoved{100.0f, 100.0f}});
	frame(input, {MouseMoved{103.0f, 100.0f}, MouseMoved{103.0f, 104.0f}, MouseMoved{101.0f, 104.0f}});
	EXPECT_FLOAT_EQ(input.mouseDelta().x, 1.0f);
	EXPECT_FLOAT_EQ(input.mouseDelta().y, 4.0f);
	EXPECT_FLOAT_EQ(input.mousePosition().x, 101.0f);
	EXPECT_FLOAT_EQ(input.mousePosition().y, 104.0f);
}

TEST(PlatformInput, BeginFrameResetsTheDeltaButKeepsThePosition)
{
	Input input;
	frame(input, {MouseMoved{100.0f, 100.0f}});
	frame(input, {MouseMoved{120.0f, 130.0f}});
	frame(input, {});
	EXPECT_FLOAT_EQ(input.mouseDelta().x, 0.0f);
	EXPECT_FLOAT_EQ(input.mouseDelta().y, 0.0f);
	EXPECT_FLOAT_EQ(input.mousePosition().x, 120.0f);
	EXPECT_FLOAT_EQ(input.mousePosition().y, 130.0f);
}

TEST(PlatformInput, WheelIsTheSumOfTheFrame)
{
	Input input;
	frame(input, {MouseWheel{1.0f}, MouseWheel{1.0f}, MouseWheel{-0.5f}});
	EXPECT_FLOAT_EQ(input.wheelDelta(), 1.5f);
	frame(input, {});
	EXPECT_FLOAT_EQ(input.wheelDelta(), 0.0f);
}

// =============================================================================================
// Focus
// =============================================================================================

TEST(PlatformInput, LosingTheFocusReleasesHeldKeys)
{
	// Otherwise a key held during an Alt+Tab stays down forever.
	Input input;
	frame(input, {KeyPressed{Key::W}, KeyPressed{Key::LeftShift}});
	frame(input, {WindowFocusChanged{false}});
	EXPECT_FALSE(input.isKeyDown(Key::W));
	EXPECT_FALSE(input.isKeyDown(Key::LeftShift));
	EXPECT_TRUE(input.wasKeyReleased(Key::W));
	EXPECT_TRUE(input.wasKeyReleased(Key::LeftShift));
}

TEST(PlatformInput, LosingTheFocusDoesNotReleaseKeysThatWereUp)
{
	Input input;
	frame(input, {KeyPressed{Key::W}});
	frame(input, {WindowFocusChanged{false}});
	EXPECT_FALSE(input.wasKeyReleased(Key::A));
	EXPECT_FALSE(input.wasKeyReleased(Key::Space));
}

TEST(PlatformInput, LosingTheFocusReleasesHeldButtons)
{
	Input input;
	frame(input, {MouseButtonPressed{MouseButton::Left}});
	frame(input, {WindowFocusChanged{false}});
	EXPECT_FALSE(input.isMouseButtonDown(MouseButton::Left));
	EXPECT_TRUE(input.wasMouseButtonReleased(MouseButton::Left));
	EXPECT_FALSE(input.wasMouseButtonReleased(MouseButton::Right));
}

TEST(PlatformInput, ReleasesAfterAFocusLossAreHarmless)
{
	// The Win32 layer may also send the releases: they find the keys already up.
	Input input;
	frame(input, {KeyPressed{Key::W}});
	frame(input, {WindowFocusChanged{false}, KeyReleased{Key::W}});
	EXPECT_FALSE(input.isKeyDown(Key::W));
	EXPECT_TRUE(input.wasKeyReleased(Key::W));
}

TEST(PlatformInput, AfterAFocusLossTheNextMoveGivesNoDelta)
{
	// The cursor came back somewhere else: its move while away is not a move of the camera.
	Input input;
	frame(input, {MouseMoved{100.0f, 100.0f}});
	frame(input, {WindowFocusChanged{false}});
	frame(input, {WindowFocusChanged{true}, MouseMoved{500.0f, 400.0f}});
	EXPECT_FLOAT_EQ(input.mouseDelta().x, 0.0f);
	EXPECT_FLOAT_EQ(input.mouseDelta().y, 0.0f);
	EXPECT_FLOAT_EQ(input.mousePosition().x, 500.0f);
	frame(input, {MouseMoved{505.0f, 400.0f}});
	EXPECT_FLOAT_EQ(input.mouseDelta().x, 5.0f);
}

TEST(PlatformInput, GainingTheFocusChangesNothing)
{
	Input input;
	frame(input, {KeyPressed{Key::W}});
	frame(input, {WindowFocusChanged{true}});
	EXPECT_TRUE(input.isKeyDown(Key::W));
	EXPECT_FALSE(input.wasKeyReleased(Key::W));
}

TEST(PlatformInput, KeysWorkAgainAfterAFocusLoss)
{
	Input input;
	frame(input, {KeyPressed{Key::W}});
	frame(input, {WindowFocusChanged{false}});
	frame(input, {WindowFocusChanged{true}, KeyPressed{Key::W}});
	EXPECT_TRUE(input.isKeyDown(Key::W));
	EXPECT_TRUE(input.wasKeyPressed(Key::W));
}

// =============================================================================================
// Other events
// =============================================================================================

TEST(PlatformInput, WindowAndTextEventsChangeNothing)
{
	Input input;
	frame(input, {KeyPressed{Key::W}, MouseMoved{10.0f, 20.0f}});
	frame(input, {
		WindowResized{800, 600}, WindowMinimized{}, WindowRestored{}, DpiChanged{2.0f},
		TextInput{U'z'}, WindowClosed{},
	});
	EXPECT_TRUE(input.isKeyDown(Key::W));
	EXPECT_FALSE(input.wasKeyPressed(Key::W));
	EXPECT_FALSE(input.wasKeyReleased(Key::W));
	EXPECT_FLOAT_EQ(input.mousePosition().x, 10.0f);
	EXPECT_FLOAT_EQ(input.mousePosition().y, 20.0f);
	EXPECT_FLOAT_EQ(input.mouseDelta().x, 0.0f);
	EXPECT_FLOAT_EQ(input.wheelDelta(), 0.0f);
}

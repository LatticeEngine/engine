#include <gtest/gtest.h>

#include <string>

#include "Platform/Platform.h"
#include "Support/PrivateClipboard.h"

// ADR-0029, section 7: the clipboard, in UTF-8. Never the one of the user: see PrivateClipboard.

namespace {
	using lattice::platform::clipboardText;
	using lattice::platform::setClipboardText;

	class PlatformClipboard : public testing::Test {
	protected:
		void SetUp() override
		{
			if (!clipboard.isReady())
				GTEST_SKIP() << "no private clipboard in this session";
		}

		lattice::tests::PrivateClipboard clipboard;
	};

	// The text as another program finds it.
	std::wstring textForOthers()
	{
		if (!OpenClipboard(nullptr))
			return L"could not open";
		std::wstring text;
		if (const HANDLE memory = GetClipboardData(CF_UNICODETEXT)) {
			text = static_cast<const wchar_t*>(GlobalLock(memory));
			GlobalUnlock(memory);
		}
		CloseClipboard();
		return text;
	}
}

TEST_F(PlatformClipboard, WhatIsPutThereIsReadBack)
{
	for (const std::string text : { "one", "\xC3\xA9t\xC3\xA9 \xF0\x9F\x98\x80", "two\nlines", "" }) {
		ASSERT_TRUE(setClipboardText(text));
		EXPECT_EQ(clipboardText(), text);
	}
}

TEST_F(PlatformClipboard, OtherProgramsGetTheLinesOfWindows)
{
	ASSERT_TRUE(setClipboardText("two\nlines"));
	EXPECT_EQ(textForOthers(), L"two\r\nlines");
}

TEST_F(PlatformClipboard, SomethingElseIsNoText)
{
	ASSERT_TRUE(OpenClipboard(nullptr));
	EmptyClipboard();
	CloseClipboard();
	EXPECT_EQ(clipboardText(), "");
}

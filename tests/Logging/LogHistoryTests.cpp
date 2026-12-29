#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "Logging/LogHistory.h"
#include "Logging/Sink/HistorySink.h"

using namespace lattice::logging;

namespace {
	LogEntry entry(const std::string& message) { return { Level::Info, Category::Core, message, "t" }; }

	std::vector<std::string> messages(const std::vector<LogEntry>& entries)
	{
		std::vector<std::string> found;
		for (const LogEntry& one : entries)
			found.push_back(one.message);
		return found;
	}

	using Messages = std::vector<std::string>;
}

TEST(LogHistory, GivesTheMessagesInOrder)
{
	LogHistory history;
	history.add({ Level::Error, Category::Asset, "first", "14:43:05" });
	history.add(entry("second"));

	std::vector<LogEntry> entries;
	EXPECT_EQ(history.copySince(0, entries), 2u);
	ASSERT_EQ(messages(entries), (Messages{ "first", "second" }));
	EXPECT_EQ(entries[0].level, Level::Error);
	EXPECT_EQ(entries[0].category, Category::Asset);
	EXPECT_EQ(entries[0].timestamp, "14:43:05");
}

TEST(LogHistory, GivesOnlyWhatIsNew)
{
	LogHistory history;
	history.add(entry("a"));
	std::vector<LogEntry> entries;
	std::uint64_t position = history.copySince(0, entries);
	position = history.copySince(position, entries);	// nothing new
	EXPECT_EQ(messages(entries), (Messages{ "a" }));

	history.add(entry("b"));
	history.add(entry("c"));
	position = history.copySince(position, entries);	// added after "a", which stays in entries
	EXPECT_EQ(messages(entries), (Messages{ "a", "b", "c" }));
	EXPECT_EQ(position, 3u);
}

TEST(LogHistory, ForgetsTheOldest)
{
	LogHistory history(3);
	for (const char* message : { "a", "b", "c", "d", "e" })
		history.add(entry(message));

	std::vector<LogEntry> entries;
	EXPECT_EQ(history.copySince(0, entries), 5u);
	EXPECT_EQ(messages(entries), (Messages{ "c", "d", "e" }));
}

TEST(LogHistory, SkipsWhatALateReaderMissed)
{
	LogHistory history(3);
	history.add(entry("a"));
	std::vector<LogEntry> entries;
	const std::uint64_t position = history.copySince(0, entries);

	for (const char* message : { "b", "c", "d", "e" })	// "b" is forgotten before it is read
		history.add(entry(message));
	entries.clear();
	EXPECT_EQ(history.copySince(position, entries), 5u);
	EXPECT_EQ(messages(entries), (Messages{ "c", "d", "e" }));
}

TEST(LogHistory, GivesNothingWhenEmpty)
{
	const LogHistory history;
	std::vector<LogEntry> entries;
	EXPECT_EQ(history.copySince(0, entries), 0u);
	EXPECT_TRUE(entries.empty());
}

TEST(LogHistory, LosesNothingWithSeveralThreads)
{
	constexpr int kThreads = 4;
	constexpr int kMessages = 2000;
	LogHistory history(kThreads * kMessages);
	std::atomic<int> running = kThreads;

	std::vector<std::thread> writers;
	for (int thread = 0; thread < kThreads; ++thread)
		writers.emplace_back([&history, &running, thread]
		{
			for (int i = 0; i < kMessages; ++i)
				history.add(entry(std::to_string(thread) + ":" + std::to_string(i)));
			--running;
		});

	// Reads while they write, then once more for the end.
	std::vector<LogEntry> entries;
	std::uint64_t position = 0;
	while (running > 0)
		position = history.copySince(position, entries);
	for (std::thread& writer : writers)
		writer.join();
	position = history.copySince(position, entries);

	EXPECT_EQ(position, static_cast<std::uint64_t>(kThreads * kMessages));
	ASSERT_EQ(entries.size(), static_cast<std::size_t>(kThreads * kMessages));
	// The messages of one thread are still in the order it sent them.
	std::vector<int> next(kThreads, 0);
	for (const LogEntry& one : entries)
	{
		const int thread = one.message[0] - '0';
		ASSERT_EQ(one.message, std::to_string(thread) + ":" + std::to_string(next[thread]));
		++next[thread];
	}
}

TEST(HistorySink, AddsEachMessageToItsHistory)
{
	const auto history = std::make_shared<LogHistory>();
	HistorySink sink(history);
	sink.write(Level::Warn, Category::Renderer, "odd", "14:43:05");

	std::vector<LogEntry> entries;
	EXPECT_EQ(history->copySince(0, entries), 1u);
	ASSERT_EQ(entries.size(), 1u);
	EXPECT_EQ(entries[0].level, Level::Warn);
	EXPECT_EQ(entries[0].category, Category::Renderer);
	EXPECT_EQ(entries[0].message, "odd");
	EXPECT_EQ(entries[0].timestamp, "14:43:05");
}

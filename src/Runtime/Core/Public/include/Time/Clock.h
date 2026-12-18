#pragma once

/// @file
/// Clock: measures real time (ADR-0013, section 6).

#include <chrono>

namespace lattice::core {
	/// Measures real time, in seconds, on `std::chrono::steady_clock` (it never goes back, even
	/// when the system time changes).
	class Clock
	{
	public:
		/// Starts the clock now.
		Clock() noexcept;

		/// Seconds since the previous tick(), or since the construction or reset() for the first.
		/// The end of a tick is exactly the start of the next: no time is lost between them.
		double tick() noexcept;
		/// Seconds since the construction or reset(). Does not tick.
		[[nodiscard]] double elapsed() const noexcept;
		/// Starts again from now: the next tick() and elapsed() count from here.
		void reset() noexcept;
	private:
		using SteadyClock = std::chrono::steady_clock;
		using TimePoint = std::chrono::time_point<SteadyClock>;

		TimePoint _start;
		TimePoint _lastTick;
	};

}

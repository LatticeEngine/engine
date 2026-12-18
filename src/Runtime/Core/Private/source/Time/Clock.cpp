#include "Time/Clock.h"

namespace lattice::core {
	Clock::Clock() noexcept
		: _start(SteadyClock::now()), _lastTick(_start)
	{
	}

	double Clock::tick() noexcept
	{
		// One read of the clock: the time between two reads would be lost, from this tick and the next.
		const TimePoint now = SteadyClock::now();
		// duration<double> is in seconds and keeps the fraction (duration_cast<seconds> would truncate 16 ms to 0).
		const double seconds = std::chrono::duration<double>(now - _lastTick).count();
		_lastTick = now;
		return seconds;
	}

	double Clock::elapsed() const noexcept
	{
		return std::chrono::duration<double>(SteadyClock::now() - _start).count();
	}

	void Clock::reset() noexcept
	{
		_start = SteadyClock::now();
		_lastTick = _start;
	}

}
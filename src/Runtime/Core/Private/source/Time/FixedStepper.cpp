#include "Time/FixedStepper.h"

#include "LatticeAssert.h"

#include <cmath>

namespace lattice::core {

	FixedStepper::FixedStepper(double step, int maxStepsPerFrame) noexcept
		: _step(step), _maxStepsPerFrame(maxStepsPerFrame)
	{
		// step == 0 would loop forever in advance(); a limit of 0 would never run a step.
		LATTICE_ASSERT(step > 0.0, Core, "FixedStepper step must be positive");
		LATTICE_ASSERT(maxStepsPerFrame >= 1, Core, "FixedStepper must allow at least one step per frame");
	}

	int FixedStepper::advance(double deltaTime) noexcept
	{
		// Only the last advance counts.
		_droppedTime = 0.0;

		// A negative delta counts as 0 (a ternary: Windows' max macro breaks std::max).
		_accumulator += deltaTime > 0.0 ? deltaTime : 0.0;

		// Remove whole steps one by one: subtracting the same step keeps the accumulator exact
		// when the delta is the step, so it never drifts.
		int steps = 0;
		while (_accumulator >= _step && steps < _maxStepsPerFrame) {
			_accumulator -= _step;
			++steps;
		}

		// Still a whole step or more: the limit was reached (the "spiral of death").
		// Keep the step that had begun, so alpha() stays meaningful; drop the whole ones.
		if (_accumulator >= _step) {
			const double kept = std::fmod(_accumulator, _step);
			_droppedTime = _accumulator - kept;
			_accumulator = kept;
		}

		return steps;
	}

	double FixedStepper::alpha() const noexcept
	{
		// The accumulator is always below one step after advance(), so alpha is in [0, 1).
		return _accumulator / _step;
	}

	double FixedStepper::accumulator() const noexcept
	{
		return _accumulator;
	}

	double FixedStepper::droppedTime() const noexcept
	{
		return _droppedTime;
	}

	double FixedStepper::step() const noexcept
	{
		return _step;
	}

	int FixedStepper::maxStepsPerFrame() const noexcept
	{
		return _maxStepsPerFrame;
	}

	void FixedStepper::reset() noexcept
	{
		_accumulator = 0.0;
		_droppedTime = 0.0;
	}

}

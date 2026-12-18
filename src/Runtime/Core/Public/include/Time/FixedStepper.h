#pragma once

/// @file
/// FixedStepper: the fixed time step accumulator (ADR-0013, section 7).

namespace lattice::core {

	/// Turns variable frame times into a whole number of fixed steps, at most maxStepsPerFrame.
	///
	/// The accumulator of "Fix Your Timestep!" (Glenn Fiedler). Beyond the limit, whole steps are
	/// dropped rather than run late, so that a slow frame does not make the next ones slower
	/// (the "spiral of death"): the game slows down instead of freezing.
	///
	/// Pure arithmetic: it reads no clock and does not log (the application logs dropped time).
	class FixedStepper
	{
	public:
		/// @param step Duration of a fixed step, in seconds.
		/// @param maxStepsPerFrame The most steps advance() returns in one frame.
		/// @pre `step > 0` and `maxStepsPerFrame >= 1`.
		FixedStepper(double step, int maxStepsPerFrame) noexcept;

		/// Adds `deltaTime` and returns the fixed steps to run this frame, at most maxStepsPerFrame().
		///
		/// A negative `deltaTime` counts as 0. Beyond the limit, whole steps are dropped
		/// (droppedTime()); the step that had begun is kept, so that alpha() stays meaningful.
		/// @note Not `[[nodiscard]]`: feeding time without running the steps is legitimate
		///       (a loading).
		int advance(double deltaTime) noexcept;

		/// accumulator() / step(), in [0, 1): how far we are between two fixed steps.
		[[nodiscard]] double alpha() const noexcept;
		/// Seconds waiting for the next step, always less than step().
		[[nodiscard]] double accumulator() const noexcept;
		/// Seconds dropped by the last advance(), 0 if none.
		[[nodiscard]] double droppedTime() const noexcept;
		/// Duration of a fixed step, in seconds.
		[[nodiscard]] double step() const noexcept;
		/// The most steps advance() returns in one frame.
		[[nodiscard]] int maxStepsPerFrame() const noexcept;

		/// Empties the accumulator and forgets the dropped time (after a loading, a pause).
		void reset() noexcept;

	private:
		// Not const: a const member would forbid assigning a FixedStepper (Application may replace it).
		double _step;
		int _maxStepsPerFrame;

		double _accumulator = 0.0;
		double _droppedTime = 0.0;
	};

}

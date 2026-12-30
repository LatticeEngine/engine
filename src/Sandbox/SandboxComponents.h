#pragma once

/// @file
/// The components of the sandbox that a scene file can hold (ADR-0029, section 3): what moves its objects and its camera.

#include <tuple>

#include "Math/MathsGeneral.h"
#include "Math/Vector.h"
#include "Scene/Component.h"
#include "Scene/Transform.h"

namespace lattice::platform {
	class Input;
}

namespace lattice::scene {
	class ComponentTypes;
	class Fields;
}

namespace sandbox {
	/// Something that moves at each fixed step, drawn smoothly between two (ADR-0021, section 11).
	class Motion : public lattice::scene::Component {
	public:
		using Requires = std::tuple<lattice::scene::Transform>;

		/// The shortest cycle, in seconds: a file can say 0.
		static constexpr float kShortestPeriod = 0.01f;

		Motion() = default;
		/// @param period how long a whole cycle takes, in seconds.
		explicit Motion(float period) : _period(period) {}

		void onAttach() override;
		void fixedUpdate(float fixedDeltaTime) override;
		/// Its period, and where it is in the cycle: a scene that is opened goes on from there. Those that have more call it first.
		void describe(lattice::scene::Fields& fields) override;

	protected:
		/// angle goes from 0 to a whole turn during a cycle.
		virtual void move(lattice::scene::Transform& transform, float angle) = 0;

	private:
		float _period = 10.0f;
		float _angle = 0.0f;
	};

	/// Turns on itself.
	class Spin final : public Motion {
	public:
		using Motion::Motion;

	protected:
		void move(lattice::scene::Transform& transform, float angle) override;
	};

	/// Rolls forwards, like a wheel.
	class Roll final : public Motion {
	public:
		using Motion::Motion;

	protected:
		void move(lattice::scene::Transform& transform, float angle) override;
	};

	/// Goes around a point, on a flat ellipse.
	class GoAround final : public Motion {
	public:
		GoAround() = default;
		GoAround(float period, const lattice::math::Vec3& center, float radiusX, float radiusZ)
			: Motion(period), _center(center), _radiusX(radiusX), _radiusZ(radiusZ) {}

		void describe(lattice::scene::Fields& fields) override;

	protected:
		void move(lattice::scene::Transform& transform, float angle) override;

	private:
		lattice::math::Vec3 _center{ 0.0f, 0.0f, 0.0f };
		float _radiusX = 1.0f;
		float _radiusZ = 1.0f;
	};

	/// Drives around the middle of the scene, facing where it goes.
	class Drive final : public Motion {
	public:
		Drive() = default;
		Drive(float period, float radius) : Motion(period), _radius(radius) {}

		void describe(lattice::scene::Fields& fields) override;

	protected:
		void move(lattice::scene::Transform& transform, float angle) override;

	private:
		float _radius = 1.0f;
	};

	/// Looks from one side to the other. Angles in radians.
	class Sweep final : public Motion {
	public:
		Sweep() = default;
		Sweep(float period, float pitch, float yaw, float width) : Motion(period), _pitch(pitch), _yaw(yaw), _width(width) {}

		void describe(lattice::scene::Fields& fields) override;

	protected:
		void move(lattice::scene::Transform& transform, float angle) override;

	private:
		float _pitch = 0.0f;
		float _yaw = 0.0f;
		float _width = lattice::math::toRadians(25.0f);
	};

	/// Turns the camera around the scene: slowly by itself, until the mouse takes over. It reads the Input of its scene
	/// (Scene::addSystem); without one, it only turns by itself.
	class Orbit final : public lattice::scene::Component {
	public:
		using Requires = std::tuple<lattice::scene::Transform>;

		void onEnable() override;
		void update(float deltaTime) override;
		/// Where it starts from.
		void describe(lattice::scene::Fields& fields) override;

	private:
		static constexpr float kRadiansPerPixel = 0.005f;
		static constexpr float kSecondsPerTurn = 45.0f;
		static constexpr float kLowest = lattice::math::toRadians(3.0f);	// above the floor
		static constexpr float kHighest = lattice::math::toRadians(85.0f);
		static constexpr float kClosest = 2.5f;
		static constexpr float kFarthest = 15.0f;

		const lattice::platform::Input* _input = nullptr;	// null in a scene without one
		bool _byItself = true;
		float _yaw = 0.0f;
		float _pitch = lattice::math::toRadians(12.0f);
		float _distance = 6.5f;
	};

	/// Adds Spin, Roll, GoAround, Drive, Sweep and Orbit.
	void registerComponents(lattice::scene::ComponentTypes& types);
}

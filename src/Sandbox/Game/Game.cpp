#include <cmath>
#include <numbers>
#include <tuple>

#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "Scene/Component.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Node.h"
#include "Scene/Transform.h"

// The game of lattice_app_live, a DLL that is loaded again each time it is compiled (ADR-0029, section 9). While the program runs:
//
//   cmake --build build --config Debug --target lattice_sandbox_game

namespace {
	constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;

	// Turns on itself.
	class Spin final : public lattice::scene::Component {
	public:
		using Requires = std::tuple<lattice::scene::Transform>;

		void onAttach() override { node().transform()->setInterpolated(true); }

		void fixedUpdate(float fixedDeltaTime) override
		{
			_angle = std::fmod(_angle + fixedDeltaTime * kRadiansPerSecond, kTurn);
			node().transform()->setRotation(lattice::math::Quat::fromAxisAngle(lattice::math::Vec3::UNIT_Y, _angle));
		}

	private:
		static constexpr float kRadiansPerSecond = kTurn / 12.0f;	// a minus sign turns it the other way

		float _angle = 0.0f;
	};
}

extern "C" __declspec(dllexport) void latticeRegisterComponents(lattice::scene::ComponentTypes& types)
{
	types.add<Spin>("Spin");
}

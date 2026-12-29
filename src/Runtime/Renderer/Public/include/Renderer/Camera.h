#pragma once

/// @file
/// Camera: the component that says from where the scene is seen (ADR-0021).

#include <cstdint>
#include <optional>
#include <tuple>

#include "Math/MathsGeneral.h"
#include "Math/Matrix.h"
#include "Scene/Component.h"
#include "Scene/Transform.h"

namespace lattice::renderer {
	class Renderer;

	/// Who chooses the exposure of a Camera (ADR-0022, section 8).
	enum class ExposureMode : std::uint8_t {
		Manual = 0,		///< Camera::setExposure: the same light always looks the same
		Automatic = 1	///< the brightness of the image, as the eye gets used to it
	};

	/// How the edges of the objects are smoothed (ADR-0023).
	enum class AntiAliasing : std::uint8_t {
		None = 0,		///< not at all: each image stands alone
		Temporal = 1	///< each image is blended with the previous ones, which also hides the grain of effects made with few samples
	};

	/// Shows the scene from its node, looking along the +Z axis of the node, +Y up (ADR-0007). The
	/// scale of the node is ignored.
	///
	/// While its node is active, it is known by the Renderer of its scene (Scene::addSystem), if there
	/// is one. With several cameras, the one with the highest priority is used; among equals, the one
	/// enabled first.
	class Camera final : public scene::Component {
	public:
		/// Added with it if the node has none.
		using Requires = std::tuple<scene::Transform>;

		/// @name Settings
		/// @{

		/// Vertical field of view, in radians; 60 degrees by default.
		[[nodiscard]] float fieldOfView() const noexcept { return _fieldOfView; }
		/// @pre `0 < radians < pi`.
		void setFieldOfView(float radians) noexcept;

		/// Nothing closer is drawn; 0.1 metre by default.
		[[nodiscard]] float nearPlane() const noexcept { return _near; }
		/// Nothing farther is drawn; 1000 metres by default.
		[[nodiscard]] float farPlane() const noexcept { return _far; }
		/// Both distances, in metres.
		/// @pre `0 < nearDistance < farDistance`.
		void setClipPlanes(float nearDistance, float farDistance) noexcept;

		/// How much light the camera lets in, in EV100, as on a real one: about 15 in full sun, 12 under
		/// clouds, 5 to 8 indoors, 0 at night. One more makes the image half as bright. 15 by default.
		/// In the Automatic mode, it is only used until the first measure.
		[[nodiscard]] float exposure() const noexcept { return _exposure; }
		/// Any finite value; takes effect at the next frame drawn.
		void setExposure(float ev100) noexcept;
		/// What light is multiplied by to give a colour: 1 / (1.2 * 2^EV100), from currentExposure().
		[[nodiscard]] float exposureFactor() const noexcept;

		/// Manual by default.
		[[nodiscard]] ExposureMode exposureMode() const noexcept { return _exposureMode; }
		/// In the Automatic mode, the Renderer measures the brightness of each image, without the
		/// background if there is no Sky, and the exposure follows it two or three frames later. Going to this mode is like
		/// resetExposure().
		void setExposureMode(ExposureMode mode) noexcept;
		/// The automatic exposure never leaves these limits, in EV100: a night stays dark. 0 and 16 by
		/// default.
		/// @pre both finite, `minEv <= maxEv`.
		void setExposureLimits(float minEv, float maxEv) noexcept;
		/// Makes the automatic image brighter above 0, darker below: 1 is twice as bright. 0 by default.
		void setExposureCompensation(float ev) noexcept;
		/// How fast the automatic exposure moves when the image gets brighter, and when it gets darker, in
		/// EV per second. 3 and 1 by default: the eye gets used to light faster than to darkness.
		/// @pre both finite and above 0.
		void setExposureSpeed(float toBright, float toDark) noexcept;
		/// The next image measured gives the automatic exposure at once, without moving slowly. Call it when
		/// the camera jumps to another place. Until then, the exposure does not move.
		void resetExposure() noexcept;
		/// The EV100 used to draw: exposure(), or the automatic one.
		[[nodiscard]] float currentExposure() const noexcept;

		/// Temporal by default.
		[[nodiscard]] AntiAliasing antiAliasing() const noexcept { return _antiAliasing; }
		/// Takes effect at the next frame drawn. With None, the render scale and the sharpness are not used:
		/// the same scene always gives the same image.
		void setAntiAliasing(AntiAliasing mode) noexcept { _antiAliasing = mode; }

		/// The size the scene is drawn at, compared to the one of the window, on each side. 1 by default.
		[[nodiscard]] float renderScale() const noexcept { return _renderScale; }
		/// Below 1, the scene has fewer pixels to light, and the temporal anti-aliasing finds the details again
		/// from the previous images: 0.67 is less than half of the pixels, and 0.5 a quarter.
		/// @pre `0.5 <= scale <= 1`.
		void setRenderScale(float scale) noexcept;

		/// Makes up for the slight blur of the temporal anti-aliasing. 0.3 by default.
		[[nodiscard]] float sharpness() const noexcept { return _sharpness; }
		/// 0 leaves the image as it is.
		/// @pre `0 <= sharpness <= 1`.
		void setSharpness(float sharpness) noexcept;

		/// The next image is not blended with the previous ones. Call it when the camera jumps to another place,
		/// with resetExposure() if the light is not the same there.
		void resetHistory() noexcept { ++_historyVersion; }

		/// The camera with the highest one is used; 0 by default.
		[[nodiscard]] int priority() const noexcept { return _priority; }
		/// Takes effect at the next frame drawn.
		void setPriority(int priority) noexcept { _priority = priority; }

		/// @}

		/// @name Matrices
		/// @{

		/// From the world to the space of the camera.
		/// @param alpha position between the last two fixed steps, if its Transform is interpolated.
		[[nodiscard]] math::Mat4 viewMatrix(float alpha = 1.0f) const;
		/// From the space of the camera to the screen.
		/// @param aspect width / height of the image.
		[[nodiscard]] math::Mat4 projectionMatrix(float aspect) const noexcept;

		/// @}

		/// @name Component
		/// @{

		/// Makes itself known by the Renderer of the scene.
		void onEnable() override;
		/// The Renderer forgets it.
		void onDisable() override;
		/// All its settings, except the exposure mode and the anti-aliasing.
		void describe(scene::Fields& fields) override;

		/// @}

	private:
		friend class Renderer;
		// One step of the automatic exposure; nothing in the Manual mode. measured is the brightness of an
		// image, in EV100, if there is a new one.
		void adaptExposure(std::optional<float> measured, float seconds) noexcept;

		float _fieldOfView = math::toRadians(60.0f);
		float _near = 0.1f;
		float _far = 1000.0f;
		float _exposure = 15.0f;	// EV100
		ExposureMode _exposureMode = ExposureMode::Manual;
		float _minExposure = 0.0f;
		float _maxExposure = 16.0f;
		float _compensation = 0.0f;
		float _speedToBright = 3.0f;
		float _speedToDark = 1.0f;
		std::optional<float> _measured;		// the last measure since resetExposure()
		std::optional<float> _adapted;		// the automatic exposure; empty before the first measure
		bool _adaptAtOnce = true;			// the next measure is applied without moving slowly
		std::uint32_t _exposureVersion = 0;	// changed by resetExposure(): the Renderer ignores older images
		AntiAliasing _antiAliasing = AntiAliasing::Temporal;
		float _renderScale = 1.0f;
		float _sharpness = 0.3f;
		std::uint32_t _historyVersion = 0;	// changed by resetHistory(): the Renderer then forgets the previous images
		int _priority = 0;
		Renderer* _renderer = nullptr;	// the one that knows it; null while disabled
	};
}

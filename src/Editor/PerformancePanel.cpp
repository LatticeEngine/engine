#include "PerformancePanel.h"

#include <algorithm>
#include <format>
#include <string>

#include "EditorStyle.h"
#include "Renderer/Renderer.h"
#include "UI/Canvas.h"
#include "UI/DrawList.h"
#include "UI/Stack.h"
#include "UI/Text.h"

namespace lattice::editor {
	// The last frames, one bar each, the last one on the right. A line at 60 frames per second.
	class PerformancePanel::Bars final : public ui::Widget {
	public:
		void add(float milliseconds)
		{
			_times[_next] = milliseconds;
			_next = (_next + 1) % kCount;
		}

	protected:
		void onDraw(const ui::Canvas& canvas) override
		{
			constexpr float kHighest = 40.0f;	// ms: the whole height
			const ui::Rect& place = rect();
			canvas.list.addRect(place, grey(0.08f));
			const float width = place.width / static_cast<float>(kCount);
			for (std::size_t i = 0; i < kCount; ++i)
			{
				const float time = _times[(_next + i) % kCount];
				const float height = std::min(time / kHighest, 1.0f) * place.height;
				const math::Vec4 color = time > 1000.0f / 30.0f ? math::srgbToLinear(math::Vec4(0.90f, 0.35f, 0.30f, 1.0f))
					: time > 1000.0f / 50.0f ? math::srgbToLinear(math::Vec4(0.90f, 0.70f, 0.25f, 1.0f)) : math::srgbToLinear(math::Vec4(0.35f, 0.75f, 0.45f, 1.0f));
				canvas.list.addRect({ place.x + static_cast<float>(i) * width, place.y + place.height - height, std::max(width - 1.0f, 1.0f), height }, color);
			}
			const float line = place.y + place.height * (1.0f - 1000.0f / 60.0f / kHighest);
			canvas.list.addRect({ place.x, line, place.width, 1.0f }, math::Vec4(1.0f, 1.0f, 1.0f, 0.3f));
		}

	private:
		static constexpr std::size_t kCount = 180;
		std::array<float, kCount> _times{};
		std::size_t _next{ 0 };	// where the next one goes: the oldest
	};

	PerformancePanel::PerformancePanel(const ui::Font& font)
	{
		auto& column = addChild<ui::Column>(ui::StackSpace{ .padding = 8.0f, .between = 6.0f });
		_times = &column.addChild<ui::Text>(font, "", textStyle());
		_drawn = &column.addChild<ui::Text>(font, "", textStyle(0.7f));
		_shadows = &column.addChild<ui::Text>(font, "", textStyle(0.7f));
		_bars = &column.addChild<Bars>();
		_bars->setFilling(true);
	}

	void PerformancePanel::update(float deltaTime, const renderer::RenderStats& stats, std::size_t pageCount)
	{
		_bars->add(deltaTime * 1000.0f);
		_elapsed += deltaTime;
		_slowest = std::max(_slowest, deltaTime);
		++_frames;
		if (_elapsed < kPeriod)
			return;
		_average = _elapsed / static_cast<float>(_frames) * 1000.0f;
		_longest = _slowest * 1000.0f;
		_elapsed = 0.0f;
		_slowest = 0.0f;
		_frames = 0;

		_times->setText(std::format("{:.0f} FPS     {:.1f} ms per frame, {:.1f} ms for the longest", 1000.0f / std::max(_average, 0.001f), _average, _longest));
		_drawn->setText(std::format("{} objects, {} draws, {} lights     {} changes of surface, {} of material", stats.objects, stats.draws, stats.localLights,
			stats.pipelineChanges, stats.materialChanges));
		_shadows->setText(std::format("{} shadow pages of {}{}", stats.shadowPages, pageCount,
			stats.shadowCoarser > 0 ? std::format(", divided {} times by 2: the pool is too small", stats.shadowCoarser) : std::string()));
	}
}

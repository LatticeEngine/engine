#pragma once

/// @file
/// MaterialPreview: a sphere with a material (ADR-0029, section 8).

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include "RHI/Format.h"
#include "RHI/Handle.h"
#include "UI/Widget.h"

namespace lattice::asset {
	struct MaterialData;
}

namespace lattice::rhi {
	class CommandList;
	class Device;
}

namespace lattice::editor {
	/// Draws a sphere under a sun and a sky, with one material.
	///
	/// It has its own Renderer, made the first time that it is seen: the lights of the scene do not reach it, and it does not appear
	/// in the scene.
	class MaterialPreview final : public ui::Widget {
	public:
		/// @param device must outlive it.
		/// @param format of the image: RendererDesc::targetFormat.
		/// @param assets the folder of the assets.
		MaterialPreview(rhi::Device& device, rhi::Format format, std::filesystem::path assets);
		~MaterialPreview() override;

		/// The material to show: a .lmaterial file. Empty: none. Reads the file again if it is the same.
		void show(std::string material);
		/// Other values, without the file: see asset::AssetManager::updateMaterial.
		void update(const asset::MaterialData& data);

		/// Draws the image, at the size that the widget had in the last frame. Nothing if it is not shown.
		/// @param commandList open.
		void render(rhi::CommandList& commandList, float deltaTime);
		/// Null before the first render().
		[[nodiscard]] rhi::TextureHandle texture() const noexcept { return _texture; }

	protected:
		math::Vec2 onMeasure() override { return { 0.0f, 200.0f }; }
		void onDraw(const ui::Canvas& canvas) override;

	private:
		struct World;	// the renderer, the assets and the scene

		bool resize();

		rhi::Device& _device;
		rhi::Format _format;
		std::filesystem::path _assets;
		std::string _material;
		std::unique_ptr<World> _world;
		rhi::TextureHandle _texture;
		std::uint32_t _width{ 0 };
		std::uint32_t _height{ 0 };
		bool _isNew{ false };	// never drawn into
	};
}

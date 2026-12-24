#pragma once

/// @file
/// DescriptorHeaps: the heaps shaders find their textures and samplers in (ADR-0020, section 7).

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "D3D12/Sampler.h"
#include "RHI/Device.h"

namespace lattice::d3d12 {
	/// Holds the views of the sampled textures, and builds the descriptor tables a draw reads.
	///
	/// A view tells a shader how to read a texture. Each texture gets one when it is created, in a
	/// heap only the CPU uses. A shader reads its views side by side, as a table: textureTable()
	/// copies them so into a second heap, which the GPU sees. That heap has one part per frame in
	/// flight, written from its start again by beginFrame().
	///
	/// Samplers have a heap of their own. A game combines them in a few ways only: samplerTable()
	/// keeps every table it made, and gives it again for the same samplers in the same order.
	class DescriptorHeaps {
	public:
		/// How many sampled textures can exist at once. One more makes createTexture fail.
		static constexpr std::uint32_t kMaxTextures = 4096;
		/// How many places the texture tables of one frame can take in all.
		static constexpr std::uint32_t kTablePlacesPerFrame = 16384;
		/// How many places the sampler tables can take in all: the limit of D3D12.
		static constexpr std::uint32_t kSamplerPlaces = D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE;

		/// Creates the three heaps. nullptr on failure; the reason is in the log. device must outlive
		/// the result.
		[[nodiscard]] static std::unique_ptr<DescriptorHeaps> create(ID3D12Device& device);

		DescriptorHeaps(const DescriptorHeaps&) = delete;
		DescriptorHeaps& operator=(const DescriptorHeaps&) = delete;

		/// Creates a view of the whole texture, all levels, in its own format. ptr 0 if kMaxTextures
		/// views exist already; the caller logs why.
		[[nodiscard]] D3D12_CPU_DESCRIPTOR_HANDLE addView(ID3D12Resource& texture);
		/// Gives the place of a view back. Tables hold copies: they stay as they are.
		void removeView(D3D12_CPU_DESCRIPTOR_HANDLE view);

		/// Forgets the texture tables of frameIndex, the slot of the frame that starts. The GPU must
		/// be done with the last frame of that slot.
		void beginFrame(std::uint32_t frameIndex) noexcept;
		/// A table of copies of views, valid for this frame. A view with ptr 0 gives a null view: a
		/// shader reads zeros there. Nothing, after an error in the log, if the frame has no place left.
		[[nodiscard]] std::optional<D3D12_GPU_DESCRIPTOR_HANDLE> textureTable(std::span<const D3D12_CPU_DESCRIPTOR_HANDLE> views);

		/// The table of these samplers, in this order, created the first time. It stays valid as long
		/// as the heaps. Nothing, after an error in the log, if the heap has no place left.
		[[nodiscard]] std::optional<D3D12_GPU_DESCRIPTOR_HANDLE> samplerTable(std::span<const Sampler> samplers);

		/// Sets the heaps on list, which needs them before any table.
		void bind(ID3D12GraphicsCommandList& list) const;

	private:
		// A table of samplers already made, and what it was made for.
		struct SamplerTable {
			std::vector<rhi::SamplerDesc> samplers;
			D3D12_GPU_DESCRIPTOR_HANDLE gpu{};
		};

		DescriptorHeaps() = default;

		// The view at a place of a heap: places are a fixed number of bytes apart, which depends on
		// the GPU.
		static D3D12_CPU_DESCRIPTOR_HANDLE cpuAt(ID3D12DescriptorHeap& heap, std::uint32_t place, std::uint32_t placeSize) noexcept;
		static D3D12_GPU_DESCRIPTOR_HANDLE gpuAt(ID3D12DescriptorHeap& heap, std::uint32_t place, std::uint32_t placeSize) noexcept;

		ID3D12Device* _device{ nullptr };
		std::uint32_t _viewSize{ 0 };		// bytes between two places of the heaps of views
		std::uint32_t _samplerSize{ 0 };	// the same for the heap of samplers

		// The views of the textures, seen by the CPU only. The last place holds the null view.
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> _views;
		std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> _freeViews;
		D3D12_CPU_DESCRIPTOR_HANDLE _nullView{};

		// The texture tables, seen by the GPU: kTablePlacesPerFrame places for each frame in flight.
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> _tables;
		std::uint32_t _frameStart{ 0 };		// the first place of the current frame
		std::uint32_t _frameUsed{ 0 };		// how many of its places are taken

		// The sampler tables, seen by the GPU, one after the other.
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> _samplers;
		std::uint32_t _samplersUsed{ 0 };
		std::vector<SamplerTable> _samplerTables;
	};
}

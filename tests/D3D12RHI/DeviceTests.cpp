#include <gtest/gtest.h>

#include <cstdint>
#include <array>
#include <memory>
#include <string_view>
#include <type_traits>
#include <utility>

#include <wrl/client.h>

#include "D3D12/Device.h"
#include "RHI/CommandList.h"
#include "RHI/Backend.h"
#include "RHI/Device.h"

// ADR-0016, step 2: the D3D12 device. Adapter choice, device, queue, fence, debug layer (in debug
// builds), the GPU name.
//
//   d3d12::Device::create() -> unique_ptr or nullptr, backend(), adapterName(), destructor
//
// These tests need an adapter that runs Direct3D 12 at feature level 12_0. A machine without a GPU
// (a CI runner) still has one, the Microsoft Basic Render Driver, which renders on the CPU: the
// tests run there too. Without any adapter, they are skipped.

namespace {
	using lattice::d3d12::Device;
	using lattice::rhi::Backend;

	// The device, or a skipped test when the machine cannot create one.
#define LATTICE_CREATE_D3D12_DEVICE(name)                                                   \
	const std::unique_ptr<Device> name = Device::create();                                  \
	if (name == nullptr) GTEST_SKIP() << "no GPU running Direct3D 12 on this machine"

	// Microsoft's vendor id: the Basic Render Driver and WARP, which render on the CPU.
	constexpr UINT kMicrosoftVendorId = 0x1414;

	// Whether the machine has a hardware GPU that runs Direct3D 12 at feature level 12_0, asked
	// to DXGI directly, without going through Device.
	bool hasHardwareGpu()
	{
		Microsoft::WRL::ComPtr<IDXGIFactory6> factory;
		if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))))
			return false;
		Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
		for (UINT index = 0; factory->EnumAdapters1(index, &adapter) != DXGI_ERROR_NOT_FOUND; ++index) {
			DXGI_ADAPTER_DESC1 desc{};
			if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) || desc.VendorId == kMicrosoftVendorId)
				continue;
			if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, __uuidof(ID3D12Device), nullptr)))
				return true;
		}
		return false;
	}
}

TEST(D3D12Device, IsAnRHIDevice)
{
	static_assert(std::is_base_of_v<lattice::rhi::Device, Device>);
	static_assert(!std::is_copy_constructible_v<Device>);
}

TEST(D3D12Device, CreateGivesADevice)
{
	LATTICE_CREATE_D3D12_DEVICE(device);
	EXPECT_NE(device, nullptr);
}

TEST(D3D12Device, ItsBackendIsD3D12)
{
	LATTICE_CREATE_D3D12_DEVICE(device);
	EXPECT_EQ(device->backend(), Backend::D3D12);
}

TEST(D3D12Device, ItsBackendIsD3D12ThroughTheRHIInterface)
{
	LATTICE_CREATE_D3D12_DEVICE(device);
	const lattice::rhi::Device& rhiDevice = *device;
	EXPECT_EQ(rhiDevice.backend(), Backend::D3D12);
}

TEST(D3D12Device, ItKnowsTheNameOfItsGPU)
{
	LATTICE_CREATE_D3D12_DEVICE(device);
	EXPECT_FALSE(device->adapterName().empty());
	EXPECT_NE(device->adapterName(), "Unknown adapter");
}

TEST(D3D12Device, TheGPUNameHasNoTrailingNullCharacter)
{
	// The UTF-16 to UTF-8 conversion counts the final '\0': it must not end up in the name.
	LATTICE_CREATE_D3D12_DEVICE(device);
	const std::string_view name = device->adapterName();
	ASSERT_FALSE(name.empty());
	EXPECT_EQ(name.find('\0'), std::string_view::npos);
}

TEST(D3D12Device, TheGPUIsNotTheSoftwareAdapter)
{
	// A machine without a GPU (a CI runner) still exposes the Microsoft Basic Render Driver. It
	// does not carry DXGI_ADAPTER_FLAG_SOFTWARE, so the device runs on it there, and the other
	// tests really run. Where a GPU exists, the device must pick it over the CPU renderer.
	if (!hasHardwareGpu())
		GTEST_SKIP() << "no hardware GPU on this machine: the CPU renderer is the only choice";
	LATTICE_CREATE_D3D12_DEVICE(device);
	EXPECT_EQ(device->adapterName().find("Microsoft Basic Render Driver"), std::string_view::npos);
}

TEST(D3D12Device, CanBeDestroyedThroughTheRHIInterface)
{
	// The virtual destructor: deleting through rhi::Device runs the D3D12 destructor
	// (waitIdle, CloseHandle). Leaks or a hang would show here.
	std::unique_ptr<Device> device = Device::create();
	if (device == nullptr) GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
	std::unique_ptr<lattice::rhi::Device> rhiDevice = std::move(device);
	rhiDevice.reset();
	SUCCEED();
}

TEST(D3D12Device, CanBeCreatedAndDestroyedSeveralTimes)
{
	for (int i = 0; i < 3; ++i) {
		LATTICE_CREATE_D3D12_DEVICE(device);
		EXPECT_EQ(device->backend(), Backend::D3D12);
	}
}

TEST(D3D12Device, TwoDevicesCanLiveAtTheSameTime)
{
	LATTICE_CREATE_D3D12_DEVICE(first);
	const std::unique_ptr<Device> second = Device::create();
	ASSERT_NE(second, nullptr);
	EXPECT_EQ(first->adapterName(), second->adapterName());
}

TEST(D3D12Device, TheSlotsTakeTurnsAtEachEndOfFrame)
{
	LATTICE_CREATE_D3D12_DEVICE(device);
	for (std::uint32_t frame = 0; frame < 5; ++frame) {
		EXPECT_EQ(device->frameIndex(), frame % lattice::rhi::kFramesInFlight);	// 0 first
		device->beginFrame();
		device->endFrame();
	}
}

TEST(D3D12Device, ThePagesOfTheConstantsAreRecycled)
{
	LATTICE_CREATE_D3D12_DEVICE(device);
	const std::unique_ptr<lattice::rhi::CommandList> list = device->createCommandList();
	ASSERT_NE(list, nullptr);
	for (int i = 0; i < 10; ++i) {
		device->beginFrame();
		list->begin();
		list->setConstants(0, std::array<float, 4>{});
		list->end();
		device->submit(*list);
		device->endFrame();
	}
	EXPECT_LE(device->constants().pageCount(), lattice::rhi::kFramesInFlight + 1);
	device->waitIdle();
}

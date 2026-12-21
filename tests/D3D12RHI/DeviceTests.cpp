#include <gtest/gtest.h>

#include <memory>
#include <string_view>
#include <type_traits>
#include <utility>

#include "D3D12/Device.h"
#include "RHI/Backend.h"
#include "RHI/Device.h"

// ADR-0016, step 2: the D3D12 device. Adapter choice, device, queue, fence, debug layer (in debug
// builds), the GPU name.
//
//   d3d12::Device::create() -> unique_ptr or nullptr, backend(), adapterName(), destructor
//
// These tests need a GPU that runs Direct3D 12 at feature level 12_0. On a machine without one
// (CI), they are skipped.

namespace {
	using lattice::d3d12::Device;
	using lattice::rhi::Backend;

	// The device, or a skipped test when the machine cannot create one.
#define LATTICE_CREATE_D3D12_DEVICE(name)                                                   \
	const std::unique_ptr<Device> name = Device::create();                                  \
	if (name == nullptr) GTEST_SKIP() << "no GPU running Direct3D 12 on this machine"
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

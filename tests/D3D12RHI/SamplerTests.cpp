#include <gtest/gtest.h>

#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "RHI/Device.h"
#include "RHI/Sampler.h"

// ADR-0020, step 5: samplers.
//
//   device.createSampler(desc)     the same description gives the same handle
//
// What they do to a texture is tested with setSampler. These tests need a GPU that runs Direct3D
// 12; on a machine without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::AddressMode;
	using lattice::rhi::Filter;
	using lattice::rhi::SamplerDesc;
	using lattice::rhi::SamplerHandle;

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category category, std::string_view msg, std::string_view) override
		{
			if (category == Category::Renderer && level >= Level::Error)
				_errors.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
	};

	class D3D12Sampler : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));

			device = lattice::d3d12::Device::create();
			if (device == nullptr)
				GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
		}

		void TearDown() override
		{
			device.reset();
			Logger& logger = Logger::getInstance();
			logger.flush();
			for (const std::string& error : errors)
				ADD_FAILURE() << error;
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		// What D3D12 is given for desc.
		D3D12_SAMPLER_DESC native(const SamplerDesc& desc)
		{
			const SamplerHandle handle = device->createSampler(desc);
			EXPECT_FALSE(handle.isNull());
			const lattice::d3d12::Sampler* sampler = device->sampler(handle);
			return sampler != nullptr ? sampler->native : D3D12_SAMPLER_DESC{};
		}

		void expectRefused(const SamplerDesc& desc, std::string_view what = "maxAnisotropy")
		{
			EXPECT_TRUE(device->createSampler(desc).isNull());
			Logger::getInstance().flush();
			ASSERT_EQ(errors.size(), 1u);
			EXPECT_NE(errors[0].find(what), std::string::npos) << errors[0];
			errors.clear();
		}

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
	private:
		Level _previousLevel = Level::Info;
	};
}

TEST_F(D3D12Sampler, TheDefaultIsSmoothAndRepeats)
{
	const D3D12_SAMPLER_DESC desc = native({});
	EXPECT_EQ(desc.Filter, D3D12_FILTER_MIN_MAG_MIP_LINEAR);
	EXPECT_EQ(desc.AddressU, D3D12_TEXTURE_ADDRESS_MODE_WRAP);
	EXPECT_EQ(desc.AddressV, D3D12_TEXTURE_ADDRESS_MODE_WRAP);
	EXPECT_EQ(desc.MinLOD, 0.0f);
	EXPECT_EQ(desc.MaxLOD, D3D12_FLOAT32_MAX);	// 0 would only read the full image
}

TEST_F(D3D12Sampler, EachFilter)
{
	SamplerDesc desc;
	desc.filter = Filter::Nearest;
	desc.mipFilter = Filter::Nearest;
	EXPECT_EQ(native(desc).Filter, D3D12_FILTER_MIN_MAG_MIP_POINT);
	desc.mipFilter = Filter::Linear;
	EXPECT_EQ(native(desc).Filter, D3D12_FILTER_MIN_MAG_POINT_MIP_LINEAR);
	desc.filter = Filter::Linear;
	desc.mipFilter = Filter::Nearest;
	EXPECT_EQ(native(desc).Filter, D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT);
}

TEST_F(D3D12Sampler, EachAddressModeOnItsAxis)
{
	SamplerDesc desc;
	desc.addressU = AddressMode::Clamp;
	desc.addressV = AddressMode::Mirror;
	EXPECT_EQ(native(desc).AddressU, D3D12_TEXTURE_ADDRESS_MODE_CLAMP);
	EXPECT_EQ(native(desc).AddressV, D3D12_TEXTURE_ADDRESS_MODE_MIRROR);
}

TEST_F(D3D12Sampler, Anisotropy)
{
	SamplerDesc desc;
	desc.maxAnisotropy = 16;
	EXPECT_EQ(native(desc).Filter, D3D12_FILTER_ANISOTROPIC);
	EXPECT_EQ(native(desc).MaxAnisotropy, 16u);
}

TEST_F(D3D12Sampler, TheSameDescriptionGivesTheSameHandle)
{
	SamplerDesc sharp;
	sharp.filter = Filter::Nearest;
	const SamplerHandle smooth = device->createSampler({});
	const SamplerHandle first = device->createSampler(sharp);
	EXPECT_EQ(device->createSampler({}), smooth);
	EXPECT_EQ(device->createSampler(sharp), first);
}

TEST_F(D3D12Sampler, EachFieldMakesAnotherSampler)
{
	std::vector<SamplerDesc> descs(7);
	descs[1].filter = Filter::Nearest;
	descs[2].mipFilter = Filter::Nearest;
	descs[3].addressU = AddressMode::Clamp;
	descs[4].addressV = AddressMode::Clamp;
	descs[5].maxAnisotropy = 4;
	descs[6].mipBias = -0.5f;
	std::vector<SamplerHandle> handles;
	for (const SamplerDesc& desc : descs)
		handles.push_back(device->createSampler(desc));
	for (std::size_t i = 0; i < handles.size(); ++i)
		for (std::size_t j = i + 1; j < handles.size(); ++j)
			EXPECT_FALSE(handles[i] == handles[j]) << i << " and " << j;
}

TEST_F(D3D12Sampler, RefusesAnInvalidAnisotropy)
{
	SamplerDesc desc;
	desc.maxAnisotropy = 0;
	expectRefused(desc);
	desc.maxAnisotropy = 17;
	expectRefused(desc);
	desc.maxAnisotropy = 4;
	desc.filter = Filter::Nearest;
	expectRefused(desc);
	desc.filter = Filter::Linear;
	desc.mipFilter = Filter::Nearest;
	expectRefused(desc);
}

TEST_F(D3D12Sampler, TheMipBias)
{
	EXPECT_EQ(native({}).MipLODBias, 0.0f);
	SamplerDesc desc;
	for (const float bias : { -2.0f, -0.25f, 2.0f }) {
		desc.mipBias = bias;
		EXPECT_EQ(native(desc).MipLODBias, bias);
	}
	for (const float bias : { -2.1f, 2.1f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN() }) {
		desc.mipBias = bias;
		expectRefused(desc, "mipBias");
	}
}

TEST_F(D3D12Sampler, ItsDescriptionCanBeReadBack)
{
	SamplerDesc desc;
	desc.addressU = AddressMode::Mirror;
	desc.mipBias = -1.0f;
	const SamplerHandle handle = device->createSampler(desc);
	ASSERT_NE(device->samplerDesc(handle), nullptr);
	EXPECT_EQ(*device->samplerDesc(handle), desc);
	EXPECT_EQ(device->samplerDesc({}), nullptr);
}

TEST_F(D3D12Sampler, ANullHandleHasNoSampler)
{
	EXPECT_EQ(device->sampler({}), nullptr);
}

TEST_F(D3D12Sampler, D3D12AcceptsEveryDescription)
{
	Microsoft::WRL::ComPtr<ID3D12InfoQueue> messages;
	if (FAILED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&messages))))
		GTEST_SKIP() << "no D3D12 debug layer";

	D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
	heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
	heapDesc.NumDescriptors = 1;
	Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap;
	ASSERT_TRUE(SUCCEEDED(device->nativeDevice().CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&heap))));
	messages->ClearStoredMessages();

	const auto create = [&](const SamplerDesc& desc) {
		const D3D12_SAMPLER_DESC d3dDesc = native(desc);
		device->nativeDevice().CreateSampler(&d3dDesc, heap->GetCPUDescriptorHandleForHeapStart());
		EXPECT_EQ(messages->GetNumStoredMessages(), 0u);
	};
	for (const Filter filter : { Filter::Nearest, Filter::Linear })
		for (const Filter mipFilter : { Filter::Nearest, Filter::Linear })
			for (const AddressMode address : { AddressMode::Repeat, AddressMode::Clamp, AddressMode::Mirror })
				create({ filter, mipFilter, address, address, 1 });
	create({ Filter::Linear, Filter::Linear, AddressMode::Repeat, AddressMode::Repeat, 16 });
}

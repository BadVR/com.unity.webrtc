#include "pch.h"

#include <api/video_codecs/video_decoder.h>

#include "Codec/CreateVideoCodecFactory.h"
#include "GraphicsDeviceContainer.h"

namespace unity
{
namespace webrtc
{
    class CreateVideoCodecFactoryTest : public testing::TestWithParam<UnityGfxRenderer>
    {
    public:
        CreateVideoCodecFactoryTest()
            : container_(CreateGraphicsDeviceContainer(GetParam()))
            , device_(container_->device())
        {
            arrayImpl_ = { kInternalImpl, kNvCodecImpl, kAndroidMediaCodecImpl, kVideoToolboxImpl };
        }

    protected:
        void SetUp() override
        {
            if (!device_)
                GTEST_SKIP() << "The graphics driver is not installed on the device.";
        }
        std::unique_ptr<GraphicsDeviceContainer> container_;
        std::vector<std::string> arrayImpl_;
        IGraphicsDevice* device_;
    };

    TEST_P(CreateVideoCodecFactoryTest, CreateVideoEncoderFactory)
    {
        std::map<std::string, std::unique_ptr<VideoEncoderFactory>> factories;
        for (auto impl : arrayImpl_)
        {
            auto factory = CreateVideoEncoderFactory(impl, device_, nullptr);
            if (factory)
                factories.emplace(impl, factory);
        }
        EXPECT_GT(factories.size(), 0);
    }

    TEST_P(CreateVideoCodecFactoryTest, CreateVideoDecoderFactory)
    {
        std::map<std::string, std::unique_ptr<VideoDecoderFactory>> factories;

        for (auto impl : arrayImpl_)
        {
            auto factory = CreateVideoDecoderFactory(impl, device_, nullptr);
            if (factory)
                factories.emplace(impl, factory);
        }
        EXPECT_GT(factories.size(), 0);
    }

    TEST_P(CreateVideoCodecFactoryTest, FindCodecFactory)
    {
        std::map<std::string, std::unique_ptr<VideoEncoderFactory>> factories;
        for (auto impl : arrayImpl_)
        {
            auto factory = CreateVideoEncoderFactory(impl, device_, nullptr);
            if (factory)
                factories.emplace(impl, factory);
        }

        // return nullptr when unknown mimetype
        SdpVideoFormat format("test");
        EXPECT_TRUE(!FindCodecFactory(factories, format));

        // return value when unknown implementation_name
        SdpVideoFormat format2("VP8");
        format.parameters.emplace(kSdpKeyNameCodecImpl, "unknown");
        EXPECT_TRUE(FindCodecFactory(factories, format2));
    }

    TEST_P(CreateVideoCodecFactoryTest, GetSupportedFormatsInFactories)
    {
        std::map<std::string, std::unique_ptr<VideoEncoderFactory>> factories;
        for (auto impl : arrayImpl_)
        {
            auto factory = CreateVideoEncoderFactory(impl, device_, nullptr);
            if (factory)
                factories.emplace(impl, factory);
        }

        std::vector<webrtc::SdpVideoFormat> formats = GetSupportedFormatsInFactories(factories);
        EXPECT_GT(formats.size(), 0);
    }
    INSTANTIATE_TEST_SUITE_P(GfxDevice, CreateVideoCodecFactoryTest, testing::ValuesIn(supportedGfxDevices));

    class FakeVideoDecoder : public VideoDecoder
    {
    public:
        FakeVideoDecoder(const std::string& name, bool works)
            : name_(name)
            , works_(works)
        {
        }
        bool Configure(const Settings& settings) override { return works_; }
        int32_t Decode(const EncodedImage& image, bool missingFrames, int64_t renderTimeMs) override { return 0; }
        int32_t RegisterDecodeCompleteCallback(DecodedImageCallback* callback) override { return 0; }
        int32_t Release() override { return 0; }
        DecoderInfo GetDecoderInfo() const override
        {
            DecoderInfo info;
            info.implementation_name = name_;
            return info;
        }

    private:
        const std::string name_;
        const bool works_;
    };

    enum class FakeBehavior
    {
        Works,
        // The decoder is created but cannot be configured, like MediaCodec when all sessions are taken.
        FailsToStart,
        FailsToCreate,
    };

    class FakeVideoDecoderFactory : public VideoDecoderFactory
    {
    public:
        FakeVideoDecoderFactory(const std::string& name, const std::vector<std::string>& codecs, FakeBehavior behavior)
            : name_(name)
            , behavior_(behavior)
        {
            for (const std::string& codec : codecs)
                formats_.push_back(SdpVideoFormat(codec));
        }
        std::vector<SdpVideoFormat> GetSupportedFormats() const override { return formats_; }
        std::unique_ptr<VideoDecoder> CreateVideoDecoder(const SdpVideoFormat& format) override
        {
            if (behavior_ == FakeBehavior::FailsToCreate)
                return nullptr;
            return std::make_unique<FakeVideoDecoder>(name_, behavior_ == FakeBehavior::Works);
        }

    private:
        const std::string name_;
        const FakeBehavior behavior_;
        std::vector<SdpVideoFormat> formats_;
    };

    // Internal supports VP8 and AV1, MediaCodec supports H264 and AV1.
    static std::map<std::string, std::unique_ptr<VideoDecoderFactory>> CreateFakeDecoderFactories(FakeBehavior hardware)
    {
        std::map<std::string, std::unique_ptr<VideoDecoderFactory>> factories;
        factories.emplace(
            kInternalImpl,
            std::make_unique<FakeVideoDecoderFactory>(
                kInternalImpl, std::vector<std::string> { "VP8", "AV1" }, FakeBehavior::Works));
        factories.emplace(
            kAndroidMediaCodecImpl,
            std::make_unique<FakeVideoDecoderFactory>(
                kAndroidMediaCodecImpl, std::vector<std::string> { "H264", "AV1" }, hardware));
        return factories;
    }

    TEST(FindCodecFactoryTest, PrefersHardware)
    {
        auto factories = CreateFakeDecoderFactories(FakeBehavior::Works);
        VideoDecoderFactory* internal = factories[kInternalImpl].get();
        VideoDecoderFactory* hardware = factories[kAndroidMediaCodecImpl].get();

        EXPECT_EQ(FindCodecFactory(factories, SdpVideoFormat("VP8")), internal);
        EXPECT_EQ(FindCodecFactory(factories, SdpVideoFormat("AV1")), hardware);
        EXPECT_EQ(FindCodecFactory(factories, SdpVideoFormat("VP9")), nullptr);

        // The remote peer decodes in software, which says nothing about this device.
        SdpVideoFormat negotiated("AV1");
        negotiated.parameters.emplace(kSdpKeyNameCodecImpl, kInternalImpl);
        EXPECT_EQ(FindCodecFactory(factories, negotiated), hardware);
    }

    TEST(CreateVideoDecoderWithFallbackTest, UsesHardwareWhenItWorks)
    {
        auto factories = CreateFakeDecoderFactories(FakeBehavior::Works);
        auto decoder = CreateVideoDecoderWithFallback(factories, SdpVideoFormat("AV1"));
        ASSERT_NE(decoder, nullptr);
        EXPECT_TRUE(decoder->Configure(VideoDecoder::Settings()));
        EXPECT_EQ(decoder->GetDecoderInfo().implementation_name, kAndroidMediaCodecImpl);
    }

    TEST(CreateVideoDecoderWithFallbackTest, ContinuesInSoftwareWhenHardwareFails)
    {
        auto factories = CreateFakeDecoderFactories(FakeBehavior::FailsToStart);
        auto decoder = CreateVideoDecoderWithFallback(factories, SdpVideoFormat("AV1"));
        ASSERT_NE(decoder, nullptr);
        EXPECT_TRUE(decoder->Configure(VideoDecoder::Settings()));
        // The wrapper names both, for example "Internal (fallback from: MediaCodec)".
        EXPECT_EQ(decoder->GetDecoderInfo().implementation_name.find(kInternalImpl), 0u);

        // There is no software decoder for H264.
        decoder = CreateVideoDecoderWithFallback(factories, SdpVideoFormat("H264"));
        ASSERT_NE(decoder, nullptr);
        EXPECT_FALSE(decoder->Configure(VideoDecoder::Settings()));
    }

    TEST(CreateVideoDecoderWithFallbackTest, HandlesMissingDecoders)
    {
        auto factories = CreateFakeDecoderFactories(FakeBehavior::FailsToCreate);
        auto decoder = CreateVideoDecoderWithFallback(factories, SdpVideoFormat("AV1"));
        ASSERT_NE(decoder, nullptr);
        EXPECT_EQ(decoder->GetDecoderInfo().implementation_name, kInternalImpl);

        EXPECT_EQ(CreateVideoDecoderWithFallback(factories, SdpVideoFormat("H264")), nullptr);
        EXPECT_EQ(CreateVideoDecoderWithFallback(factories, SdpVideoFormat("VP9")), nullptr);
    }
} // namespace webrtc
} // namespace unity

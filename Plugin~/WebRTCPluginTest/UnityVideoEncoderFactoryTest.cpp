#include "pch.h"

#include <api/make_ref_counted.h>
#include <api/video/i420_buffer.h>
#include <api/video/video_frame.h>
#include <api/video_codecs/video_encoder.h>
#include <modules/video_coding/include/video_error_codes.h>

#include "GraphicsDevice/IGraphicsDevice.h"
#include "GraphicsDeviceContainer.h"
#include "UnityVideoEncoderFactory.h"

namespace unity
{
namespace webrtc
{
    class UnityVideoEncoderFactoryTest : public testing::TestWithParam<UnityGfxRenderer>
    {
    public:
        UnityVideoEncoderFactoryTest()
            : container_(CreateGraphicsDeviceContainer(GetParam()))
            , device_(container_->device())
        {
        }

    protected:
        void SetUp() override
        {
            if (!device_)
                GTEST_SKIP() << "The graphics driver is not installed on the device.";
        }
        std::unique_ptr<GraphicsDeviceContainer> container_;
        IGraphicsDevice* device_;
    };

    TEST_P(UnityVideoEncoderFactoryTest, GetSupportedFormats)
    {
        auto factory = std::make_unique<UnityVideoEncoderFactory>(container_->device(), nullptr);
        auto formats = factory->GetSupportedFormats();
        EXPECT_GT(formats.size(), 0);
    }

    // The encoder must skip a failed I420 conversion even when no Unity profiler is installed.
    class FailedI420Buffer : public VideoFrameBuffer
    {
    public:
        explicit FailedI420Buffer(Type type)
            : type_(type)
        {
        }
        Type type() const override { return type_; }
        int width() const override { return 16; }
        int height() const override { return 16; }
        rtc::scoped_refptr<I420BufferInterface> ToI420() override { return nullptr; }
        const I420BufferInterface* GetI420() const override { return nullptr; }

    private:
        const Type type_;
    };

    class EncodedFrameTypes : public EncodedImageCallback
    {
    public:
        Result OnEncodedImage(const EncodedImage& image, const CodecSpecificInfo*) override
        {
            types.push_back(image._frameType);
            return Result(Result::OK);
        }
        std::vector<VideoFrameType> types;
    };

    static ::webrtc::VideoFrame CreateFrame(rtc::scoped_refptr<VideoFrameBuffer> buffer, uint32_t timestamp)
    {
        return ::webrtc::VideoFrame::Builder().set_video_frame_buffer(buffer).set_timestamp_rtp(timestamp).build();
    }

    class UnityVideoEncoderReadbackTest : public testing::TestWithParam<VideoFrameBuffer::Type>
    {
    };

    TEST_P(UnityVideoEncoderReadbackTest, DropsFailedReadbackWithoutProfiler)
    {
        UnityVideoEncoderFactory factory(nullptr, nullptr);
        auto encoder = factory.CreateVideoEncoder(SdpVideoFormat("VP8"));
        ASSERT_NE(encoder, nullptr);
        auto frame = CreateFrame(rtc::make_ref_counted<FailedI420Buffer>(GetParam()), 0);

        // An error would make libwebrtc switch to another codec.
        EXPECT_EQ(encoder->Encode(frame, nullptr), WEBRTC_VIDEO_CODEC_OK);
    }

    TEST_P(UnityVideoEncoderReadbackTest, RepeatsKeyFrameRequestOfDroppedFrame)
    {
        constexpr int kSize = 64;
        UnityVideoEncoderFactory factory(nullptr, nullptr);
        auto encoder = factory.CreateVideoEncoder(SdpVideoFormat("VP8"));
        ASSERT_NE(encoder, nullptr);

        VideoCodec codec;
        codec.codecType = kVideoCodecVP8;
        codec.width = kSize;
        codec.height = kSize;
        codec.maxFramerate = 30;
        codec.startBitrate = 300;
        codec.maxBitrate = 300;
        codec.minBitrate = 30;
        codec.numberOfSimulcastStreams = 1;
        *codec.VP8() = VideoEncoder::GetDefaultVp8Settings();
        codec.VP8()->keyFrameInterval = 3000;
        const VideoEncoder::Settings settings(VideoEncoder::Capabilities(false), 1, 1200);
        ASSERT_EQ(encoder->InitEncode(&codec, settings), WEBRTC_VIDEO_CODEC_OK);
        EncodedFrameTypes encoded;
        encoder->RegisterEncodeCompleteCallback(&encoded);
        VideoBitrateAllocation bitrate;
        bitrate.SetBitrate(0, 0, 300000);
        encoder->SetRates(VideoEncoder::RateControlParameters(bitrate, 30.0));

        const std::vector<VideoFrameType> key = { VideoFrameType::kVideoFrameKey };
        const std::vector<VideoFrameType> delta = { VideoFrameType::kVideoFrameDelta };
        auto image = I420Buffer::Create(kSize, kSize);
        I420Buffer::SetBlack(image.get());
        auto failed = rtc::make_ref_counted<FailedI420Buffer>(GetParam());

        EXPECT_EQ(encoder->Encode(CreateFrame(image, 3000), &key), WEBRTC_VIDEO_CODEC_OK);
        EXPECT_EQ(encoder->Encode(CreateFrame(image, 6000), &delta), WEBRTC_VIDEO_CODEC_OK);
        EXPECT_EQ(encoder->Encode(CreateFrame(failed, 9000), &key), WEBRTC_VIDEO_CODEC_OK);
        EXPECT_EQ(encoder->Encode(CreateFrame(image, 12000), &delta), WEBRTC_VIDEO_CODEC_OK);
        EXPECT_EQ(encoder->Encode(CreateFrame(image, 15000), &delta), WEBRTC_VIDEO_CODEC_OK);

        // The failed frame produces nothing, and the frame after it is the requested key frame.
        EXPECT_THAT(
            encoded.types,
            testing::ElementsAre(
                VideoFrameType::kVideoFrameKey,
                VideoFrameType::kVideoFrameDelta,
                VideoFrameType::kVideoFrameKey,
                VideoFrameType::kVideoFrameDelta));
        encoder->Release();
    }

    INSTANTIATE_TEST_SUITE_P(
        BufferType,
        UnityVideoEncoderReadbackTest,
        testing::Values(VideoFrameBuffer::Type::kI420, VideoFrameBuffer::Type::kNative));

    INSTANTIATE_TEST_SUITE_P(GfxDevice, UnityVideoEncoderFactoryTest, testing::ValuesIn(supportedGfxDevices));
} // namespace webrtc
} // namespace unity

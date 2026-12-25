#include "pch.h"

#include "Context.h"
#include "GpuMemoryBuffer.h"
#include "GraphicsDevice/IGraphicsDevice.h"
#include "GraphicsDevice/ITexture2D.h"
#include "GraphicsDeviceTestBase.h"
#include "UnityVideoTrackSource.h"
#include "VideoFrameUtil.h"
#include <api/task_queue/default_task_queue_factory.h>

using testing::_;
using testing::Invoke;
using testing::Mock;

namespace unity
{
namespace webrtc
{
    constexpr TimeDelta kTimeout = TimeDelta::Millis(1000);

    class MockVideoSink : public rtc::VideoSinkInterface<::webrtc::VideoFrame>
    {
    public:
        ~MockVideoSink() override = default;
        MOCK_METHOD(void, OnFrame, (const ::webrtc::VideoFrame&), (override));
    };

    const int kWidth = 1280;
    const int kHeight = 720;

    class VideoTrackSourceTest : public GraphicsDeviceTestBase
    {
    public:
        VideoTrackSourceTest()
            : m_texture(nullptr)
            , m_taskQueueFactory(CreateDefaultTaskQueueFactory())
        {
            m_trackSource = UnityVideoTrackSource::Create(false, absl::nullopt, m_taskQueueFactory.get());
            m_trackSource->AddOrUpdateSink(&sink_, rtc::VideoSinkWants());
        }

        ~VideoTrackSourceTest() override { m_trackSource->RemoveSink(&sink_); }

    protected:
        void SetUp() override
        {
            if (!device())
                GTEST_SKIP() << "The graphics driver is not installed on the device.";

            m_texture.reset(device()->CreateDefaultTextureV(kWidth, kHeight, format()));
            if (!m_texture)
                GTEST_SKIP() << "The graphics driver cannot create a texture resource.";

            ContextDependencies dependencies;
            dependencies.device = device();
            context = std::make_unique<Context>(dependencies);
        }

        std::unique_ptr<Context> context;
        std::unique_ptr<ITexture2D> m_texture;
        std::unique_ptr<TaskQueueFactory> m_taskQueueFactory;

        MockVideoSink sink_;
        rtc::scoped_refptr<UnityVideoTrackSource> m_trackSource;

        ::webrtc::VideoFrame::Builder CreateBlackFrameBuilder(int width, int height)
        {
            rtc::scoped_refptr<webrtc::I420Buffer> buffer = webrtc::I420Buffer::Create(width, height);

            webrtc::I420Buffer::SetBlack(buffer.get());
            return ::webrtc::VideoFrame::Builder().set_video_frame_buffer(buffer);
        }

        void SendTestFrame()
        {
            auto frame = CreateTestFrame(device(), m_texture.get(), format());
            m_trackSource->OnFrameCaptured(std::move(frame));
        }
    };

    TEST_P(VideoTrackSourceTest, OnFrameCaptured)
    {
        rtc::Event done;
        EXPECT_CALL(sink_, OnFrame(_)).WillOnce(Invoke([&done](const ::webrtc::VideoFrame& frame) { done.Set(); }));
        SendTestFrame();
        EXPECT_TRUE(done.Wait(kTimeout));
    }

    INSTANTIATE_TEST_SUITE_P(GfxDeviceAndColorSpece, VideoTrackSourceTest, testing::ValuesIn(VALUES_TEST_ENV));

    class PendingTestBuffer : public GpuMemoryBufferInterface
    {
    public:
        bool ready = false;

        Size GetSize() const override { return Size(16, 16); }
        UnityRenderingExtTextureFormat GetFormat() const override { return kUnityRenderingExtFormatR8G8B8A8_SRGB; }
        rtc::scoped_refptr<I420BufferInterface> ToI420() override { return I420Buffer::Create(16, 16); }
        const GpuMemoryBufferHandle* handle() const override { return nullptr; }
        bool IsReady() const override { return ready; }
    };

    // Captures frames that the GPU finishes later. The timestamp of a frame, in microseconds, is its number.
    class PendingFramesTest : public testing::Test, public rtc::VideoSinkInterface<::webrtc::VideoFrame>
    {
    public:
        PendingFramesTest()
            : taskQueueFactory_(CreateDefaultTaskQueueFactory())
            , source_(UnityVideoTrackSource::Create(false, absl::nullopt, taskQueueFactory_.get()))
        {
            source_->AddOrUpdateSink(this, rtc::VideoSinkWants());
        }
        ~PendingFramesTest() override { source_->RemoveSink(this); }

        void OnFrame(const ::webrtc::VideoFrame& frame) override { sent_.push_back(frame.timestamp_us()); }

    protected:
        void Capture()
        {
            auto buffer = rtc::make_ref_counted<PendingTestBuffer>();
            auto onReturn = [this](rtc::scoped_refptr<GpuMemoryBufferInterface>) { returnedCount_++; };
            source_->OnFrameCaptured(VideoFrame::WrapExternalGpuMemoryBuffer(
                buffer->GetSize(), buffer, onReturn, TimeDelta::Micros(static_cast<int64_t>(buffers_.size()))));
            buffers_.push_back(std::move(buffer));
        }

        int returnedCount_ = 0;
        std::vector<int64_t> sent_;
        std::vector<rtc::scoped_refptr<PendingTestBuffer>> buffers_;
        std::unique_ptr<TaskQueueFactory> taskQueueFactory_;
        rtc::scoped_refptr<UnityVideoTrackSource> source_;
    };

    TEST_F(PendingFramesTest, SendsFrameWhenGpuHasFinishedIt)
    {
        Capture();
        EXPECT_TRUE(source_->SendPendingFrame());
        EXPECT_TRUE(sent_.empty());

        buffers_[0]->ready = true;
        EXPECT_FALSE(source_->SendPendingFrame());
        EXPECT_EQ(std::vector<int64_t>({ 0 }), sent_);
        EXPECT_FALSE(source_->SendPendingFrame());
        EXPECT_EQ(1u, sent_.size());
    }

    TEST_F(PendingFramesTest, SendsNewestFinishedFrame)
    {
        Capture();
        Capture();
        Capture();
        buffers_[0]->ready = true;
        buffers_[1]->ready = true;

        EXPECT_TRUE(source_->SendPendingFrame());
        EXPECT_EQ(std::vector<int64_t>({ 1 }), sent_);
        EXPECT_EQ(2, returnedCount_);

        source_->DropPendingFrames();
        EXPECT_FALSE(source_->SendPendingFrame());
        EXPECT_EQ(1u, sent_.size());
        EXPECT_EQ(3, returnedCount_);
    }

    TEST_F(PendingFramesTest, KeepsSendingWhenGpuIsSlow)
    {
        // The GPU finishes a frame only after more frames were captured than the source keeps.
        constexpr size_t kDelay = 6;
        for (size_t i = 0; i < 60; i++)
        {
            if (i >= kDelay)
                buffers_[i - kDelay]->ready = true;
            source_->SendPendingFrame();
            Capture();
        }
        EXPECT_GT(sent_.size(), 15u);
        EXPECT_TRUE(std::is_sorted(sent_.begin(), sent_.end()));
        // Few frames hold a buffer at the same time.
        EXPECT_GE(returnedCount_, 57);
    }

} // end namespace webrtc
} // end namespace unity

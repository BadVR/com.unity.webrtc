#include "pch.h"

#include <functional>
#include <rtc_base/event.h>

#include "VideoFrameScheduler.h"

namespace unity
{
namespace webrtc
{
    constexpr TimeDelta kTimeout = TimeDelta::Millis(1000);

    VideoFrameScheduler::VideoFrameScheduler(TaskQueueBase* queue, Clock* clock)
        : maxFramerate_(30)
        , queue_(queue)
        , lastCaptureStartedTime_(Timestamp::Zero())
        , clock_(clock)
    {
    }

    VideoFrameScheduler::~VideoFrameScheduler()
    {
        rtc::Event done;

        // Waiting for stopping task.
        queue_->PostTask([task = std::move(task_), &done]() mutable {
            task.Stop();
            done.Set();
        });
        done.Wait(kTimeout);
    }

    void VideoFrameScheduler::Start(std::function<void()> callback)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        callback_ = callback;
        lastCaptureStartedTime_ = clock_->CurrentTime();
        StartRepeatingTask();
    }

    void VideoFrameScheduler::Pause(bool pause)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        paused_ = pause;
        StartRepeatingTask();
    }

    void VideoFrameScheduler::OnFrameCaptured(const VideoFrame* frame) { }

    void VideoFrameScheduler::SetMaxFramerateFps(int maxFramerate)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        maxFramerate_ = maxFramerate;
        // The task has ended if the framerate was zero.
        StartRepeatingTask();
    }

    absl::optional<TimeDelta> VideoFrameScheduler::ScheduleNextFrame() const
    {
        if (paused_)
        {
            return absl::nullopt;
        }

        if (!callback_)
        {
            return absl::nullopt;
        }

        if (maxFramerate_ <= 0)
        {
            return absl::nullopt;
        }

        Timestamp now = clock_->CurrentTime();
        TimeDelta interval = std::max(TimeDelta::Seconds(1) / maxFramerate_, TimeDelta::Millis(1));
        Timestamp target_capture_time = std::max(lastCaptureStartedTime_ + interval, now);
        return target_capture_time - now;
    }

    void VideoFrameScheduler::StartRepeatingTask()
    {
        if (running_)
            return;

        auto firstDelay = ScheduleNextFrame();
        if (!firstDelay)
            return;

        running_ = true;
        task_ = RepeatingTaskHandle::DelayedStart(queue_, *firstDelay, [this]() { return OnRepeatingTask(); });
    }

    TimeDelta VideoFrameScheduler::OnRepeatingTask()
    {
        std::unique_lock<std::mutex> lock(mutex_);
        if (ScheduleNextFrame())
        {
            lastCaptureStartedTime_ = clock_->CurrentTime();
            lock.unlock();
            callback_();
            lock.lock();
        }

        auto delay = ScheduleNextFrame();
        if (delay)
            return *delay;

        // Returning infinity ends the task.
        running_ = false;
        return TimeDelta::PlusInfinity();
    }
}
}

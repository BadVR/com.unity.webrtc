#pragma once

#include <mutex>

#include <rtc_base/task_utils/repeating_task.h>

#include "VideoFrame.h"

namespace unity
{
namespace webrtc
{
    class VideoFrameScheduler
    {
    public:
        VideoFrameScheduler(TaskQueueBase* queue, Clock* clock = Clock::GetRealTimeClock());
        VideoFrameScheduler(const VideoFrameScheduler&) = delete;
        VideoFrameScheduler& operator=(const VideoFrameScheduler&) = delete;

        virtual ~VideoFrameScheduler();

        // Starts the scheduler. |capture_callback| will be called whenever a new
        // frame should be captured.
        virtual void Start(std::function<void()> capture_callback);

        // Pause and resumes the scheduler.
        virtual void Pause(bool pause);

        // Called after |frame| has been captured. |frame| may be set to nullptr
        // if the capture request failed.
        virtual void OnFrameCaptured(const VideoFrame* frame);

        // Called when WebRTC requests the VideoTrackSource to provide frames
        // at a maximum framerate.
        virtual void SetMaxFramerateFps(int maxFramerate);

    private:
        // The caller must hold mutex_ when calling these two functions.
        absl::optional<TimeDelta> ScheduleNextFrame() const;
        void StartRepeatingTask();
        TimeDelta OnRepeatingTask();

        // Guards the members below. The main thread, the render thread and the task queue use them.
        std::mutex mutex_;
        std::function<void()> callback_;
        bool paused_ = false;
        int maxFramerate_;
        // Whether a repeating task exists. It ends itself, up to one frame after Pause(true) was called, so it may
        // still exist when Pause(false) is called.
        bool running_ = false;
        RepeatingTaskHandle task_;
        TaskQueueBase* queue_;
        Timestamp lastCaptureStartedTime_;
        Clock* clock_;
    };
}
}

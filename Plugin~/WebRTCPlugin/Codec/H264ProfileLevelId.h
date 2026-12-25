#pragma once

#include <absl/types/optional.h>
#include <api/video_codecs/h264_profile_level_id.h>

namespace unity
{
namespace webrtc
{
    using namespace ::webrtc;

    // Returns the lowest level that supports the given parameters.
    // webrtc::H264SupportedLevel function is defined in libwebrtc, but that is for decoder.
    absl::optional<H264Level> H264SupportedLevel(int width, int height, int maxFramerate, int maxBitrate);

    // Returns the highest framerate that the level supports for the given frame size.
    int SupportedMaxFramerate(H264Level level, int width, int height);

} // end namespace webrtc
} // end namespace unity

#pragma once

#include <api/video_codecs/video_decoder_factory.h>
#include <api/video_codecs/video_encoder_factory.h>
#include <string>

namespace unity
{
namespace webrtc
{
    using namespace ::webrtc;

    constexpr char kInternalImpl[] = "Internal";
    constexpr char kNvCodecImpl[] = "NvCodec";
    constexpr char kAndroidMediaCodecImpl[] = "MediaCodec";
    constexpr char kVideoToolboxImpl[] = "VideoToolbox";

    constexpr char kSdpKeyNameCodecImpl[] = "implementation_name";

    class IGraphicsDevice;
    class ProfilerMarkerFactory;
    VideoEncoderFactory*
    CreateVideoEncoderFactory(const std::string& impl, IGraphicsDevice* gfxDevice, ProfilerMarkerFactory* profiler);
    VideoDecoderFactory*
    CreateVideoDecoderFactory(const std::string& impl, IGraphicsDevice* gfxDevice, ProfilerMarkerFactory* profiler);

    // Creates a codec with the factory that FindCodecFactory returns. If that is a hardware codec and the internal
    // factory supports the format as well, the codec continues in software when the hardware fails, for example
    // because too many sessions are open. Returns nullptr if there is no codec for the format.
    std::unique_ptr<VideoEncoder> CreateVideoEncoderWithFallback(
        const std::map<std::string, std::unique_ptr<VideoEncoderFactory>>& factories,
        const webrtc::SdpVideoFormat& format);
    std::unique_ptr<VideoDecoder> CreateVideoDecoderWithFallback(
        const std::map<std::string, std::unique_ptr<VideoDecoderFactory>>& factories,
        const webrtc::SdpVideoFormat& format);

    // Returns the internal software factory if it supports the format, else nullptr.
    template<typename Factory>
    Factory* FindInternalCodecFactory(
        const std::map<std::string, std::unique_ptr<Factory>>& factories, const webrtc::SdpVideoFormat& format)
    {
        auto it = factories.find(kInternalImpl);
        if (it == factories.end() || !format.IsCodecInList(it->second->GetSupportedFormats()))
            return nullptr;
        return it->second.get();
    }

    // Returns a factory that supports the format, or nullptr if there is none. Hardware comes before software.
    // The implementation_name of the format is ignored on purpose: in a negotiated format it comes from the remote
    // peer and names the codec of that peer.
    template<typename Factory>
    Factory* FindCodecFactory(
        const std::map<std::string, std::unique_ptr<Factory>>& factories, const webrtc::SdpVideoFormat& format)
    {
        for (const auto& pair : factories)
        {
            if (pair.first != kInternalImpl && format.IsCodecInList(pair.second->GetSupportedFormats()))
                return pair.second.get();
        }
        return FindInternalCodecFactory(factories, format);
    }

    template<typename Factory>
    std::vector<webrtc::SdpVideoFormat>
    GetSupportedFormatsInFactories(const std::map<std::string, std::unique_ptr<Factory>>& factories)
    {
        std::vector<SdpVideoFormat> supported_codecs;
        for (const auto& pair : factories)
        {
            for (const webrtc::SdpVideoFormat& format : pair.second->GetSupportedFormats())
            {
                webrtc::SdpVideoFormat newFormat = format;
                if (!pair.first.empty())
                    newFormat.parameters.emplace(kSdpKeyNameCodecImpl, pair.first);
                supported_codecs.push_back(newFormat);
            }
        }
        return supported_codecs;
    }
}
}

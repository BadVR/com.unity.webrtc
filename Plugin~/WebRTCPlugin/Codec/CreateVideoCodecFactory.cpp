#include "pch.h"

#include <api/video_codecs/video_decoder_software_fallback_wrapper.h>
#include <api/video_codecs/video_encoder_software_fallback_wrapper.h>
#include <media/engine/internal_decoder_factory.h>
#include <media/engine/internal_encoder_factory.h>

#include "CreateVideoCodecFactory.h"
#include "GraphicsDevice/IGraphicsDevice.h"
#include "ProfilerMarkerFactory.h"

#if CUDA_PLATFORM
#include "Codec/NvCodec/NvCodec.h"
#include "SimulcastEncoderFactory.h"
#endif

#if UNITY_OSX || UNITY_IOS || UNITY_VISIONOS
#import <sdk/objc/components/video_codec/RTCVideoDecoderFactoryH264.h>
#import <sdk/objc/components/video_codec/RTCVideoEncoderFactoryH264.h>
#import <sdk/objc/native/api/video_decoder_factory.h>
#import <sdk/objc/native/api/video_encoder_factory.h>
#elif UNITY_ANDROID
#include "Android/AndroidCodecFactoryHelper.h"
#include "Android/Jni.h"
#endif

namespace unity
{
namespace webrtc
{
    VideoEncoderFactory*
    CreateVideoEncoderFactory(const std::string& impl, IGraphicsDevice* gfxDevice, ProfilerMarkerFactory* profiler)
    {
        if (impl == kInternalImpl)
        {
            return new webrtc::InternalEncoderFactory();
        }

        if (impl == kVideoToolboxImpl)
        {
#if UNITY_OSX || UNITY_IOS || UNITY_VISIONOS
            return webrtc::ObjCToNativeVideoEncoderFactory([[RTCVideoEncoderFactoryH264 alloc] init]).release();
#endif
        }

        if (impl == kAndroidMediaCodecImpl)
        {
#if UNITY_ANDROID
            if (IsVMInitialized())
            {
                return CreateAndroidEncoderFactory().release();
            }
#endif
        }

        if (impl == kNvCodecImpl)
        {
#if CUDA_PLATFORM
            if (gfxDevice && gfxDevice->IsCudaSupport())
            {
                CUcontext context = gfxDevice->GetCUcontext();
                if (NvEncoder::IsSupported(context))
                {
                    NV_ENC_BUFFER_FORMAT format = gfxDevice->GetEncodeBufferFormat();
                    std::unique_ptr<VideoEncoderFactory> factory =
                        std::make_unique<NvEncoderFactory>(context, format, profiler);
                    return CreateSimulcastEncoderFactory(std::move(factory));
                }
            }
#endif
        }
        return nullptr;
    }

    VideoDecoderFactory*
    CreateVideoDecoderFactory(const std::string& impl, IGraphicsDevice* gfxDevice, ProfilerMarkerFactory* profiler)
    {
        if (impl == kInternalImpl)
        {
            return new webrtc::InternalDecoderFactory();
        }

        if (impl == kVideoToolboxImpl)
        {
#if UNITY_OSX || UNITY_IOS || UNITY_VISIONOS
            return webrtc::ObjCToNativeVideoDecoderFactory([[RTCVideoDecoderFactoryH264 alloc] init]).release();
#endif
        }

        if (impl == kAndroidMediaCodecImpl)
        {
#if UNITY_ANDROID
            if (IsVMInitialized())
                return CreateAndroidDecoderFactory().release();
#endif
        }

        if (impl == kNvCodecImpl)
        {
#if CUDA_PLATFORM
            if (gfxDevice && gfxDevice->IsCudaSupport())
            {
                CUcontext context = gfxDevice->GetCUcontext();
                return new NvDecoderFactory(context, profiler);
            }
#endif
        }
        return nullptr;
    }

    std::unique_ptr<VideoEncoder> CreateVideoEncoderWithFallback(
        const std::map<std::string, std::unique_ptr<VideoEncoderFactory>>& factories,
        const webrtc::SdpVideoFormat& format)
    {
        VideoEncoderFactory* factory = FindCodecFactory(factories, format);
        std::unique_ptr<VideoEncoder> encoder = factory ? factory->CreateVideoEncoder(format) : nullptr;

        VideoEncoderFactory* internal = FindInternalCodecFactory(factories, format);
        if (!internal || internal == factory)
            return encoder;
        std::unique_ptr<VideoEncoder> fallback = internal->CreateVideoEncoder(format);
        if (!encoder || !fallback)
            return encoder ? std::move(encoder) : std::move(fallback);
        return CreateVideoEncoderSoftwareFallbackWrapper(std::move(fallback), std::move(encoder));
    }

    std::unique_ptr<VideoDecoder> CreateVideoDecoderWithFallback(
        const std::map<std::string, std::unique_ptr<VideoDecoderFactory>>& factories,
        const webrtc::SdpVideoFormat& format)
    {
        VideoDecoderFactory* factory = FindCodecFactory(factories, format);
        std::unique_ptr<VideoDecoder> decoder = factory ? factory->CreateVideoDecoder(format) : nullptr;

        VideoDecoderFactory* internal = FindInternalCodecFactory(factories, format);
        if (!internal || internal == factory)
            return decoder;
        std::unique_ptr<VideoDecoder> fallback = internal->CreateVideoDecoder(format);
        if (!decoder || !fallback)
            return decoder ? std::move(decoder) : std::move(fallback);
        return CreateVideoDecoderSoftwareFallbackWrapper(std::move(fallback), std::move(decoder));
    }
}
}

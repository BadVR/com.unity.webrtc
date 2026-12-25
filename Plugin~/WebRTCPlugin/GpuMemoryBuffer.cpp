#include "pch.h"

#include "GpuMemoryBuffer.h"
#include "GraphicsDevice/ITexture2D.h"

namespace unity
{
namespace webrtc
{
    GpuMemoryBufferHandle::GpuMemoryBufferHandle() { }
    GpuMemoryBufferHandle::GpuMemoryBufferHandle(GpuMemoryBufferHandle&& other) = default;
    GpuMemoryBufferHandle& GpuMemoryBufferHandle::operator=(GpuMemoryBufferHandle&& other) = default;

    GpuMemoryBufferHandle::~GpuMemoryBufferHandle() { }

    GpuMemoryBufferFromUnity::GpuMemoryBufferFromUnity(
        IGraphicsDevice* device, const Size& size, UnityRenderingExtTextureFormat format)
        : device_(device)
        , format_(format)
        , size_(size)
        , texture_(nullptr)
        , textureCpuRead_(nullptr)
        , handle_(nullptr)
    {
        uint32_t width = static_cast<uint32_t>(size.width());
        uint32_t height = static_cast<uint32_t>(size.height());
        textureCpuRead_.reset(device_->CreateCPUReadTextureV(width, height, format));

        if (UsesCuda())
        {
            texture_.reset(device_->CreateDefaultTextureV(width, height, format));
            // IGraphicsDevice::Map method is too heavy and stop the graphics process,
            // so must not call this method on the worker thread instead of the render thread.
            if (texture_)
                handle_ = device_->Map(texture_.get());
        }
    }

    GpuMemoryBufferFromUnity::~GpuMemoryBufferFromUnity()
    {
        // Make sure handle_ is released first
        handle_ = nullptr;
        texture_ = nullptr;
        textureCpuRead_ = nullptr;
    }

    bool GpuMemoryBufferFromUnity::UsesCuda() const
    {
#if CUDA_PLATFORM
        return device_->IsCudaSupport();
#else
        return false;
#endif
    }

    bool GpuMemoryBufferFromUnity::ResetSync()
    {
        if (texture_ && !device_->ResetSync(texture_.get()))
        {
            RTC_LOG(LS_INFO) << "ResetSync failed.";
            return false;
        }
        if (!device_->ResetSync(textureCpuRead_.get()))
        {
            RTC_LOG(LS_INFO) << "ResetSync failed.";
            return false;
        }
        return true;
    }

    bool GpuMemoryBufferFromUnity::CopyBuffer(NativeTexPtr ptr)
    {
        // One texture cannot map CUDA memory and CPU memory simultaneously.
        // Believe there is still room for improvement.
        if (UsesCuda() && (!texture_ || !device_->CopyResourceFromNativeV(texture_.get(), ptr)))
            return false;
        if (!textureCpuRead_ || !device_->CopyResourceFromNativeV(textureCpuRead_.get(), ptr))
            return false;
        return true;
    }

    UnityRenderingExtTextureFormat GpuMemoryBufferFromUnity::GetFormat() const { return format_; }

    Size GpuMemoryBufferFromUnity::GetSize() const { return size_; }

    rtc::scoped_refptr<I420BufferInterface> GpuMemoryBufferFromUnity::ToI420()
    {
        using namespace std::chrono_literals;
        if (!device_->WaitSync(textureCpuRead_.get()))
        {
            RTC_LOG(LS_INFO) << "WaitSync failed.";
            return nullptr;
        }
        return device_->ConvertRGBToI420(textureCpuRead_.get());
    }

    bool GpuMemoryBufferFromUnity::IsReady() const
    {
        if (texture_ && !device_->IsSynced(texture_.get()))
            return false;
        return !textureCpuRead_ || device_->IsSynced(textureCpuRead_.get());
    }

    const GpuMemoryBufferHandle* GpuMemoryBufferFromUnity::handle() const
    {
        using namespace std::chrono_literals;
        if (!handle_)
            return nullptr;
        if (!device_->WaitSync(texture_.get()))
        {
            RTC_LOG(LS_INFO) << "WaitSync failed.";
            return nullptr;
        }
        return handle_.get();
    }
}
}

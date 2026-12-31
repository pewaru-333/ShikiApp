#include "FrameOutput.h"
#include "subtitles/AssRenderer.h"
#include <chrono>
#include <windows.graphics.directx.direct3d11.interop.h>

namespace shiki {

using namespace winrt::Windows::Graphics::DirectX::Direct3D11;

namespace {
struct RenderScope {
    explicit RenderScope(bool &flag) : rendering(flag) { rendering = true; }
    bool &rendering;
    ~RenderScope() { rendering = false; }
};

class MappedFrame {
    ID3D11DeviceContext &context;
    ID3D11Texture2D &texture;
    D3D11_MAPPED_SUBRESOURCE data{};

public:
    MappedFrame(ID3D11DeviceContext &deviceContext, ID3D11Texture2D &stagingTexture, D3D11_MAP mode = D3D11_MAP_READ, UINT flags = 0)
        : context(deviceContext), texture(stagingTexture) {
        const HRESULT result = context.Map(&texture, 0, mode, flags, &data);
        if ((flags & D3D11_MAP_FLAG_DO_NOT_WAIT) && result == DXGI_ERROR_WAS_STILL_DRAWING) {
            data = {};
            return;
        }
        check_hresult(result);
    }

    explicit operator bool() const noexcept { return data.pData != nullptr; }
    uint8_t *pixels() const noexcept { return static_cast<uint8_t *>(data.pData); }
    int stride() const noexcept { return static_cast<int>(data.RowPitch); }

    ~MappedFrame() {
        if (data.pData) context.Unmap(&texture, 0);
    }
    MappedFrame(MappedFrame const &) = delete;
    MappedFrame &operator=(MappedFrame const &) = delete;
};
}

FrameOutput::FrameOutput() {
    createDevice();
}

bool FrameOutput::resize(int newWidth, int newHeight, bool zoom) noexcept {
    newWidth = std::min(newWidth, MaxDimension);
    newHeight = std::min(newHeight, MaxDimension);
    if (viewportWidth == newWidth && viewportHeight == newHeight && zoomed == zoom) {
        return false;
    }
    viewportWidth = newWidth;
    viewportHeight = newHeight;
    zoomed = zoom;
    return true;
}

void FrameOutput::reset() noexcept {
    surface = nullptr;
    texture = nullptr;
    staging = nullptr;
    spare = nullptr;
    pending = false;
    presented = false;
    width = height = 0;
}

void FrameOutput::releaseDevice() noexcept {
    reset();
    if (context) {
        context->ClearState();
        context->Flush();
        context = nullptr;
    }
    device = nullptr;
}

bool FrameOutput::recover(HRESULT error) {
    if (error != DXGI_ERROR_DEVICE_REMOVED && error != DXGI_ERROR_DEVICE_RESET &&
        (!device || SUCCEEDED(device->GetDeviceRemovedReason()))) {
        return false;
    }
    releaseDevice();
    createDevice();
    return true;
}

void FrameOutput::flush(Sink const &emit) {
    if (!pending) return;
    pending = false;
    presentFrame(*spare.get(), emit);
}

void FrameOutput::copyFrame(MediaPlayer const &sender, bool platformSubtitles, std::shared_ptr<AssRenderer> const &ass,
                            int naturalWidth, int naturalHeight, bool immediate, Sink const &emit) {
    if (rendering) {
        return;
    }
    const RenderScope scope{rendering};
    if (!device || !context) createDevice();

    if (naturalWidth <= 0 || naturalHeight <= 0) {
        const auto playback = sender.PlaybackSession();
        naturalWidth = static_cast<int>(playback.NaturalVideoWidth());
        naturalHeight = static_cast<int>(playback.NaturalVideoHeight());
    }
    if (naturalWidth <= 0 || naturalHeight <= 0 || naturalWidth > MaxDimension || naturalHeight > MaxDimension) {
        return;
    }
    const double horizontal = static_cast<double>(viewportWidth) / naturalWidth;
    const double vertical = static_cast<double>(viewportHeight) / naturalHeight;
    const double scale = std::min(1.0, zoomed ? std::max(horizontal, vertical) : std::min(horizontal, vertical));
    ensureTextures(std::max(1, static_cast<int>(std::round(naturalWidth * scale))),
        std::max(1, static_cast<int>(std::round(naturalHeight * scale))), ass != nullptr);

    sender.CopyFrameToVideoSurface(surface);
    if (platformSubtitles) {
        sender.RenderSubtitlesToSurface(surface, Rect{0, 0, static_cast<float>(width), static_cast<float>(height)});
    }
    context->CopyResource(staging.get(), texture.get());

    ASS_Image const *images = nullptr;
    if (ass) {
        const auto position = std::chrono::duration_cast<std::chrono::milliseconds>(sender.PlaybackSession().Position());
        images = ass->render(width, height, naturalWidth, naturalHeight, position.count());
    }
    if (!immediate && !platformSubtitles && !images && presented && spare) {
        presentBufferedFrame(emit);
        return;
    }

    pending = false;
    presented = true;
    if (images) presentAssFrame(images, emit);
    else presentFrame(*staging.get(), emit);
}

void FrameOutput::presentFrame(ID3D11Texture2D &source, Sink const &emit) {
    const MappedFrame frame{*context.get(), source};
    emit(frame.pixels(), width, height, frame.stride());
}

void FrameOutput::presentBufferedFrame(Sink const &emit) {
    if (pending) {
        std::swap(staging, spare);
        presentFrame(*staging.get(), emit);
        return;
    }
    const MappedFrame frame{*context.get(), *staging.get(), D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT};
    if (frame) {
        emit(frame.pixels(), width, height, frame.stride());
    } else {
        std::swap(staging, spare);
        pending = true;
    }
}

void FrameOutput::presentAssFrame(ASS_Image const *images, Sink const &emit) {
    const MappedFrame frame{*context.get(), *staging.get(), D3D11_MAP_READ_WRITE};
    AssRenderer::blend(frame.pixels(), width, height, frame.stride(), images);
    emit(frame.pixels(), width, height, frame.stride());
}

void FrameOutput::createDevice() {
    context = nullptr;
    device = nullptr;
    auto result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
        nullptr, 0, D3D11_SDK_VERSION, device.put(), nullptr, context.put());
    if (FAILED(result)) {
        device = nullptr;
        context = nullptr;
        check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
            device.put(), nullptr, context.put()));
    }
    context.as<ID3D11Multithread>()->SetMultithreadProtected(TRUE);
}

void FrameOutput::ensureTextures(int w, int h, bool writable) {
    if (texture && width == w && height == h && writable == writableStaging) {
        return;
    }
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = w;
    desc.Height = h;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    com_ptr<ID3D11Texture2D> nextTexture, nextStaging;
    check_hresult(device->CreateTexture2D(&desc, nullptr, nextTexture.put()));
    desc.BindFlags = 0;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (writable) desc.CPUAccessFlags |= D3D11_CPU_ACCESS_WRITE;
    check_hresult(device->CreateTexture2D(&desc, nullptr, nextStaging.put()));
    com_ptr<::IInspectable> inspectable;
    check_hresult(::CreateDirect3D11SurfaceFromDXGISurface(nextTexture.as<IDXGISurface>().get(), inspectable.put()));
    auto nextSurface = inspectable.as<IDirect3DSurface>();
    surface = std::move(nextSurface);
    texture = std::move(nextTexture);
    staging = std::move(nextStaging);
    spare = nullptr;
    if (w * h <= DoubleBufferPixelLimit) {
        if (FAILED(device->CreateTexture2D(&desc, nullptr, spare.put()))) {
            check_hresult(device->GetDeviceRemovedReason());
        }
    }
    pending = false;
    presented = false;
    writableStaging = writable;
    width = w;
    height = h;
}
}
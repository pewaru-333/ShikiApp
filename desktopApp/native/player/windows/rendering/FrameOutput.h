#pragma once

#include "core/PlayerTypes.h"
#include <d3d11_4.h>
#include <dxgi.h>
#include <ass.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

namespace shiki {

class AssRenderer;

class FrameOutput {
public:
    struct Sink {
        FrameCallback callback;
        int64_t request;
        std::atomic<uint64_t> *counter;

        void operator()(uint8_t const *pixels, int width, int height, int stride) const {
            if (counter) counter->fetch_add(1, std::memory_order_relaxed);
            callback(request, pixels, width, height, stride);
        }
    };

    FrameOutput();
    bool resize(int newWidth, int newHeight, bool zoom) noexcept;
    void reset() noexcept;
    void releaseDevice() noexcept;
    bool recover(HRESULT error);
    void flush(Sink const &emit);
    void copyFrame(MediaPlayer const &sender, bool platformSubtitles, std::shared_ptr<AssRenderer> const &ass,
                   int naturalWidth, int naturalHeight, bool immediate, Sink const &emit);

private:
    static constexpr int MaxDimension = 8192;
    static constexpr int DefaultWidth = 1920;
    static constexpr int DefaultHeight = 1080;
    static constexpr int DoubleBufferPixelLimit = 3840 * 2160;

    void createDevice();
    void ensureTextures(int w, int h, bool writable);

    void presentFrame(ID3D11Texture2D &source, Sink const &emit);
    void presentBufferedFrame(Sink const &emit);
    void presentAssFrame(ASS_Image const *images, Sink const &emit);

    int viewportWidth = DefaultWidth;
    int viewportHeight = DefaultHeight;
    int width = 0;
    int height = 0;
    bool zoomed = false;
    bool rendering = false;
    com_ptr<ID3D11Device> device;
    com_ptr<ID3D11DeviceContext> context;
    com_ptr<ID3D11Texture2D> texture;
    com_ptr<ID3D11Texture2D> staging;
    com_ptr<ID3D11Texture2D> spare;
    bool writableStaging = false;
    bool pending = false;
    bool presented = false;
    winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DSurface surface{nullptr};
};
}
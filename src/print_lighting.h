#pragma once

// The lobby unlit material only samples RGB. Build two alternate inputs on
// the worker, before any engine calls. The authored print is the focus state.
#include <wincodec.h>
#include <wrl/client.h>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace PrintLighting {
using Microsoft::WRL::ComPtr;
using Bytes = std::vector<uint8_t>;

struct Pixels {
    UINT width = 0, height = 0;
    Bytes bgr;
};

static bool Decode(IWICImagingFactory* factory, EmbeddedBlob png, Pixels& result) {
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    if (!png.data || !png.size || png.size > MAXDWORD ||
        FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(png.data), UINT(png.size))) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) ||
        FAILED(frame->GetSize(&result.width, &result.height)) ||
        !result.width || !result.height || result.width > 4096 || result.height > 4096 ||
        FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat24bppBGR,
            WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return false;
    result.bgr.resize(result.width * result.height * 3);
    return SUCCEEDED(converter->CopyPixels(nullptr, 3 * result.width, UINT(result.bgr.size()), result.bgr.data()));
}

static bool Encode(IWICImagingFactory* factory, const Pixels& image, Bytes& encoded) {
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    STATSTG stat{};
    LARGE_INTEGER zero{};
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) ||
        FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr)) ||
        FAILED(frame->SetSize(image.width, image.height)) ||
        FAILED(frame->SetPixelFormat(&format)) || format != GUID_WICPixelFormat24bppBGR ||
        FAILED(frame->WritePixels(image.height, 3 * image.width, UINT(image.bgr.size()),
                                  const_cast<BYTE*>(image.bgr.data()))) ||
        FAILED(frame->Commit()) || FAILED(encoder->Commit()) ||
        FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.HighPart || !stat.cbSize.LowPart ||
        FAILED(stream->Seek(zero, STREAM_SEEK_SET, nullptr))) return false;
    Bytes bytes(stat.cbSize.LowPart);
    ULONG read = 0;
    if (FAILED(stream->Read(bytes.data(), ULONG(bytes.size()), &read)) || read != bytes.size()) return false;
    encoded.swap(bytes);
    return true;
}

struct Variants {
    Bytes ambient, hint;
    float brightness = 1.f;

    bool build(EmbeddedBlob print, float factor, bool syncGlow) {
        ComPtr<IWICImagingFactory> factory;
        Pixels pixels;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&factory))) ||
            !Decode(factory.Get(), print, pixels)) return false;

        // Apply the same sRGB dimmer to the print and the solid edge UV.
        if (factor < 1.f) {
            Pixels dim = pixels;
            uint8_t lut[256];
            for (int i = 0; i < 256; ++i) lut[i] = uint8_t(i * factor + .5f);
            for (auto& channel : dim.bgr) channel = lut[channel];
            if (!Encode(factory.Get(), dim, ambient)) return false;
        }
        brightness = factor;
        if (!syncGlow) return true;

        // The near-white paper rim becomes ice blue. Retain the warm ink in
        // the center. Full brightness and a white edge are reserved for focus.
        const float gain = std::max(.80f, factor);
        for (size_t i = 0; i < pixels.bgr.size(); i += 3) {
            auto* p = pixels.bgr.data() + i;
            const float edge = std::clamp((std::min({p[0], p[1], p[2]}) - 185.f) / 50.f, 0.f, 1.f);
            const float ink = gain * (1.f - edge);
            p[0] = uint8_t(p[0] * ink + 255.f * edge + .5f);
            p[1] = uint8_t(p[1] * ink + 219.f * edge + .5f);
            p[2] = uint8_t(p[2] * ink + 114.f * edge + .5f);
        }
        return Encode(factory.Get(), pixels, hint);
    }
};
} // namespace PrintLighting

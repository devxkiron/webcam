#include "H264Decoder.h"
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <wmcodecdsp.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace {

struct DecoderContext {
    ComPtr<IMFTransform> mft;
    int width = 0;
    int height = 0;
    int stride = 0;
    bool initialized = false;
};

inline uint8_t clampByte(int v) {
    return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

// Convert NV12 to bottom-up BGR24 (DirectShow compatible)
void Nv12ToBgr24BottomUp(const uint8_t* nv12, int width, int height, int stride, uint8_t* bgrOut) {
    const uint8_t* yPlane = nv12;
    const uint8_t* uvPlane = nv12 + stride * height;

    for (int y = 0; y < height; ++y) {
        const int dstY = height - 1 - y;
        uint8_t* dstRow = bgrOut + dstY * width * 3;
        const uint8_t* yRow = yPlane + y * stride;
        const uint8_t* uvRow = uvPlane + (y / 2) * stride;

        for (int x = 0; x < width; ++x) {
            int Y = static_cast<int>(yRow[x]) - 16;
            int U = static_cast<int>(uvRow[(x & ~1) + 0]) - 128;
            int V = static_cast<int>(uvRow[(x & ~1) + 1]) - 128;
            if (Y < 0) Y = 0;

            int c = 298 * Y;
            int r = (c + 409 * V + 128) >> 8;
            int g = (c - 100 * U - 208 * V + 128) >> 8;
            int b = (c + 516 * U + 128) >> 8;

            dstRow[x * 3 + 0] = clampByte(b);
            dstRow[x * 3 + 1] = clampByte(g);
            dstRow[x * 3 + 2] = clampByte(r);
        }
    }
}

bool ConfigureOutputType(DecoderContext* ctx) {
    for (DWORD i = 0; ; ++i) {
        ComPtr<IMFMediaType> outType;
        HRESULT hr = ctx->mft->GetOutputAvailableType(0, i, &outType);
        if (FAILED(hr)) break;

        GUID subtype{};
        if (SUCCEEDED(outType->GetGUID(MF_MT_SUBTYPE, &subtype)) && subtype == MFVideoFormat_NV12) {
            if (SUCCEEDED(ctx->mft->SetOutputType(0, outType.Get(), 0))) {
                UINT32 w = 0, h = 0;
                MFGetAttributeSize(outType.Get(), MF_MT_FRAME_SIZE, &w, &h);
                ctx->width = static_cast<int>(w);
                ctx->height = static_cast<int>(h);

                UINT32 defaultStride = 0;
                if (SUCCEEDED(outType->GetUINT32(MF_MT_DEFAULT_STRIDE, &defaultStride))) {
                    ctx->stride = static_cast<int>(defaultStride);
                } else {
                    ctx->stride = ctx->width;
                }
                return true;
            }
        }
    }
    return false;
}

} // namespace

DECODER_API void* __stdcall PhoneCam_CreateDecoder() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION);

    auto* ctx = new (std::nothrow) DecoderContext();
    if (!ctx) return nullptr;

    HRESULT hr = CoCreateInstance(CLSID_CMSH264DecoderMFT, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&ctx->mft));
    if (FAILED(hr) || !ctx->mft) {
        delete ctx;
        return nullptr;
    }

    // Enable low-latency decoding so frames are output immediately without DPB buffering
    ComPtr<IMFAttributes> attrs;
    if (SUCCEEDED(ctx->mft->GetAttributes(&attrs)) && attrs) {
        attrs->SetUINT32(MF_LOW_LATENCY, TRUE);
    }

    ComPtr<IMFMediaType> inType;
    MFCreateMediaType(&inType);
    inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    hr = ctx->mft->SetInputType(0, inType.Get(), 0);
    if (FAILED(hr)) {
        delete ctx;
        return nullptr;
    }

    ConfigureOutputType(ctx);
    ctx->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    ctx->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    ctx->initialized = true;
    return ctx;
}

DECODER_API void __stdcall PhoneCam_DestroyDecoder(void* handle) {
    auto* ctx = static_cast<DecoderContext*>(handle);
    if (!ctx) return;
    if (ctx->mft) {
        ctx->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        ctx->mft->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
    }
    delete ctx;
    MFShutdown();
}

DECODER_API int __stdcall PhoneCam_DecodeFrame(
    void* handle,
    const uint8_t* h264Data,
    int h264Size,
    uint8_t* outBgr24,
    int outCapacity,
    int* outWidth,
    int* outHeight
) {
    auto* ctx = static_cast<DecoderContext*>(handle);
    if (!ctx || !ctx->initialized || !h264Data || h264Size <= 0) return -1;

    ComPtr<IMFMediaBuffer> inBuf;
    if (FAILED(MFCreateMemoryBuffer(static_cast<DWORD>(h264Size), &inBuf))) return -1;

    BYTE* dst = nullptr;
    if (FAILED(inBuf->Lock(&dst, nullptr, nullptr))) return -1;
    memcpy(dst, h264Data, h264Size);
    inBuf->Unlock();
    inBuf->SetCurrentLength(static_cast<DWORD>(h264Size));

    ComPtr<IMFSample> inSample;
    if (FAILED(MFCreateSample(&inSample))) return -1;
    inSample->AddBuffer(inBuf.Get());

    HRESULT hr = ctx->mft->ProcessInput(0, inSample.Get(), 0);
    if (FAILED(hr) && hr != MF_E_NOTACCEPTING) {
        return -1;
    }

    MFT_OUTPUT_STREAM_INFO streamInfo{};
    ctx->mft->GetOutputStreamInfo(0, &streamInfo);

    ComPtr<IMFSample> outSample;
    ComPtr<IMFMediaBuffer> outBuf;
    if (!(streamInfo.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES)) {
        MFCreateSample(&outSample);
        MFCreateMemoryBuffer(std::max<DWORD>(streamInfo.cbSize, 1920 * 1080 * 2), &outBuf);
        outSample->AddBuffer(outBuf.Get());
    }

    MFT_OUTPUT_DATA_BUFFER outputData{};
    outputData.dwStreamID = 0;
    outputData.pSample = outSample.Get();

    DWORD status = 0;
    hr = ctx->mft->ProcessOutput(0, 1, &outputData, &status);

    if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
        ConfigureOutputType(ctx);
        return 0;
    }
    if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
        return 0;
    }
    if (FAILED(hr)) {
        return -1;
    }

    ComPtr<IMFSample> resultSample = outputData.pSample;
    if (!resultSample) return 0;

    ComPtr<IMFMediaBuffer> resultBuf;
    if (FAILED(resultSample->ConvertToContiguousBuffer(&resultBuf))) return -1;

    BYTE* nv12Ptr = nullptr;
    DWORD nv12Len = 0;
    if (FAILED(resultBuf->Lock(&nv12Ptr, nullptr, &nv12Len))) return -1;

    int requiredBytes = ctx->width * ctx->height * 3;
    int result = 0;
    if (ctx->width > 0 && ctx->height > 0 && outBgr24 && outCapacity >= requiredBytes) {
        Nv12ToBgr24BottomUp(nv12Ptr, ctx->width, ctx->height, ctx->stride > 0 ? ctx->stride : ctx->width, outBgr24);
        if (outWidth) *outWidth = ctx->width;
        if (outHeight) *outHeight = ctx->height;
        result = 1;
    }

    resultBuf->Unlock();
    return result;
}

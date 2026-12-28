#pragma once
#include <cstdint>

#ifdef PHONECAM_DECODER_EXPORTS
#define DECODER_API extern "C" __declspec(dllexport)
#else
#define DECODER_API extern "C" __declspec(dllimport)
#endif

DECODER_API void* __stdcall PhoneCam_CreateDecoder();
DECODER_API void __stdcall PhoneCam_DestroyDecoder(void* handle);

// Decodes an Annex-B H.264 NAL unit buffer into bottom-up BGR24 pixels.
// Returns 1 if a frame was produced, 0 if more input is needed, -1 on error.
DECODER_API int __stdcall PhoneCam_DecodeFrame(
    void* handle,
    const uint8_t* h264Data,
    int h264Size,
    uint8_t* outBgr24,
    int outCapacity,
    int* outWidth,
    int* outHeight
);

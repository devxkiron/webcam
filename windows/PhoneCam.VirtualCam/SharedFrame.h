#pragma once
#include <cstdint>

namespace phonecam {

constexpr wchar_t SHARED_MEM_NAME[] = L"Local\\PhoneCamVideoFrame";
constexpr wchar_t SHARED_FILE_PATH[] = L"C:\\ProgramData\\PhoneCam\\frame.bin";
constexpr wchar_t SHARED_EVENT_NAME[] = L"Local\\PhoneCamVideoEvent";

constexpr uint32_t MAX_WIDTH = 1920;
constexpr uint32_t MAX_HEIGHT = 1080;
constexpr uint32_t BYTES_PER_PIXEL = 3; // BGR24
constexpr uint32_t MAX_FRAME_BYTES = MAX_WIDTH * MAX_HEIGHT * BYTES_PER_PIXEL;

#pragma pack(push, 1)
struct SharedFrameHeader {
    uint32_t magic;       // 0x50434631 ("PCF1")
    uint32_t width;       // e.g. 1280
    uint32_t height;      // e.g. 720
    uint32_t fps;         // e.g. 30
    uint64_t sequence;    // incremented on every completed frame write
    uint32_t dataBytes;   // width * height * 3 (BGR24, bottom-up for DirectShow)
};
#pragma pack(pop)

constexpr uint32_t SHARED_MAGIC = 0x50434631;
constexpr size_t SHARED_TOTAL_SIZE = sizeof(SharedFrameHeader) + MAX_FRAME_BYTES;

} // namespace phonecam

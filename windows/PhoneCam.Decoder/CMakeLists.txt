cmake_minimum_required(VERSION 3.20)
project(PhoneCamDecoder LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(PhoneCamDecoder SHARED
    H264Decoder.h
    H264Decoder.cpp
)

target_compile_definitions(PhoneCamDecoder PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    PHONECAM_DECODER_EXPORTS
)

target_link_libraries(PhoneCamDecoder PRIVATE
    mfplat
    mfuuid
    mf
    wmcodecdspuuid
    ole32
)

cmake_minimum_required(VERSION 3.20)
project(PhoneCamVirtualCam LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(PhoneCamVirtualCam SHARED
    DllMain.cpp
    VirtualCamFilter.cpp
    VirtualCamFilter.h
    SharedFrame.h
    PhoneCamVirtualCam.def
)

target_compile_definitions(PhoneCamVirtualCam PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_link_libraries(PhoneCamVirtualCam PRIVATE
    strmiids
    ole32
    oleaut32
    uuid
    advapi32
)

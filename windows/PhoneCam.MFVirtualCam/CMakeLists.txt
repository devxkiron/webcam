cmake_minimum_required(VERSION 3.20)
project(PhoneCamMFVirtualCam LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(PhoneCamMFVirtualCam SHARED
    DllMain.cpp
    MFVirtualCamSource.cpp
    MFVirtualCamSource.h
    PhoneCamMFVirtualCam.def
)

target_include_directories(PhoneCamMFVirtualCam PRIVATE
    ${CMAKE_SOURCE_DIR}/PhoneCam.VirtualCam
)

target_compile_definitions(PhoneCamMFVirtualCam PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_link_libraries(PhoneCamMFVirtualCam PRIVATE
    mfplat
    mfuuid
    mf
    mfsensorgroup
    ole32
    oleaut32
    uuid
    advapi32
)

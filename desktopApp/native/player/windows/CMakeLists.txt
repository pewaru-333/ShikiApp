cmake_minimum_required(VERSION 3.24)
project(Player LANGUAGES CXX)

include(FetchContent)
FetchContent_Declare(libass_headers
    GIT_REPOSITORY https://github.com/libass/libass.git
    GIT_TAG 0.17.4
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR headers_only)
FetchContent_MakeAvailable(libass_headers)

add_library(player SHARED
    ../common/LoadOptions.h
    ../common/PlayerApi.h
    ../common/SubtitleCachePolicy.h
    ../common/SubtitleProbe.h
    ../common/SubtitleProbe.cpp
    player.cpp
    core/HttpResponse.h
    core/HttpRangeStream.cpp
    core/HttpRangeStream.h
    core/MediaSourceLoader.cpp
    core/MediaSourceLoader.h
    core/PlaybackMonitor.h
    core/Player.cpp
    core/Player.h
    core/PlayerTypes.h
    core/TrackSelector.h
    rendering/FrameOutput.cpp
    rendering/FrameOutput.h
    subtitles/AssRenderer.cpp
    subtitles/AssRenderer.h
    subtitles/ExternalSubtitles.cpp
    subtitles/ExternalSubtitles.h
    subtitles/SubtitleEncoding.h
    subtitles/SubtitleEncoding.cpp
    subtitles/SubtitleCache.h
    subtitles/SubtitleDownload.h
)
target_include_directories(player PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../common"
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${libass_headers_SOURCE_DIR}/libass"
)
target_compile_features(player PRIVATE cxx_std_20)
target_compile_definitions(player PRIVATE
    UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN WINVER=0x0A00 _WIN32_WINNT=0x0A00)
target_link_libraries(player PRIVATE windowsapp d3d11 dxgi ole32 mfplat)
target_compile_options(player PRIVATE /EHsc /utf-8 /W4 /permissive-)
set_property(TARGET player PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
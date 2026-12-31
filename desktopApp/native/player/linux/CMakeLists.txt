cmake_minimum_required(VERSION 3.24)
project(Player LANGUAGES CXX)

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(GSTREAMER REQUIRED IMPORTED_TARGET gstreamer-1.0>=1.20 gstreamer-app-1.0 gstreamer-video-1.0 gstreamer-tag-1.0)
pkg_check_modules(LIBASS REQUIRED IMPORTED_TARGET libass)
pkg_check_modules(PANGOCAIRO REQUIRED IMPORTED_TARGET pangocairo)

add_library(player SHARED
    ../common/LoadOptions.h
    ../common/PlayerApi.h
    ../common/SubtitleCachePolicy.h
    ../common/SubtitleProbe.h
    ../common/SubtitleProbe.cpp
    player.cpp
    core/Player.cpp
    core/Player.h
    subtitles/ExternalSubtitles.cpp
)
target_include_directories(player PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../common")
target_compile_features(player PRIVATE cxx_std_20)
target_link_libraries(player PRIVATE PkgConfig::GSTREAMER PkgConfig::LIBASS PkgConfig::PANGOCAIRO Threads::Threads)
target_compile_options(player PRIVATE -Wall -Wextra -Wpedantic)
target_link_options(player PRIVATE "LINKER:-z,defs")
set_target_properties(player PROPERTIES CXX_VISIBILITY_PRESET hidden)
install(TARGETS player LIBRARY DESTINATION .)
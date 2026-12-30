cmake_minimum_required(VERSION 3.25)

# Self-contained binary on Windows: static libs + static CRT. Must precede project().
if(CMAKE_HOST_WIN32 AND NOT DEFINED VCPKG_TARGET_TRIPLET)
  set(VCPKG_TARGET_TRIPLET "x64-windows-static" CACHE STRING "")
endif()

project(beatdown VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  add_compile_options(/W4 /utf-8 /EHsc)
else()
  add_compile_options(-Wall -Wextra)
endif()

# Sanitizer builds (Clang or GCC): e.g. -DBEATDOWN_SANITIZE=address,undefined or =thread.
# Only our own code is instrumented; the vcpkg libraries are linked as they are.
set(BEATDOWN_SANITIZE "" CACHE STRING "Comma-separated -fsanitize= list (empty: none)")
if(BEATDOWN_SANITIZE)
  if(MSVC)
    message(FATAL_ERROR "BEATDOWN_SANITIZE is only wired up for Clang and GCC")
  endif()
  # -fno-sanitize-recover makes UBSan abort on the first finding, so ctest sees a failure
  # instead of a log line nobody reads.
  add_compile_options(-fsanitize=${BEATDOWN_SANITIZE} -fno-sanitize-recover=all -fno-omit-frame-pointer -g)
  add_link_options(-fsanitize=${BEATDOWN_SANITIZE})
endif()

find_package(SndFile CONFIG REQUIRED)
find_package(mp3lame CONFIG REQUIRED)
find_package(CLI11 CONFIG REQUIRED)
find_package(FFMPEG REQUIRED)   # vcpkg's FindFFMPEG: FFMPEG_INCLUDE_DIRS / _LIBRARY_DIRS / _LIBRARIES
find_package(CURL REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(Threads REQUIRED)

add_library(beatdown_core STATIC
  src/core/version.cpp
  src/core/tags.cpp
  src/core/unicode.cpp
  src/core/decoder.cpp
  src/core/m4a_decoder.cpp
  src/core/id3v2.cpp
  src/core/scanner.cpp
  src/core/mp3_parse.cpp
  src/core/encoder.cpp
  src/core/mp3_encoder.cpp
  src/core/flac_encoder.cpp
  src/core/m4a_writer.cpp
  src/core/verifier.cpp
  src/core/content_check.cpp
  src/core/space.cpp
  src/core/settings.cpp
  src/core/scheduler.cpp
  src/core/converter.cpp
  src/core/report.cpp
  src/core/runner.cpp
  src/core/link_runner.cpp
  src/core/link.cpp
  src/core/ytdlp_fetcher.cpp
  src/core/soundcloud_parse.cpp
  src/core/soundcloud.cpp
  src/core/curl_client.cpp
)
target_include_directories(beatdown_core PUBLIC src)
target_link_libraries(beatdown_core PUBLIC SndFile::sndfile mp3lame::mp3lame Threads::Threads)
target_link_libraries(beatdown_core PRIVATE nlohmann_json::nlohmann_json CURL::libcurl)   # soundcloud_parse.cpp, curl_client.cpp
# FFmpeg decodes M4A (m4a_decoder.cpp) and copies AAC into one (m4a_writer.cpp); no public header includes it.
target_include_directories(beatdown_core PRIVATE ${FFMPEG_INCLUDE_DIRS})
target_link_directories(beatdown_core PUBLIC ${FFMPEG_LIBRARY_DIRS})
target_link_libraries(beatdown_core PRIVATE ${FFMPEG_LIBRARIES})
target_compile_definitions(beatdown_core PUBLIC BEATDOWN_VERSION="${PROJECT_VERSION}")
if(WIN32)
  target_compile_definitions(beatdown_core PUBLIC
    ENABLE_SNDFILE_WINDOWS_PROTOTYPES=1 NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
  target_sources(beatdown_core PRIVATE src/core/platform/win.cpp)
else()
  target_sources(beatdown_core PRIVATE src/core/platform/posix.cpp)
endif()

add_executable(beatdown src/cli/main.cpp)
target_link_libraries(beatdown PRIVATE beatdown_core CLI11::CLI11)

# What a release archive contains: `cmake --install build/<preset> --prefix <dir>`.
install(TARGETS beatdown RUNTIME DESTINATION .)
install(FILES LICENSE DESTINATION . RENAME LICENSE.txt)
include(cmake/ThirdPartyLicenses.cmake)
beatdown_install_licenses()

option(BEATDOWN_BUILD_TESTS "Build the test suite" ON)
if(BEATDOWN_BUILD_TESTS)
  find_package(Catch2 3 CONFIG REQUIRED)
  enable_testing()
  add_executable(beatdown_tests
    tests/test_version.cpp
    tests/test_tags.cpp
    tests/test_unicode.cpp
    tests/test_platform.cpp
    tests/fixtures.cpp
    tests/http_server.cpp
    tests/test_decoder.cpp
    tests/test_m4a_decoder.cpp
    tests/test_id3v2.cpp
    tests/test_scanner.cpp
    tests/test_mp3_parse.cpp
    tests/test_mp3_encoder.cpp
    tests/test_flac_encoder.cpp
    tests/test_m4a_writer.cpp
    tests/test_verifier.cpp
    tests/test_content_check.cpp
    tests/test_space.cpp
    tests/test_settings.cpp
    tests/test_scheduler.cpp
    tests/test_converter.cpp
    tests/test_report.cpp
    tests/test_runner.cpp
    tests/test_link_runner.cpp
    tests/test_cli.cpp
    tests/test_link.cpp
    tests/test_ytdlp_fetcher.cpp
    tests/test_soundcloud_parse.cpp
    tests/test_soundcloud.cpp
    tests/test_curl_client.cpp
  )
  target_link_libraries(beatdown_tests PRIVATE beatdown_core Catch2::Catch2WithMain ${FFMPEG_LIBRARIES})
  # The M4A fixtures are encoded with FFmpeg's own AAC/ALAC encoders and MP4 muxer.
  target_include_directories(beatdown_tests PRIVATE tests ${FFMPEG_INCLUDE_DIRS})
  target_compile_definitions(beatdown_tests PRIVATE BEATDOWN_BIN="$<TARGET_FILE:beatdown>")
  # Stands in for yt-dlp, so that no test needs the network.
  add_executable(fake_yt_dlp tests/fake_yt_dlp.cpp)
  target_compile_definitions(beatdown_tests PRIVATE FAKE_YT_DLP="$<TARGET_FILE:fake_yt_dlp>")
  add_dependencies(beatdown_tests beatdown fake_yt_dlp)
  include(Catch)
  catch_discover_tests(beatdown_tests)
endif()

# Upstream x64-linux, except that libsndfile and mpg123 are built with
# ThreadSanitizer. Used only by the `tsan` preset.
#
# TSan only sees memory accesses in code it compiled. beatdown opens files with
# libsndfile from several worker threads, and the races sf_open_mutex() guards
# against live inside libsndfile (and, on ARM, mpg123). With these two
# uninstrumented, removing that lock goes unnoticed; with them instrumented,
# TSan reports the races in psf_open_file within a few files.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)

set(VCPKG_CMAKE_SYSTEM_NAME Linux)

if(PORT MATCHES "^(libsndfile|mpg123)$")
  set(VCPKG_C_FLAGS "-fsanitize=thread")
  set(VCPKG_CXX_FLAGS "-fsanitize=thread")
  # Configure-time checks link small test programs; they need the TSan runtime too.
  set(VCPKG_LINKER_FLAGS "-fsanitize=thread")
endif()

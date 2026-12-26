# Building beatdown

beatdown builds the same way on all three operating systems. Release binaries for macOS 11+ (universal, arm64 and x86_64), Windows x64 and Linux (x86_64 and arm64) will be attached to [Releases](https://github.com/MarkusBecerra/beatdown/releases) when a version is tagged. Until then, build from source.

## Prerequisites

Everywhere, you need CMake 3.25 or newer, Ninja and a C++20 compiler.

On macOS and Linux you also need pkg-config, the autotools (autoconf, automake and libtool) and, for an x86_64 build, nasm, which FFmpeg uses for its assembly.

```
# macOS
brew install cmake ninja pkg-config autoconf automake libtool nasm

# Debian or Ubuntu
sudo apt-get install cmake ninja-build pkg-config autoconf automake libtool nasm
```

On Windows, install Visual Studio 2022 with the C++ workload and run everything from a Developer Command Prompt so MSVC is on the path. vcpkg fetches nasm itself there.

Cloning only brings the source code. The build downloads and compiles the audio libraries, but it can't install the tools above, or yt-dlp, which [YouTube links](usage.md#youtube-and-soundcloud-links) need.

## Build

```
git clone --recursive https://github.com/MarkusBecerra/beatdown.git
cd beatdown
./external/vcpkg/bootstrap-vcpkg.sh -disableMetrics
cmake --preset default
cmake --build --preset default
```

On Windows, bootstrap with `.\external\vcpkg\bootstrap-vcpkg.bat -disableMetrics` instead.

`--recursive` matters, because vcpkg is pinned as a git submodule under `external/vcpkg`. If you cloned without it, run `git submodule update --init` in the repository. Bootstrapping builds vcpkg itself, and the first `cmake --preset default` then uses it to build every dependency from source. FFmpeg is by far the slowest. Later configures reuse what's already built.

The binary ends up at `build/default/beatdown`, or `build\default\beatdown.exe` on Windows.

## Tests

The test suite uses Catch2 and runs through CTest:

```
ctest --preset default
```

CI (`.github/workflows/ci.yml`) builds and runs the suite on Ubuntu, macOS and Windows for every pull request and every push to `main`.

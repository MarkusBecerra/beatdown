# Licences

beatdown's own code is MIT-licensed (see [`LICENSE`](../LICENSE)).

## LGPL libraries

beatdown statically links four LGPL libraries:

| Library | Licence | What it does here |
|---|---|---|
| libmp3lame | LGPL-2.0 (vcpkg's port metadata says LGPL-2.0-only) | Encodes MP3. |
| libsndfile | LGPL-2.1-or-later | Reads WAV, AIFF and FLAC, and writes FLAC. |
| mpg123 | LGPL-2.1-or-later | libsndfile's MP3 decoder, used to check each converted MP3 against its source. |
| FFmpeg (libavformat, libavcodec, libswresample, libavutil) | LGPL-2.1-or-later | Decodes M4A and WebM, and writes M4A. Built without FFmpeg's GPL and non-free parts. |

The LGPL requires that you can relink beatdown against a different build of those libraries. This repository, together with the pinned `external/vcpkg` submodule that fixes their exact versions and build flags, is the complete recipe: `git clone --recursive` and the build commands in [building.md](building.md) reproduce the exact libraries any given release was linked against.

## BSD-style and other permissive libraries

Release binaries also contain libFLAC, libogg, libvorbis and opus (which libsndfile uses for FLAC and Ogg Vorbis/Opus), CLI11 and nlohmann-json (MIT), compiled in from their headers, and libcurl (curl licence) and zlib (Zlib), used to download from SoundCloud. On macOS and Linux they also contain OpenSSL (Apache-2.0). Their licences require their copyright notices to ship with the binaries. vcpkg installs each one's licence text as `share/<port>/copyright` under `build/<preset>/vcpkg_installed/<triplet>/`.

# beatdown

![CI](https://github.com/MarkusBecerra/beatdown/actions/workflows/ci.yml/badge.svg)

beatdown turns a folder of WAV, AIFF, FLAC or M4A files into MP3s that rekordbox and CDJs will play without complaint. It's made for the moment a batch of unreleased tracks lands in your Downloads folder and you want them on a USB stick before the gig. Point it at the folder and it encodes everything in parallel to 320 kbps CBR MP3, or to lossless FLAC if your players take it. Tags come along, and every output is checked against its source before beatdown calls it done.

It can also take a YouTube or SoundCloud link, for the edits and one-offs that never made it to a store.

It runs on macOS, Windows and Linux. Everything happens on your own machine, and your music is never uploaded anywhere.

## Install

On Linux, or an Apple Silicon Mac with macOS 15 or newer, use [Homebrew](https://brew.sh). It also installs what YouTube links need:

```
brew install markusbecerra/tap/beatdown
```

On Windows or any other Mac, download the archive for your system from [Releases](https://github.com/MarkusBecerra/beatdown/releases) and unpack it. It's one program with nothing else to install, except [for YouTube links](#from-a-link). The program isn't signed, so your system may refuse to open it the first time:

- **Windows:** choose **More info**, then **Run anyway**.
- **Mac:** run `xattr -d com.apple.quarantine beatdown` in the folder you unpacked.

### Build it yourself

You'll need CMake 3.25 or newer, Ninja and a C++20 compiler, plus a few tools that the dependencies need to build. On macOS:

```
brew install cmake ninja pkg-config autoconf automake libtool nasm
git clone --recursive https://github.com/MarkusBecerra/beatdown.git
cd beatdown
./external/vcpkg/bootstrap-vcpkg.sh -disableMetrics
cmake --preset default
cmake --build --preset default
```

The first configure builds every dependency from source, FFmpeg included, so it takes a while. Later builds are quick. The binary ends up at `build/default/beatdown`. Linux and Windows are nearly the same; [docs/building.md](docs/building.md) has the details.

## Usage

```
beatdown <source> [destination] [options]
```

The simplest run converts a folder to 320 kbps MP3s:

```
beatdown ~/Downloads/"Patreon Sept Drop" "/Volumes/USB/Patreon Sept Drop"
```

If everything goes to the same place, save that folder once and leave it out from then on:

```
beatdown --set-destination ~/Music/Converted
beatdown ~/Downloads/"Patreon Sept Drop"
```

Run it again later and it only converts what's new, so it's fine to point it at a folder that keeps growing. Add `--dry-run` to see the plan without writing anything, or `--format flac` for lossless output.

Promo drops often arrive untagged, with the artist and title in the filename and the mastering engineer's export suffix stuck on the end. `--tag-from-name` splits "Artist - Title" into tags, and `--strip-suffix` trims the leftover text:

```
beatdown ~/Downloads/"Patreon Sept Drop" "/Volumes/USB/Patreon Sept Drop" \
    --tag-from-name --strip-suffix " Mastered_Master"
```

That tags `simple fact - slipz Mastered_Master.wav` with artist "simple fact" and title "slipz". The filename itself stays as it was.

### From a link

```
beatdown "https://soundcloud.com/artist/some-edit" "/Volumes/USB/Edits" --format flac
```

SoundCloud links work on their own. YouTube links need [yt-dlp](https://github.com/yt-dlp/yt-dlp/wiki/Installation), a separate free program that does the downloading. Keep the quotes, because most shells trip over the `?` and `&` in a link.

One command installs yt-dlp and Deno, which yt-dlp needs for YouTube. Run it again to update them:

| System | Command |
|---|---|
| macOS | `brew update && brew install yt-dlp` |
| Windows | `winget install yt-dlp.yt-dlp` |
| Linux | `uv tool install --force --python 3.13 --upgrade "yt-dlp[default,deno]"` |

The macOS command needs [Homebrew](https://brew.sh). The Linux one needs [uv](https://docs.astral.sh/uv/getting-started/installation/), and is also the one to use on an Intel Mac or macOS 14 and older. Open a new terminal afterwards. If beatdown still can't find yt-dlp after the uv command, run `uv tool update-shell` and open another.

YouTube changes often, and a yt-dlp that's a few weeks old can already fail. If yours is missing or looks out of date, beatdown says so and shows the command.

What YouTube and SoundCloud stream is lossy, so beatdown warns you every time. If a SoundCloud artist turned downloads on, `--cookies-from-browser` with yt-dlp can get the file they uploaded. `--format flac` is the better choice if your players take it: the file is bigger, but it isn't compressed a second time, as an MP3 is. `--format m4a` isn't either, and stays small: it keeps the site's own AAC audio untouched.

YouTube's terms don't allow downloading, and SoundCloud's only do where the artist has turned it on. Stick to music you have permission to use.

`beatdown --help` lists every option. [docs/usage.md](docs/usage.md) explains them properly, along with exit codes, what Ctrl-C does, and how to add beatdown to your file manager's right-click menu.

## A few things worth knowing

beatdown won't convert MP3s from your disk. Re-encoding audio that's already been compressed only makes it worse, so it refuses and tells you why.

It won't invent a missing drive either. If `/Volumes/USB` isn't mounted, beatdown stops with an error instead of quietly creating a folder by that name on your boot disk.

If you use `--overwrite` on a track rekordbox has already analysed, re-analyse it afterwards, because rekordbox can hang on to the old analysis.

**Loud masters.** A master that peaks right at 0 dBFS can decode slightly over full scale once it's an MP3. A little of that is inaudible, but beatdown flags any file that goes past +1 dBFS in its end-of-run summary. Exporting at −1 dBTP avoids the problem for most tracks. The measurements behind these numbers are in [docs/club-readiness-measurements.md](docs/club-readiness-measurements.md).

One check is worth doing yourself the first time. MP3 decoders don't quite agree on where a track starts, so set a hot cue on a kick in rekordbox, export to USB, and make sure it still lands on the kick on the CDJ.

## Working on the code

Start with [ARCHITECTURE.md](ARCHITECTURE.md), which maps out the repository and follows a conversion from start to finish. CI builds beatdown and runs the test suite on macOS, Windows and Linux for every pull request and every push to `main`.

## Licence

beatdown is MIT-licensed. It statically links some LGPL libraries (LAME, libsndfile, mpg123 and parts of FFmpeg); [docs/licenses.md](docs/licenses.md) covers what that means for you and how to relink against your own builds of them.

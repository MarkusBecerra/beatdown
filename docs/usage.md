# Using beatdown

This is the long version of the README's Usage section: every option, how beatdown behaves when things go wrong, and a few recipes for running it without a terminal.

## Options

```
beatdown <source> [destination] [options]
beatdown --set-destination <folder>

  <source>          folder (or single file) of WAV / AIFF / FLAC / M4A files,
                    or a YouTube or SoundCloud link
  <destination>     folder to write into; its last component is created if missing
                    (default: the one saved with --set-destination)

  --set-destination FOLDER
                    save a folder to use whenever no destination is given, then exit
  --format mp3|flac|m4a
                    output format (default: mp3, 320 kbps CBR; flac is lossless;
                    m4a is for links only and keeps the site's own AAC audio)
  --bitrate KBPS    MP3 CBR bitrate: 128, 160, 192, 224, 256 or 320 (default: 320)
  --vbr N           MP3 VBR at LAME quality N: 0 (best) to 3, or 5 to 8 (instead of --bitrate)
  --jobs N          parallel encodes (default: all hardware threads)
  --overwrite       re-encode even if the output exists and is up to date
  --no-recursive    only the top level of <source>
  --tag-from-name   derive Artist/Title from "Artist - Title" filenames when untagged
  --strip-suffix S  drop trailing text S from the derived Title (repeatable)
  --use-yt-dlp      download SoundCloud links with yt-dlp too, instead of
                    beatdown's own downloader
  --yt-dlp PATH     where the yt-dlp program is (default: the one on PATH);
                    implies --use-yt-dlp
  --cookies-from-browser NAME
                    download links signed in as you are in that browser, e.g. firefox
                    (through yt-dlp)
  --dry-run         show the plan, write nothing
  --quiet / --verbose
  --version / --help
```

`--dry-run` lists what would be converted, with an estimated output size, and what would be skipped. `--quiet` prints only errors, failures and the final summary. `--verbose` adds the skipped files and the encoder settings used for each file. (beatdown links LAME as a library rather than running the `lame` program, so there's no command line to show, only the settings.)

The bitrate and VBR ranges are narrower than LAME allows on purpose. Nobody plays sub-128 kbps files in a club, and beatdown can't reliably check the audio of those outputs: below 128 kbps CBR, LAME may leave out the tag its own gapless decoding relies on, and VBR levels 4 and 9 measured outside the level check's tolerance on bright material.

## Exit codes

| Code | Meaning |
|---|---|
| 0 | Everything was converted or skipped. |
| 1 | At least one file failed, a link couldn't be downloaded, or there wasn't enough free space (this includes a `--dry-run` that shows the space would run out). |
| 2 | Bad arguments, no destination given or saved, an unsupported link, yt-dlp isn't installed, or the destination's parent folder doesn't exist. |
| 130 | Interrupted with Ctrl-C. |

However quiet the run, the summary at the end lists every failed file and the reason, so you don't have to scroll back through a long batch to find the few that went wrong.

## How it behaves

### Existing files are skipped

If an output already exists, its source is skipped and reported. That makes re-running on a folder you've already converted cheap: only new files get encoded. `--overwrite` forces everything to be re-encoded. If rekordbox has already analysed a track you overwrite, re-analyse it (or remove and re-add it), since rekordbox can keep the old analysis.

### The destination can be saved

`beatdown --set-destination ~/Music/Converted` saves a folder, and `beatdown <source>` then writes there and says so. A destination on the command line still wins. Everything goes straight into the saved folder, just as if you had typed it, so two batches with a `Track 01.wav` each would share one `Track 01.mp3`, and the second is skipped.

To change the folder, run `--set-destination` again. To forget it, delete the file it's kept in: `~/.config/beatdown/destination` on macOS and Linux (or under `$XDG_CONFIG_HOME`), `%APPDATA%\beatdown\destination` on Windows.

### It only creates the last folder of the destination

beatdown creates the destination folder if it's missing, but not its parents. If you ask for `/Volumes/USB/Promos` and the USB drive isn't mounted, it stops with an error. Without that rule, a missing drive would quietly turn into a folder called `/Volumes/USB` on your boot disk.

### It checks free space first

Before writing anything, beatdown estimates the total output size from the source files' headers and refuses to start unless the destination has that much free space plus a 10% margin. `--dry-run` shows the same estimate. If the disk fills up mid-run anyway, the file that hit the limit fails and beatdown stops starting new encodes, reporting "Stopped early: destination disk is full", rather than failing every remaining file one at a time.

### Ctrl-C cleans up after itself

The first Ctrl-C stops new encodes, aborts the ones in progress, deletes their temporary files, prints the summary and exits with 130. A second Ctrl-C quits immediately without cleaning up, which can leave a hidden `.beatdown-….part` file in the destination. That file is safe to delete.

### Two sources that would produce the same output

`Track.wav` and `Track.aiff` in the same folder would both become `Track.mp3`. The first in name order wins, and the other is reported as skipped ("same output as Track.aiff").

beatdown also never lets an output replace a source. Converting `Track.wav` to FLAC inside the source folder would produce `Track.flac`, so if that's already one of your sources, the conversion is skipped, with or without `--overwrite`. This holds even when the names only look different, for example when they use different Unicode normalization forms or the destination is reached through a symlink, on a filesystem such as APFS that treats them as one file. If beatdown can't tell whether an existing output is one of your sources, it skips that file and says so ("cannot check whether the output is a source file").

### MP3 sources are refused

A file that's already MP3 fails with "source is MP3 data — not re-encoding lossy audio", even if it's been renamed to `.wav`. Re-encoding lossy audio only adds more loss. Opus is refused for the same reason. [Links](#youtube-and-soundcloud-links) are the one exception.

## YouTube and SoundCloud links

```
beatdown "https://www.youtube.com/watch?v=..." ~/Music/Edits --format flac
```

One link is one track. Playlists, sets, channels and profiles aren't supported yet; a video link that also mentions a playlist gives you just the video.

**What you need.** Nothing for SoundCloud: beatdown downloads it itself. YouTube needs [yt-dlp](https://github.com/yt-dlp/yt-dlp/wiki/Installation) on your `PATH`, or `--yt-dlp PATH`. yt-dlp also needs [Deno](https://github.com/yt-dlp/yt-dlp/wiki/EJS). The [README](../README.md#from-a-link) has one command for each system that installs or updates both, and beatdown shows it when yt-dlp is missing, can't find Deno or looks out of date. YouTube changes often, so if its links stop working, update yt-dlp first. If SoundCloud links stop working, add `--use-yt-dlp` to download them with yt-dlp instead.

**What you get.** beatdown takes the best audio the site offers and saves it as served. On YouTube that's usually Opus at about 128 kbps. On SoundCloud it's the stream, usually AAC at about 160 kbps. Thirty-second previews and copy-protected tracks are refused.

**MP3, FLAC or M4A.** MP3 is the default. A FLAC holds the audio as the site sent it. The one change is that peaks over full scale, which lossy streams of loud tracks can have, are clipped, as they would be on playback. An MP3 is compressed a second time and loses a little more. None of them can bring back what the site already threw away.

`--format m4a` copies the site's AAC audio into an ordinary `.m4a` file without compressing it again. That gives the smallest file with nothing more lost. It always takes the AAC stream, even if the site also has Opus or the artist's original file. SoundCloud streams AAC at about 160 kbps, and YouTube usually has AAC at about 128 kbps. If a link has no AAC, beatdown says so and stops; use MP3 or FLAC for that one. Files and folders on your computer can't be converted to M4A.

**Signing in.** Some things are only there for signed-in users: many artists' original files on SoundCloud, and the higher bitrates that come with Go+ and YouTube Premium. `--cookies-from-browser firefox` lets yt-dlp use the sign-in from your browser, so with this option SoundCloud links go through yt-dlp too. beatdown passes the name on and never looks at the cookies itself.

**Names and tags.** The file is called "Artist - Title", from what the site says, and tagged the same way. If that file is already in the destination, the link is skipped without downloading. `--dry-run` looks the track up and shows what it would do.

**Safety.** The download goes into a private temporary folder that's deleted at the end, also after a failure or Ctrl-C. A download shorter than the length the site gives is refused.

**Permission.** YouTube's terms don't allow downloading without permission. SoundCloud's only allow it where the uploader has turned downloads on. Only use this for music you have permission to use.

## Formats

### MP3 sample rates

44.1 and 48 kHz sources keep their sample rate. Anything higher is resampled to 48 kHz and anything lower to 44.1 kHz, because those are the only rates at which a 320 kbps MP3 exists.

### FLAC bit depth

16- and 24-bit sources are written bit for bit. 32-bit integer and 32-bit float sources become 24-bit FLAC, because libsndfile's FLAC writer stops at 24 bits.

### M4A (AAC and Apple Lossless)

beatdown reads `.m4a` files holding either ALAC or AAC. Like every other format, they're recognised by their content, so an M4A renamed to `.wav` is still read correctly.

ALAC is lossless, so a FLAC made from it decodes to exactly the same samples. AAC is lossy in its own right: an MP3 made from AAC carries both sets of losses, and a FLAC made from AAC is a perfect copy of the decoded AAC, not of the original master. It's written as 24-bit, like any float source.

Either way, the encoder's priming and padding are trimmed so the output is exactly as long as the original, and the title, artist, album, year, track number, genre and comment tags carry over.

Other codecs inside an MP4 container, such as AC-3 or MP3, are refused by name. A file whose audio ends before its index says it should (usually an interrupted download) fails with "the audio ends early" rather than producing a short track. Damage that FFmpeg's decoder reports, or that shows up as a packet of the wrong length, fails the file too. AAC and ALAC have no checksum, though, so some damage, typically a single flipped bit, decodes without any sign of trouble, and no converter can catch it.

Decoding always goes through FFmpeg's own AAC and ALAC decoders, never Apple's AudioToolbox, so a given file converts identically on every OS.

## Audio quality

A measurement pass on synthetic test material (sine sweeps, noise and a few synthesised loud loops, not real songs) found the defaults transparent: the 320 kbps MP3 kept its level, stayed flat to 20 kHz and kept the stereo image, and FLAC output was bit-exact. Real music will vary, but that's a fair baseline for what LAME does at these settings. The full report is [club-readiness-measurements.md](club-readiness-measurements.md).

On top of that, every file beatdown converts has its audio checked against the source before it gets its final name. The check decodes the output and compares the per-second level (below 16 kHz, so the MP3's deliberate cutoff above that doesn't throw it off), the total length and the channel count. That catches the failures that matter most, such as a silent, truncated or one-channel conversion. It isn't a guarantee against every possible kind of corruption.

### Loud masters

A master peaking near 0 dBFS decodes slightly over full scale as an MP3: around +0.5 dB on a handful of samples for a typical loud master, which measured tens of dB below the music and is inaudible on a club system. beatdown flags anything above +1.0 dBFS in the run summary. A −1 dBTP export avoids the overs for typical masters. An unusually bright or hard-clipped master can still show a couple, since much of its energy sits above 20 kHz, where the MP3 removes it anyway.

### Cue points on CDJs

MP3 decoders don't all agree on where the stream starts. LAME's own decoder and Apple's differ by a constant 23 ms, depending on whether the decoder reads LAME's gapless tag. Set a hot cue exactly on a kick in rekordbox, export to USB, and check that the cue still lands on the transient on the CDJ.

### Checking the encoder settings yourself

beatdown uses the same LAME settings as `lame --cbr -b 320 -q 0 --add-id3v2`. To check that independently before you trust a whole library to it, encode a file with the `lame` tool and compare:

```
brew install lame
lame --cbr -b 320 -q 0 --add-id3v2 in.wav out.mp3
afinfo out.mp3
afinfo <beatdown-output>.mp3
```

Import `out.mp3` into rekordbox and confirm it shows 320 kbps. The bitrate, sample rate and channel layout `afinfo` reports should match beatdown's output.

## Running it from your file manager

There's no GUI yet, but each OS has a cheap way to run beatdown from a right-click menu.

### macOS

In Automator, create a new Quick Action. Set "Workflow receives" to *files or folders* in *Finder*, add a "Run Shell Script" action with "Pass input" set to *as arguments*, and use:

```sh
for f in "$@"; do /usr/local/bin/beatdown "$f" "${f%/}-mp3"; done
```

Save it as something like "Convert to MP3", then right-click a folder in Finder and pick Quick Actions → Convert to MP3. Change the path if `beatdown` lives somewhere other than `/usr/local/bin`.

### Windows

Create `%APPDATA%\Microsoft\Windows\SendTo\beatdown.cmd` containing:

```bat
beatdown.exe %1 "%~1-mp3"
pause
```

Put `beatdown.exe` on your `PATH`, or use its full path in the script. Then right-click a folder and pick Send to → beatdown. The `pause` keeps the window open so you can read the summary.

### Linux (Nautilus)

Save the same loop as the macOS recipe, with `beatdown` on your `PATH`, as an executable script in `~/.local/share/nautilus/scripts/`, for example `~/.local/share/nautilus/scripts/Convert to MP3`, and `chmod +x` it. Right-click a folder in Nautilus and pick Scripts → Convert to MP3.

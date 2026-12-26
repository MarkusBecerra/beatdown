# `.github/workflows/`: CI and releases

Two GitHub Actions workflows. One builds and tests every pull request, and every push to `main`, on Linux (x86_64 and arm64), macOS and Windows. The other turns a version tag into downloadable release binaries.

Both build exactly the way a developer does locally (`cmake --preset …`, then `cmake --build --preset …`), through the vcpkg submodule in [`external/`](../../external/README.md). There is no separate CI-only build recipe.

## `ci.yml`: build and test pull requests and `main`

**When:** on each pull request commit, and on each push to `main`, such as a merge. A push to a branch with no open PR doesn't run CI, so open a PR (a draft is fine) to have a branch checked, or start a run by hand from the Actions tab. A PR's newer commit cancels its older run if that run is still going, which spares runners, above all the scarce macOS ones. Runs on `main`, and runs started by hand, are never cancelled.

**What:** a `build` job, run as a matrix on `ubuntu-22.04`, `ubuntu-22.04-arm`, `macos-latest` (Apple Silicon) and `windows-latest`. Each leg:

1. Checks out the repository *with submodules*, because vcpkg is a submodule.
2. Restores the vcpkg binary cache (explained below).
3. Installs the OS's build tools:
   - Linux: `apt`, including `nasm`, which FFmpeg's x86-64 assembly needs.
   - macOS: `brew`. No `nasm`, since the target is arm64.
   - Windows: the MSVC environment, via [`../actions/msvc-env`](../actions/msvc-env/README.md).
4. Bootstraps vcpkg, configures (`cmake --preset default`) and builds.
5. Runs the whole test suite (`ctest --preset default`, which prints output only for failing tests).
6. Uploads the built executable as an artifact named `beatdown-<os>`, handy for trying a branch's binary without building it.

**Sanitizers and clang-tidy.** Three more jobs run on `ubuntu-24.04` with Clang:

- **ASan + UBSan** builds the `asan` preset and runs the whole suite. AddressSanitizer catches out-of-bounds reads and writes, use-after-free, use-after-return and leaks. UndefinedBehaviorSanitizer catches signed overflow, bad shifts, misaligned pointers, invalid enum and bool values, and similar. The build uses `-fno-sanitize-recover`, so the first UB finding fails the test instead of printing a line nobody reads.
- **TSan** builds the `tsan` preset and runs the whole suite. ThreadSanitizer catches data races, meaning two threads touching the same memory, at least one of them writing, with nothing ordering the two. It uses the `x64-linux-tsan` triplet so that libsndfile is instrumented too (see [`triplets/`](../../triplets/README.md)). The job lowers `vm.mmap_rnd_bits` first, because Clang 18's TSan can't start on the runner's default setting.
- **clang-tidy** configures the `default` preset, which writes `compile_commands.json`, and runs clang-tidy over `src/` with the checks in [`.clang-tidy`](../../.clang-tidy). Any warning fails the job. That file lists the checks left out and why.

Sanitizers only check code that actually runs, so they are only as good as the tests. They also only see inside code compiled with them. The vcpkg libraries are uninstrumented, apart from libsndfile and mpg123 in the TSan build, so a bug inside FFmpeg won't show up here.

The sanitizer jobs build their dependencies with Clang, so they keep their own vcpkg cache (`vcpkg-Linux-clang-<triplet>-…`). clang-tidy shares the ASan job's.

**The slow part is "Configure".** That's when vcpkg compiles every dependency from source: libsndfile and its codecs, LAME, FFmpeg, CLI11 and Catch2. With a warm cache it takes seconds to a couple of minutes. When the dependency set changes it rebuilds, and FFmpeg alone takes roughly 5 minutes on Linux and macOS, and about 13 on Windows.

**The cache:**
- vcpkg writes each finished package as a zip into `.vcpkg-cache/`, the directory named by `VCPKG_DEFAULT_BINARY_CACHE`. `actions/cache` saves and restores that directory.
- The cache key is the OS and CPU architecture plus a hash of `vcpkg.json`. `vcpkg.json` also pins the vcpkg baseline, so any change of dependencies or versions produces a new key.
- If the exact key misses, the `restore-keys` prefix restores the newest older cache anyway. vcpkg then reuses every package whose inputs didn't change and rebuilds only the rest.
- The cache is saved only when a job finishes. A PR run cancelled by a newer commit saves nothing, so on a PR that changes `vcpkg.json`, quick successive commits each rebuild the changed dependencies until one run gets through.

## `release.yml`: from a tag to a GitHub release

**When:**
- On pushing a tag that starts with `v`, for example `v0.2.0`. This is the only run that publishes anything.
- As a dry run, on pull requests that touch the release recipe (this file, `cmake/`, `packaging/`, `triplets/`, `CMakePresets.json` or `vcpkg.json`), and by hand from the Actions tab. A dry run builds and checks all four archives, names them `beatdown-dev-…`, installs them through Homebrew, and stops before the publish job.

```mermaid
flowchart LR
    tag["push a tag v*"] --> linux & macos & windows
    linux["linux job, x86_64 and arm64<br/>ubuntu-22.04 and -arm<br/>build, tests off"] -->|beatdown-TAG-linux-ARCH.tar.gz| homebrew
    macos["macos job<br/>build arm64, then x64<br/>lipo into one universal binary"] -->|beatdown-TAG-macos-universal.tar.gz| homebrew
    windows["windows job<br/>MSVC env, static CRT"] -->|beatdown-TAG-windows-x64.zip| publish
    homebrew["homebrew job, Linux and macOS<br/>brew install, brew test"] --> publish
    publish["publish job<br/>checksums the four archives,<br/>writes the Homebrew formula,<br/>creates a draft GitHub release<br/>with generated notes"]
```

**What's in an archive:** one folder, `beatdown-<tag>-<os>/`, holding the executable, `LICENSE.txt`, `THIRD-PARTY-NOTICES.txt` and a `licenses/` folder with the licence of every library linked into the binary. Each job gets these from `cmake --install`, so the list of files lives in `CMakeLists.txt` and [`cmake/ThirdPartyLicenses.cmake`](../../cmake/ThirdPartyLicenses.cmake), not here. That module fails the build if a bundled library's licence is missing, and warns about any library vcpkg installed that it hasn't been told about.

- **Linux:** runs once per architecture, x86_64 and arm64, each on a runner of its own kind. It builds with the `default` preset, with tests switched off (`-DBEATDOWN_BUILD_TESTS=OFF`), strips symbols and debug information from the executable (`cmake --install --strip`), and packs the archive as a `.tar.gz`.
- **macOS:** builds twice, with the `macos-arm64` and then the `macos-x64` preset. Each uses its own vcpkg triplet from [`triplets/`](../../triplets/README.md) and targets macOS 11 or later. `lipo` then merges the two into one *universal* executable, and checks that both architectures made it in. The x64 half cross-compiles FFmpeg's x86-64 assembly, which is why this job installs `nasm` and the CI macOS leg doesn't.
- **Windows:** same as Linux but without the stripping (MSVC keeps debug information in a separate `.pdb`), zipped. The vcpkg triplet is `x64-windows-static`, selected in the top-level `CMakeLists.txt`. It links all libraries and the C runtime statically, so the `.exe` runs on a machine with nothing installed.
- **Every job runs the binary it built** with `--version`. On a tag, the job fails if the output isn't `beatdown <tag without the v>`, which catches a tag pushed before the version bump. On macOS both halves run: the x86_64 one under Rosetta.
- **Homebrew:** fills in [`packaging/homebrew/beatdown.rb.in`](../../packaging/homebrew/beatdown.rb.in) for the archives just built, installs it with `brew` on Linux and an Apple Silicon Mac, and checks that yt-dlp and Deno came along.
- **Publish:** runs only for a tag. It waits for all the other jobs, writes `SHA256SUMS.txt` and `beatdown.rb` (the Homebrew formula with the real download links), and creates a *draft* release with automatically generated notes. Nothing is public until someone opens the draft on the Releases page and presses Publish. It's the only job that needs write permission to the repository.

**Publishing a release:**

1. Tag a commit that is on `main`, so CI has already passed for it, and push the tag, for example `git tag v0.2.0 && git push origin v0.2.0`, and wait for the workflow.
2. Open the draft on the Releases page, try the archives, and press Publish.
3. Copy the release's `beatdown.rb` to `Formula/beatdown.rb` in the [homebrew-tap](https://github.com/MarkusBecerra/homebrew-tap) repository. Do this after publishing, because a draft's files can't be downloaded.

**Worth knowing:**
- The release workflow does *not* run the tests. It relies on CI having passed for the same commit, another item on the deferred list.
- The Linux and Windows jobs use the same cache key as CI (`vcpkg-<OS>-<arch>-default-<hash>`), so a release can reuse packages that CI already built. macOS gets a separate `macos-universal` key because it builds two triplets.

## No `.github/README.md`

This page is `.github/workflows/README.md`, not `.github/README.md`, on purpose. GitHub shows a `.github/README.md` *instead of* the repository's real README on its front page. The overview of `.github/` as a whole lives in the root [`ARCHITECTURE.md`](../../ARCHITECTURE.md).

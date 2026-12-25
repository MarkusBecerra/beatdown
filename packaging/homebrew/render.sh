#!/usr/bin/env bash
# Prints the Homebrew formula for a set of release archives.
#   render.sh VERSION NAME BASE_URL ARCHIVE_DIR
# VERSION is what `beatdown --version` prints, NAME is the archives' common prefix (beatdown-v0.2.0),
# and BASE_URL is where the archives in ARCHIVE_DIR will be downloaded from.
set -euo pipefail
version="$1" name="$2" base_url="$3" archives="$4"

checksum() { openssl dgst -sha256 -r "$archives/$name-$1.tar.gz" | cut -d' ' -f1; }
macos="$(checksum macos-universal)"
arm64="$(checksum linux-arm64)"
x86_64="$(checksum linux-x86_64)"

sed -e "s|@VERSION@|$version|" -e "s|@NAME@|$name|" -e "s|@BASE_URL@|$base_url|" \
    -e "s|@SHA256_MACOS_UNIVERSAL@|$macos|" -e "s|@SHA256_LINUX_ARM64@|$arm64|" -e "s|@SHA256_LINUX_X86_64@|$x86_64|" \
    "$(dirname "$0")/beatdown.rb.in"

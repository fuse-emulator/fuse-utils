#!/bin/sh
# Exercise the public libspectrum WAV I/O integration in both audio tools.
set -e

srcdir=${UTILS_TEST_SRCDIR:-.}
topbuilddir=${UTILS_TEST_TOPBUILDDIR:-.}
fixture="$srcdir/tests/fixtures/tap-standard.tap"
tmpdir=`mktemp -d`
trap 'rm -rf "$tmpdir"' 0 INT TERM

"$topbuilddir/tape2wav" "$fixture" "$tmpdir/direct.wav"
"$topbuilddir/tape2wav" "$fixture" - > "$tmpdir/stdout.wav"
cmp "$tmpdir/direct.wav" "$tmpdir/stdout.wav"
# Separate producer status from the pipe consumer's status.
( "$topbuilddir/tape2wav" "$fixture" - && touch "$tmpdir/pipe-ok" ) |
  dd of="$tmpdir/pipe.wav" 2>/dev/null
test -f "$tmpdir/pipe-ok"
cmp "$tmpdir/direct.wav" "$tmpdir/pipe.wav"

"$topbuilddir/audio2tape" "$tmpdir/direct.wav" "$tmpdir/audio.csw"
test -s "$tmpdir/audio.csw"

printf 'not a WAV file' > "$tmpdir/invalid.wav"
if "$topbuilddir/audio2tape" "$tmpdir/invalid.wav" "$tmpdir/invalid.csw" \
     2>/dev/null; then
  echo "audio2tape accepted invalid WAV input" >&2
  exit 1
fi
if "$topbuilddir/tape2wav" "$fixture" "$tmpdir/missing/output.wav" \
     2>/dev/null; then
  echo "tape2wav ignored an output error" >&2
  exit 1
fi

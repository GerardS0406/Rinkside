#!/bin/bash
# A local, video-only decoder from the same pinned SDK sources as the XMA decoder.
# FFmpeg's makefiles require a path without spaces. Its SDK copy also carries
# checked-in configuration headers, so configure a private copy.
set -euo pipefail
cd "$(dirname "$0")/../../.."
src="${REXSDK_DIR:?Set REXSDK_DIR}/thirdparty/FFmpeg"
out=out/macos/menu-decoder
if [[ -x "$out" && "$out" -nt "$0" && "$out" -nt "$src/configure" ]]; then exit 0; fi
tmp=$(mktemp -d /tmp/rinkside-menu.XXXXXXXX)
trap 'rm -rf "$tmp"' EXIT
cp -R "$src/." "$tmp/"
(
    cd "$tmp"
    ./configure --disable-everything --disable-autodetect --disable-network --disable-doc \
        --disable-debug --disable-ffplay --disable-ffprobe --disable-avdevice --disable-postproc \
        --enable-protocol=file,pipe --enable-demuxer=matroska --enable-decoder=vp9 \
        --enable-encoder=rawvideo --enable-muxer=rawvideo --enable-filter=crop,split,format,extractplanes,alphamerge,scale \
        --extra-cflags="-mmacosx-version-min=15.0" --extra-ldflags="-mmacosx-version-min=15.0"
    make -j"${NHL_BUILD_JOBS:-6}" ffmpeg
)
cp "$tmp/ffmpeg" "$out"

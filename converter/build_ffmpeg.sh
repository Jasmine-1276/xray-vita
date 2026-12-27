#!/bin/bash
# Makes the small ffmpeg.exe that turns the game's movies into H.264: only what is needed, and nothing under the GPL. On Linux or WSL, needs mingw-w64-gcc.
# Not needed: any ffmpeg.exe 5.1 or later with h264_mf does.
#   bash converter/build_ffmpeg.sh OUT_FOLDER
set -e
OUT=$(realpath "${1:?name the output folder}"); V=9.1; WORK=${WORK:-/tmp/xray_ffmpeg}
mkdir -p "$WORK" "$OUT"; cd "$WORK"
[ -f ffmpeg-$V.tar.xz ] || curl -fLO https://ffmpeg.org/releases/ffmpeg-$V.tar.xz
echo "1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433  ffmpeg-$V.tar.xz" | sha256sum -c
[ -d ffmpeg-$V ] || tar -xf ffmpeg-$V.tar.xz
cd ffmpeg-$V
./configure --target-os=mingw32 --arch=x86_64 --enable-cross-compile --cross-prefix=x86_64-w64-mingw32- --disable-x86asm \
  --disable-autodetect --disable-everything --disable-doc --disable-debug --disable-network --disable-ffplay --disable-ffprobe \
  --enable-mediafoundation --enable-d3d11va --enable-dxva2 --enable-hwaccel=h264_d3d11va,h264_d3d11va2,h264_dxva2 \
  --enable-decoder=theora,h264 --enable-encoder=h264_mf --enable-demuxer=ogg,mov --enable-muxer=h264 --enable-parser=h264 \
  --enable-protocol=file,pipe --enable-filter=scale,fps,format,crop,pad,tpad --enable-swscale --extra-ldflags=-static > configure.log
grep -E '^License' configure.log
make -j"$(nproc)" ffmpeg.exe > make.log 2>&1 || { tail -30 make.log; exit 1; }
cp ffmpeg.exe "$OUT/"; cp COPYING.LGPLv2.1 "$OUT/ffmpeg-licence.txt"
ls -l "$OUT/ffmpeg.exe"

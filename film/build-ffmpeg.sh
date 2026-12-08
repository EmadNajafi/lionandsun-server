#!/usr/bin/env bash
# Builds the parts of FFmpeg the cinema needs (reading films; no network, no
# encoders, LGPL only) as static libraries, then lsfilm.dll from them and
# lsfilm.c. The source is the official release, checked against its hash.
#   film/build-ffmpeg.sh          everything
#   film/build-ffmpeg.sh dll      only lsfilm.dll again
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
[ -f "$HERE/../env.sh" ] && source "$HERE/../env.sh" # our own paths; otherwise GCC (MinGW-w64) and nasm are on PATH
VER=8.1.4
SHA=8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac
W="${FFMPEG_WORK:-/e/pazhvak-dev/ffmpeg}" # where it is built; set FFMPEG_WORK to another folder
mkdir -p "$W/dl" && cd "$W"
# zlib (compressed subtitle tracks in mkv files) is used when its headers and
# libz.a are in $W/zlib; without it those tracks can't be read.
Z=(--disable-zlib); ZL=()
if [ -f "$W/zlib/libz.a" ]; then Z=(--enable-zlib --extra-cflags="-I$W/zlib" --extra-ldflags="-L$W/zlib"); ZL=("-L$W/zlib" -lz); fi
if [ "$1" != dll ]; then
  [ -f dl/ffmpeg-$VER.tar.xz ] || curl -fL --retry 5 -o dl/ffmpeg-$VER.tar.xz https://ffmpeg.org/releases/ffmpeg-$VER.tar.xz
  echo "$SHA *dl/ffmpeg-$VER.tar.xz" | sha256sum -c
  rm -rf ffmpeg-$VER
  xz -dc dl/ffmpeg-$VER.tar.xz | tar -xf -
  cd ffmpeg-$VER
  awk -f "$HERE/make-list.awk" ffbuild/library.mak > lm.new && mv lm.new ffbuild/library.mak
  mkdir -p bin && cp "$(which mingw32-make)" bin/make.exe && export PATH="$PWD/bin:$PATH"
  export TMPDIR="$W/tmp"; mkdir -p "$TMPDIR"
  ./configure --prefix="$W/out" --target-os=mingw32 --arch=x86_64 --cc=gcc --ar=gcc-ar --nm=gcc-nm --ranlib=gcc-ranlib --x86asmexe=nasm \
    --enable-static --disable-shared --disable-debug --disable-doc --disable-programs --disable-network --disable-autodetect \
    --disable-everything --disable-avdevice --disable-avfilter \
    --enable-w32threads --enable-d3d11va "${Z[@]}" --extra-cflags="-O2" \
    --enable-protocol=file \
    --enable-demuxer=matroska,mov,avi,mpegts,mpegps,flv,asf,mp3,srt,ass \
    --enable-decoder=h264,hevc,vp9,vp8,av1,mpeg4,msmpeg4v3,mpeg2video,mpeg1video,vc1,wmv3 \
    --enable-decoder=aac,aac_latm,ac3,eac3,dca,truehd,mlp,mp3float,mp2float,opus,vorbis,flac,alac,wmav2,wmapro,pcm_s16le,pcm_s24le,pcm_s16be,pcm_bluray,pcm_dvd \
    --enable-decoder=subrip,ass,ssa,movtext,webvtt,text \
    --enable-hwaccel=h264_d3d11va2,hevc_d3d11va2,vp9_d3d11va2,av1_d3d11va2,mpeg2_d3d11va2,vc1_d3d11va2 \
    --enable-hwaccel=h264_d3d11va,hevc_d3d11va,vp9_d3d11va,av1_d3d11va,mpeg2_d3d11va,vc1_d3d11va \
    --enable-parser=h264,hevc,vp9,vp8,av1,mpeg4video,mpegvideo,vc1,aac,aac_latm,ac3,dca,mlp,mpegaudio,opus,vorbis,flac \
    --enable-bsf=h264_mp4toannexb,hevc_mp4toannexb,aac_adtstoasc,vp9_superframe_split,av1_frame_merge,mpeg4_unpack_bframes
  make -j"$(nproc)"
  make install
fi
cd "$W"
export PKG="$W/out"
gcc -O2 -shared -s -o lsfilm.dll "$HERE/lsfilm.c" -I"$PKG/include" -L"$PKG/lib" \
  -lavformat -lavcodec -lswresample -lswscale -lavutil -static "${ZL[@]}" -lbcrypt -lole32 -luser32 -lstrmiids -luuid -static-libgcc
mkdir -p "$HERE/bin" && cp lsfilm.dll "$HERE/bin/"
ls -la "$HERE/bin/lsfilm.dll"

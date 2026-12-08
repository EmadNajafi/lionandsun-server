# lsfilm.dll

The small library that plays films in Lion and Sun's cinema: parts of
[FFmpeg](https://ffmpeg.org) 8.1.4 (unchanged) behind `lsfilm.c`. Both are under
the LGPL 2.1 or later (`FFmpeg-license.txt`).

To build it yourself on Windows, in Git Bash with MinGW-w64 GCC, `mingw32-make`
and `nasm` on PATH:

```bash
FFMPEG_WORK=/c/ffmpeg-build ./build-ffmpeg.sh
```

It downloads FFmpeg's source, checks it and writes `bin/lsfilm.dll`. Put that
in Lion and Sun's folder (`%LOCALAPPDATA%\Programs\Lion and Sun`) in place of
the one there.

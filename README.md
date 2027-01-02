Port of Xray engine 1.0 for the PS Vita, plays at a mostly locked 30 with a few dropped frames in heavy fights. requires GameOS and libshacccg. No original files are included and this project is not affiliated with GSC gameworld.

## Installation

Requirements:
   - 5gb of free space on your pc
   - 4.5gb of free space on your vita
   - a copy of S.T.A.L.K.E.R.: Shadow of Chernobyl (not enhanced edition)
   - GameOS and libshacccg installed on your ps vita
   - optional: the enhanced edition of SoC, for higher res movies, fullscreen menu art, and additional assets (button symbols, weapon wheel backgrounds and some miscellaneous art).

Procedure:
   - download xray_converter.exe and xray_game.vpk from the [releases page](https://github.com/Jasmine-1276/xray-vita/releases).
   - have ffmpeg for windows on your pc, version 5.1 or later (free, from [ffmpeg.org](https://ffmpeg.org/download.html)). the converter asks for the folder with ffmpeg.exe in it.
   - start xray-converter.exe and fill in the required fields, select which editions movies to use and if the zone reclamation project should be used, and to what degree.
   - afterwards, take the output folder (xrat) and place it in ux0:/data. the path to gamedata.db0 should be ux0:data/xray/gamedata.db0
   - install xray_game.vpk and start, first boot will take longer since the shaders will compile.
   - done.

On Linux:
   - the converter for Linux has no window, it is used in a terminal. it needs a 64-bit Intel/AMD PC.
   - install ffmpeg (5.1 or later), curl and vkd3d with your system's package manager. vkd3d 2.1 is the version it was tested with, the much older one in Ubuntu 22.04 to 26.04 and Debian 12 and 13 will most likely not work. on Arch: `sudo pacman -S ffmpeg curl vkd3d`
   - download xray_converter_linux and xray_game.vpk from the [releases page](https://github.com/Jasmine-1276/xray-vita/releases).
   - open a terminal in the folder with the download and allow it to run (only needed once):

         chmod +x xray_converter_linux

   - convert the game, with your own folders in the quotes:

         ./xray_converter_linux --all "/path/to/the/game" "/path/to/output"

   - these can be added at the end of that line:
      - `--zrp gameplay`, `--zrp fixes` or `--zrp off`: how much of the zone reclamation project is used (gameplay if you leave it out)
      - `--enhanced "/path/to/enhanced edition"`: uses the enhanced edition's art, with `--sharp-films` also its higher res movies
      - `--mod "/path/to/mod"`: adds a mod, can be given several times. later mods replace files of earlier ones
   - copy the xray folder from the output folder to ux0:data/ and go on as above.

## Building

The converter, on Windows with Visual Studio's C++ tools and CMake:

    cmake -S converter -B converter/build
    cmake --build converter/build --config Release

The result is `converter/build/Release/xray_converter.exe`.

The converter needs an `ffmpeg.exe` for the movies. If you want to build a small one from FFmpeg's source, on Linux or WSL with `curl`, `make` and mingw-w64's GCC
(Arch: `mingw-w64-gcc`, Debian and Ubuntu: `gcc-mingw-w64-x86-64`). These settings take in only what the converter needs, and nothing under the GPL:

    curl -fLO https://ffmpeg.org/releases/ffmpeg-9.1.tar.xz
    echo "1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433  ffmpeg-9.1.tar.xz" | sha256sum -c
    tar -xf ffmpeg-9.1.tar.xz
    cd ffmpeg-9.1
    ./configure --target-os=mingw32 --arch=x86_64 --enable-cross-compile --cross-prefix=x86_64-w64-mingw32- --disable-x86asm \
      --disable-autodetect --disable-everything --disable-doc --disable-debug --disable-network --disable-ffplay --disable-ffprobe \
      --enable-mediafoundation --enable-d3d11va --enable-dxva2 --enable-hwaccel=h264_d3d11va,h264_d3d11va2,h264_dxva2 \
      --enable-decoder=theora,h264 --enable-encoder=h264_mf --enable-demuxer=ogg,mov --enable-muxer=h264 --enable-parser=h264 \
      --enable-protocol=file,pipe --enable-filter=scale,fps,format,crop,pad,tpad --enable-swscale --extra-ldflags=-static
    make -j"$(nproc)" ffmpeg.exe
    cp COPYING.LGPLv2.1 ffmpeg-licence.txt

Name its folder in the converter.

The game, on Linux or WSL with VitaSDK:

    bash xray_vita/third_party/build.sh
    cmake -S xray_vita -B /tmp/xray_vita && cmake --build /tmp/xray_vita -j --target xray_game.vpk-vpk

The result is `/tmp/xray_vita/xray_game.vpk`.

## Credits and licences

- The engine and S.T.A.L.K.E.R. are GSC Game World's; the licence of the source is in `xray_vita/engine/License.txt` and allows no commercial use.
  The pictures in `xray_vita/sce_sys` are made from GSC's promotional art.
- Zone Reclamation Project: NatVac, bardak and many others, named in the `ZRP_ReadMe.txt` that the converter puts beside the result.
- FFmpeg (LGPL 2.1 or later) converts the movies. It is a program of its own that you provide, not part of the converter's download; pass it on only with its `ffmpeg-licence.txt` and the offer in THIRD_PARTY.md.
- Lua, luabind, ODE, Boost, vitaGL and others: [xray_vita/THIRD_PARTY.md](xray_vita/THIRD_PARTY.md) has all of them with their terms.
- Maxx and Ariel from the vita nuova server for helping with livearea assets

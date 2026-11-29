# Reckless Racing 3 – PS Vita port

Port by **Giancaldo**.

A port of the Android version of **Reckless Racing 3** (Pixelbite, Polarbit
"Fuse" engine) to the PlayStation Vita.

It uses the "so-loader" method: the original Android libraries
(`libRRZ.so` and `libgnustl_shared.so`, ARMv7) are loaded into memory on the
Vita, and the Android/Java parts they need (JNI, OpenGL ES, audio, input,
file system) are reimplemented natively.

> ⚠️ **This repository contains no game files.** You need your own legal copy
> of the Android game (APK + OBB files). This project is not affiliated with
> the developers or publishers of Reckless Racing 3.

## Features

- Full races, career and garage
- Runs well at a steady **30 fps** (recommended). **60 fps** can be turned on
  with a file, but it is less stable (see *60 fps*)
- **Physical controls** in races and menus (see *Controls*), plus the
  **front touchscreen**
- Audio
- **Saving and loading** of your progress (local save only, no cloud)
- License check and Google Play sign-in bypassed (the game runs offline)
- LiveArea with the original game artwork

## Requirements

On the Vita (HENkaku / Ensō, with VitaShell):

- [kubridge](https://github.com/bythos14/kubridge/releases): `kubridge.skprx`,
  added to the `*KERNEL` section of `ur0:tai/config.txt`
- `libshacccg.suprx` (the Vita shader compiler, extracted from your console's
  firmware, for example with ShaRKBR33D) in `ur0:data/libshacccg.suprx`
  (or `ur0:data/external/libshacccg.suprx`)

From your Android copy of the game, **version 1.2.1**:

- the APK itself, renamed to `base.apk`
- `libRRZ.so` and `libgnustl_shared.so`, found inside the APK in
  `lib/armeabi-v7a/` (an APK is a ZIP file: open it with 7-Zip or WinRAR)
- the two OBB data files: `main.101.com.pixelbite.rr3.obb` and
  `patch.106.com.pixelbite.rr3.obb`

The OBB names must match exactly, and all files must come from the same
version of the game.

## Installation

1. Download the `.vpk` from the [Releases](../../releases) page and install it
   with VitaShell.
2. Create the folder `ux0:data/reckless3/`.
3. Copy these five files into it:

   ```
   ux0:data/reckless3/base.apk
   ux0:data/reckless3/libRRZ.so
   ux0:data/reckless3/libgnustl_shared.so
   ux0:data/reckless3/main.101.com.pixelbite.rr3.obb
   ux0:data/reckless3/patch.106.com.pixelbite.rr3.obb
   ```

4. Start the game from the LiveArea bubble. The first start takes about a
   minute.

Saves go to `ux0:data/reckless3/files/` (`rr31.2.1.bin` and `rr31.2.1.bam`).
Copy this folder to keep your progress.

## 60 fps

The game runs at 30 fps by default, and this is the recommended setting: in
races the Vita cannot always keep 60 fps, and a steady 30 looks smoother than
an uneven 40–50.

To try 60 fps, create an empty file named `fps60` in `ux0:data/reckless3/`
(in VitaShell: press △ → *New file*) and restart the game. Delete the file to
go back to 30 fps.

## Controls

| Vita                              | In races                    |
|-----------------------------------|-----------------------------|
| Cross ✕, R or Circle ○            | Accelerate                  |
| Square □ or L                     | Brake / reverse             |
| D-pad, left stick or right stick  | Steer                       |
| Triangle △                        | Reset the car on the track  |
| Select or Start                   | Pause                       |

| Vita                 | In menus                     |
|----------------------|------------------------------|
| D-pad                | Move between items           |
| Cross ✕              | Select                       |
| Circle ○             | Back                         |
| Touchscreen          | Menus can also be used by touch |

## Known issues

- **The game crashes now and then**, for example when restarting a race.
  If it happens often, please open an issue saying what you were doing.
- Some chrome parts of the cars (some wheels and spoilers) look grey and flat:
  the game draws reflections into a cube map, which vitaGL cannot render to.
- Some objects along the tracks (for example some trees) are not drawn
  correctly.
- No real-time shadows (they need depth textures, not supported by vitaGL).
- Music played through Android's MediaPlayer is not implemented yet, so some
  music may be missing (sound effects work).

The graphics issues do not affect the gameplay.

## Troubleshooting

- **"kubridge.skprx is not installed"**: install kubridge and restart the Vita.
- **"libshacccg.suprx is not installed"**: see *Requirements*.
- **"haven't installed the data files"**: check that the folder is exactly
  `ux0:data/reckless3/` and that the file names are exactly as written above.
- **The game closes or freezes**: open an issue, saying what you were doing.
  A debug build (see *Building*) writes `ux0:data/reckless3/log.txt`, which
  helps a lot.
- **The bubble still shows old artwork after an update**: rebuild the
  database (hold R + PS + Power while turning on → *Rebuild Database*) or
  reinstall the VPK.

## Building

The VPK is built with the **softfp** version of VitaSDK
(Docker image `vitasdk/vitasdk-softfp`).

### GitHub Actions

Every push runs `.github/workflows/build.yml`. The VPK, the debug ELF
(`so_loader`, for crash analysis) and the logs can be downloaded from the
*Artifacts* of each run in the **Actions** tab.

### Local build

The third-party libraries are not included in the repo; they are fetched at
pinned commits:

```sh
fetch() { mkdir -p "$2"; git -C "$2" init -q; git -C "$2" fetch -q --depth 1 "$1" "$3"; git -C "$2" checkout -q FETCH_HEAD; rm -rf "$2/.git"; }
fetch https://github.com/v-atamanenko/FalsoJNI lib/falso_jni 083d5a07e025c6dfbb54ac68fd1acf696c23a86c
fetch https://github.com/Rinnegatamante/so_util lib/so_util c4732373e33d808cd885dec3c2c75302cc4c739b
fetch https://github.com/elliencode/FalsoNDK    lib/falso_ndk 7dceb3bb34de5c71a3c5b98ed30c57a0eb53c73a
fetch https://github.com/Rinnegatamante/vitaGL  lib/vitagl    9c23758ff17893db63887f95e9a4d9350c986d88

# Required: call sceGxmSetViewport directly (otherwise the screen stays black)
sed -i 's/#define vglSetViewport sceGxmSetViewport_sfp/#define vglSetViewport sceGxmSetViewport/' lib/vitagl/source/shared.h

# Required: the vitaGL patches in patches/ (performance)
for p in patches/vitagl-*.patch; do git apply --directory=lib/vitagl "$p"; done
```

Then, with Docker:

```sh
docker run --rm -v "$PWD":/src -w /src vitasdk/vitasdk-softfp:latest bash -c '
  export PATH="$VITASDK/bin:$PATH"
  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
  cmake --build build -j"$(nproc)"'
```

The VPK will be at `build/reckless_racing_3.vpk`.

A **Debug** build (`-DCMAKE_BUILD_TYPE=Debug`) writes a detailed log to
`ux0:data/reckless3/log.txt` (including the errors reported by vitaGL) and has
two debug button combos:

- hold L + R + Select + Start for about a second: crash on purpose to get a
  core dump of the game thread (`ux0:data/psp2core-*.psp2dmp`)
- hold L + R + Select (without Start): write a trace of the OpenGL calls of
  the next 2 frames to the log

## Technical details

| | |
|---|---|
| Title ID | `RRCK30001` |
| Data folder | `ux0:data/reckless3/` |
| Android package | `com.pixelbite.rr3` (version 1.2.1) |
| Engine | Polarbit "Fuse" + Pixelbite "BITE" (`libRRZ.so`, ARMv7) |
| Graphics | OpenGL ES 2 → [vitaGL](https://github.com/Rinnegatamante/vitaGL) |

The Android paths the game uses (`/sdcard/...`, the APK and the OBB folder
`/sdcard/Android/obb/`) are redirected to `ux0:data/reckless3/`.

Main changes to the game code and to vitaGL (see `source/patch.c`,
`source/dynlib.c` and `patches/`):

- Google Play Games sign-in and cloud saves are skipped; the local save is
  loaded at start-up
- 32-bit Android time and file structures are converted to the Vita ones
- `glIsBuffer` (missing in vitaGL) is implemented: without it the game threw
  away every vertex buffer and the 3D was black
- vitaGL copies only the vertices that a draw really uses from client-side
  arrays, instead of everything from vertex 0
- unused varyings are removed from fragment shaders, so that the car shaders
  fit into vitaGL's 10 texture coordinate slots

## Credits

- Port by **Giancaldo**
- [soloader-boilerplate](https://github.com/v-atamanenko/soloader-boilerplate)
  by Volodymyr Atamanenko (MIT), the base of this port
- [so_util](https://github.com/Rinnegatamante/so_util) and
  [vitaGL](https://github.com/Rinnegatamante/vitaGL) by Rinnegatamante
- [FalsoJNI](https://github.com/v-atamanenko/FalsoJNI) by Volodymyr Atamanenko
- [FalsoNDK](https://github.com/elliencode/FalsoNDK)
- [kubridge](https://github.com/bythos14/kubridge) by bythos
- Andy Nguyen (TheFloW) for the original so-loader work
- The [VitaSDK](https://vitasdk.org) team

## License

The port code is released under the MIT license (see [LICENSE](LICENSE)).
The game, its name and its artwork belong to their respective owners.

# camera-view

Live picture of a CSI camera on the HDMI display of a BeagleY-AI (TI AM67A). The
program draws directly on the display through DRM/KMS, without a desktop. The
cameras and the conversion are in the library librawcam.

- Raspberry Pi Camera Module 2 and 3 and High Quality Camera, on either
  connector; with two cameras an option chooses one or shows both, side by side or
  one in a window
- 30 frames per second, the whole area of the sensor
- Conversion of the raw frames on the CPU or by the hardware ISP
- With the ISP no frame is copied: the camera, the ISP and the display work in
  the same memory (DMA-BUF)
- The picture fills the screen without distortion and is never enlarged; what
  does not fit is cut off
- Automatic exposure, gain and white balance, autofocus with the Camera Module 3
- Statistics on the picture, drawn on a layer of the display controller
- Rotation by 180 degrees in the sensor, at no cost

| Camera | Sensor | Frame | Gain | `cpu` | `isp` |
|---|---|---|---|---|---|
| Module 2 | IMX219 | 1640x1232 | 1.0-10.67 | 9.3 ms | 5.2 ms |
| Module 3 | IMX708 | 2304x1296 | 1.12-16.0 | 12.0 ms | 6.9 ms |
| High Quality | IMX477 | 2024x1520 | 1.0-22.26 | 11.5 ms | 7.6 ms |

The times are for one frame on a display of 1024x600. With `cpu` the picture has
half the size of the frame and is shown in this size. With `isp` it has the full
size, and the display controller scales it.

## Usage

```sh
camera-view --list
camera-view --camera 1 -c isp --rotate
camera-view --split -c isp
camera-view --window 320x240+680+20 -c isp
```

| Option | Meaning |
|---|---|
| `-C, --camera N` | connector of the camera, 0 or 1 (default: the first one with a camera) |
| `-2, --split` | both cameras side by side, see below; `-C` chooses the left one |
| `-w, --window WxH+X+Y` | the second camera in a window above the first one, only with `-c isp`, see below; `-C` chooses the first one |
| `-l, --list` | show the connected cameras |
| `-c, --conversion cpu\|isp` | who converts the frames (default: `cpu`) |
| `-f, --fit` | the whole frame with black bars, only with `-c isp` |
| `-b, --brightness N` | brightness of the picture, 5-95 (default: 45) |
| `-e, --exposure US` | fixed exposure in microseconds |
| `-g, --gain FACTOR` | fixed analogue gain, the range depends on the sensor |
| `-F, --focus N` | fixed position of the lens, 0-1023, larger is nearer (default: automatic) |
| `-r, --rotate` | turn the picture by 180 degrees |
| `-S, --settings DIR` | settings of the ISP, instead of those of the camera, see below |
| `-s, --save-raw FILE` | save a raw frame of the camera, see below |
| `-x, --convert INPUT OUTPUT` | convert a raw frame in the ISP, see below |
| `-t, --stats` | statistics on the picture, see below |
| `-n, --passes N` | passes of `--convert` through the ISP (default: 10) |
| `-v, --verbose` | frame rate and exposure every 5 seconds |

Exposure and gain are automatic unless one of them is given. Ctrl+C stops the
program and brings the console back.

### Two cameras

`--split` gives each camera one half of the screen, with its own exposure, white
balance, autofocus and panel of `--stats`. Both run at 30 frames per second.

`--window` shows one camera on the whole screen and the other one in a window
above it. Four numbers give its width and height and the place of its upper left
corner, in pixels of the screen; odd ones become even. The window must be inside
the screen and have at least 160x120 pixels. The picture fills it and is cut off
where the proportions differ; with `--fit` the window becomes smaller instead, so
that it shows the whole frame. `--stats` shows only the first camera.

Both do not work together with `--focus`, `--settings`, `--save-raw` and
`--convert`.

The display controller can scale only one picture. With `isp` the hardware scaler
of the VPAC therefore puts both pictures into one of the size of the screen,
which takes about 8 ms, also without copies by the CPU. The cameras are not
synchronous, and this is done once for each pair of frames: a frame waits up to
33 ms for the one of the other camera.

### Focus

The lens of the Camera Module 3 moves. When the exposure is right, the program
looks for the position with the highest contrast in the middle third of the
frame, which takes 1 to 2 seconds. Then the lens stays there, until the contrast
has been clearly another one for a second and is steady again. Things that keep
moving in front of the camera therefore do not start a new search.

The other cameras are focused by hand. For this `--stats` shows the contrast in
the middle of the frame, five times a second, and how much it is of the best one
since the start: turn the lens until the second number is near 100 %. Do not move
anything in front of the camera meanwhile.

### Statistics

`--stats` shows a panel in the corner, new every second: the time, the camera
and its connector, the frame rate, the frames dropped since the start, the time
of the ISP and of the whole conversion for a frame, exposure and gain, the
position of the lens or the sharpness, the load of all processor cores, the
hottest temperature sensor and the speed of the fan.

The variants Wide and NoIR are known only for the Camera Module 3; the other
sensors do not tell.

### Single frames

`--save-raw` waits until the automatic exposure and focus have settled, writes
one raw frame (10 bits in 16-bit words) and prints how it was taken. `--convert` sends
such a file through the ISP and writes an NV12 picture. Both work without a
display, `--convert` also without a camera:

```sh
camera-view --save-raw frame.raw
camera-view --convert frame.raw picture.nv12 -e 30000 -g 4.57
```

Give `--convert` the options that `--save-raw` printed. It knows the sensor by
the size of the file, but not whether the module is Wide or NoIR: `-S` tells it.
`-r` is necessary for a frame of a turned camera, otherwise red and blue are
exchanged. By `-e` and `-g`
the ISP chooses among its settings; the present ones are the same for all values,
so they change nothing yet. The same frame always gives the same
bytes, so `--convert` is also a test of the ISP and its firmware.

### Settings of the ISP

The settings of a camera are two files, `dcc_viss_10b_<width>x<height>.bin` and
`dcc_2a_10b_<width>x<height>.bin`, in the format of TI (DCC). They are in the
directory `/usr/share/ti-vision-apps/dcc/<sensor>/`, named as the driver names the
sensor: `imx219`, `imx477`, `imx708`, `imx708_noir`, `imx708_wide` or
`imx708_wide_noir`.
They must be made for RGGB; for a turned camera the program changes them.

## Requirements on the board

- A device tree with the camera on its CSI connector
- For the High Quality Camera the driver `imx477` of the Raspberry Pi kernel, with
  2024 instead of 2028 pixels in the 2x2 binned mode: the ISP needs lines of a
  multiple of 16 bytes
- For the autofocus the driver `dw9807-vcm` with support for the DW9817, as in the
  Raspberry Pi kernel, and the motor in the device tree
- For the live picture an HDMI display; no other program may be using it
- librawcam, and the TI vision_apps library that it was built with,
  `libtivision_apps` 11.00.00.06
- Only for `isp`: the vision_apps firmware of the same version, running on the
  main R5F and on both C7x cores, with its reserved memory in the device tree,
  and the settings of the camera

Tested with Linux 6.12.57-ti only.

## Build

The program is built with a Yocto SDK that has `libdrm`, and with librawcam, whose
sources are expected beside this project. `amber-project build --release` builds
both. Without it, first build librawcam as its README tells and install it into
the directory that `CMakePresets.json` names in `LIBRARY_ROOTS`:

```sh
export YOCTO_SDK_DIR=<directory with the SDK in beagley-ai/>
(cd ../librawcam && cmake --preset beagley-ai-release &&
    cmake --build --preset beagley-ai-release &&
    DESTDIR=build/beagley-ai-release/stage cmake --install build/beagley-ai-release)
cmake --preset beagley-ai-release
cmake --build --preset beagley-ai-release
```

The result is `build/beagley-ai-release/camera-view`. If librawcam was built
without the ISP, the program has only the conversion `cpu`.

### Tests

The modules that need no hardware have tests, which run on the computer:

```sh
cmake -S tests -B build/tests && cmake --build build/tests
ctest --test-dir build/tests --output-on-failure
```

## License

GNU General Public License, version 2 only, see [LICENSE](LICENSE), with an
exception that allows linking with the vision_apps library of TI, see
[LICENSE.exception](LICENSE.exception). That library has its own license, which
allows its use only with devices of Texas Instruments.

The font in `src/font.c` is [Spleen](https://github.com/fcambus/spleen) 12x24 by
Frederic Cambus, BSD-2-Clause; its license is in that file.

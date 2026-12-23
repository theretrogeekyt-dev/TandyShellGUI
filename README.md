# TandyShellGUI

A small Windows-style desktop for the Tandy 1000 series. It starts from the
hard drive in place of the DOS prompt.

![The desktop with its top bar, dock and two windows](docs/desktop.png)

This is an early prototype: a top bar with the time, Exit and Settings, a dock,
My Files, a Recycle Bin, and windows that overlap. Files deleted in My Files go
to the bin, where they can be restored. Files cannot be opened or copied yet. It has only been run in DOSBox and DOSBox-X, never on a real Tandy.

## Try it

Unzip `TandyShellGUI.zip` and double-click `RUN.BAT`. You need
[DOSBox](https://www.dosbox.com). `README.TXT` in the zip lists the controls.

## Build it

On Linux, with NASM, mtools, Python 3, curl, zip and
[Open Watcom 2](https://github.com/open-watcom/open-watcom-v2/releases):

    export WATCOM=/path/to/openwatcom
    tools/build.sh      # build/DESK.EXE
    tools/fetch.sh      # downloads FreeDOS, FreeCOM and CuteMouse
    tools/image.sh      # build/tandy.img, the hard drive image
    tools/package.sh    # build/TandyShellGUI.zip

## Layout

| Path | What it is |
| --- | --- |
| `src/desk.c` | The desktop |
| `src/video.asm` | Drawing code for the 640x200 4-color mode |
| `src/icons.txt` | The icons, drawn in text so any editor can change them |
| `src/mbr.asm` | Boot record for the hard drive image |
| `image/CONFIG.SYS` | Starts the mouse driver, then the desktop |
| `dosbox/` | DOSBox settings and the Windows start file |
| `tools/` | Build scripts |

## How it starts

`CONFIG.SYS` names `DESK.EXE /S` on its `SHELL=` line, so DOS loads the desktop
and not `COMMAND.COM`. That saves over 100 KB of memory. It also matters for
safety: this version of `COMMAND.COM` keeps data at the top of memory, where
the Tandy screen lives. "Exit to DOS" loads `COMMAND.COM`, and `EXIT` returns.

To use a PNG as an icon, run `tools/png2icon.py --tile files picture.png`, then
build again. Icons whose license does not allow sharing go in
`src/icons.local.txt`, a copy of `src/icons.txt` that git ignores. Its `credit`
lines show in the System window.

Settings are saved in `C:\DESK\DESK.CFG`. Deleted files are kept in
`C:\RECYCLED`.

`DESK /B` times the drawing code.

## License

The code here is public domain, see `LICENSE`. The hard drive image also
contains the FreeDOS kernel, FreeCOM and CuteMouse, which are GPL. The zip
includes their source.

# SolidWindow

Solid (opaque) window move and size for AmigaOS 3.x, as a small commodity: the window itself
follows the pointer instead of an outline.

## Requirements

- AmigaOS 3.x
- A 68020 or better
- A fast machine: every step of a size makes the program redraw its window

Tested on a Raspberry Pi 4 running PiStorm / Emu68 with AmigaOS 3.2.

## Installation

Copy `SolidWindow` and `SolidWindow.info` to `SYS:Tools/Commodities`. To start it with the
system, copy both to `SYS:WBStartup` as well. Each copy keeps its own tooltypes.

## Options

The options are tooltypes of the icon. A switch is on when the tooltype is present, and off
when it is missing or written in parentheses, such as `(SIZEBRAKE)`.

| Tooltype | Meaning |
|---|---|
| `DRAGWINDOW` | Move a window by its drag bar, solid |
| `SIZEWINDOW` | Size a window by its size gadget, solid |
| `SIZEBRAKE` | Hold a size step back while the program is behind with its redraws |
| `BRAKESLACK=n` | Messages that may pile up before the brake starts, 0 to 14 (default 6) |
| `BRAKEWAIT=n` | Wake-ups in a row the brake may hold a step back, 1 to 10 (default 3) |
| `CX_PRIORITY=n` | Commodity priority (default 0) |

From a Shell the same words are the arguments (`SolidWindow ?` shows the template):

    SolidWindow DRAGWINDOW SIZEWINDOW BRAKESLACK 6

The options can also be changed in a window, opened with *Show Interface* in Exchange.
**Use** applies them, **Save** also writes them to the icon, **Cancel** drops them.

## Limits

A program that redraws slowly still redraws slowly: the brake only keeps the drag from lagging
behind the pointer, and some programs flicker while being sized.

## Building

With bebbo's [amiga-gcc](https://franke.ms/git/bebbo/amiga-gcc) (6.5.0b), from Linux or WSL:

    make            # build/SolidWindow
    make release    # release/Tools/Commodities and release/WBStartup

`make stats` builds a telemetry version. It needs the SDK of `brcm-timer.device` (`BRCM_SDK=...`).

## Credits

The idea comes from the solid move and size of PowerWindows.

## License

[Mozilla Public License 2.0](LICENSE).

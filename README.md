# rainydash

Lightweight desktop widgets for Windows — a small native alternative to Rainmeter.
C++20, Direct2D + DirectWrite + DirectComposition, no third-party dependencies.

[Русская версия](README.ru.md)

![rainydash on a desktop](docs/screenshot.png)

*The screenshot uses the built-in demo data (`rainydash.exe --demo`).*

## Features

- **Clock** with the date, ISO week, day of the year and a 24-hour ruler showing today's meetings.
- **Calendar** for the current month.
- **Top processes** by CPU, memory and GPU.
- **System**: CPU, GPU and memory load, disk usage.
- **Network**: download and upload rates with history, LAN and public IP address.
- **Agenda**: upcoming events from any iCalendar feed (Google Calendar and others), with
  recurring events, moved and cancelled occurrences and time zones handled.

Every widget is a separate transparent window pinned to the desktop, below normal windows,
and can be dragged with the mouse. Text is rendered at the native resolution of each
monitor, including fractional scaling such as 150%.

## Status

Version 1.0 is the first public release. So far it has been developed and used on a single
Windows 11 machine, so expect some rough edges elsewhere; bug reports are welcome.

## Requirements

- Windows 11, or Windows 10 version 2004 or later (not tested there yet).
- To build: Visual Studio 2022 with the "Desktop development with C++" workload, and CMake 3.20+.

The default fonts (Bahnschrift, Cascadia Mono) ship with Windows 11. If a font is missing,
Segoe UI and Consolas are used instead.

## Build

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release
```

The result is `build\Release\rainydash.exe`: a single file with no external DLLs.

Prebuilt executables are attached to the [releases](../../releases).

## Run

Start `rainydash.exe`. Right-click any widget or the tray icon for the menu: refresh data,
reload or open the configuration, lock widgets, start with Windows, exit.

| Option | Purpose |
|---|---|
| `--config <file>` | use this configuration file |
| `--demo` | show made-up data instead of reading the machine; no network requests |
| `--log` | write a log to `rainydash.log` next to the configuration |
| `--dump <file>` | write one sample of every data source to a file and exit |

## Configuration

`%APPDATA%\rainydash\rainydash.ini` is created on first start; every setting is described
in comments inside the file. A `rainydash.ini` next to the exe takes precedence, which makes
the install portable.

- **Layout.** Each widget has `monitor`, `x`, `y` and `scale`. Dragging a widget rewrites its
  position. The defaults are laid out for a 1280×720 logical-pixel area.
- **Theme.** The `[theme]` section sets the accent color, panel colors and fonts.
- **Fonts.** `.ttf` and `.otf` files in a `fonts` folder next to the configuration can be
  used without installing them.
- **Calendar.** Put the address of an iCalendar feed into `[events] url`. For Google
  Calendar this is the "Secret address in iCal format" from the calendar's settings.
  Treat it like a password: anyone who has it can read the calendar.

## Privacy and network

rainydash has no telemetry. It makes only these requests:

- the calendar feed you configure in `[events] url`, every 10 minutes by default;
- your public IP address from `https://checkip.amazonaws.com/`, every 5 minutes by default.
  Clear `[network] wan_url` to turn this off, or point it at another service that returns
  the address as plain text.

## Performance

Measured on the author's machine with all six widgets running, over one minute: about
20 MB of private working set and about 0.25 s of CPU time. Widgets are redrawn only when
their data changes — the clock once a minute, the rest at their own intervals.

Rendering is done on the CPU by default (`renderer = software`); for small, rarely updated
widgets this uses less memory and CPU than loading the GPU driver into the process. Window
composition is done by the system either way.

## How it works

| File | Contents |
|---|---|
| `src/app.*` | startup, tray, menu, timers, behaviour under "Show desktop" |
| `src/widget.*` | a widget window: DPI, scale, dragging, rendering |
| `src/widgets/` | the six widgets; each is one `Draw` function over ready-made data |
| `src/kit.*` | theme and shared visual parts: panel, header, segmented bar |
| `src/gfx.*` | D3D/D2D/DirectComposition devices, fonts, text, pixel snapping |
| `src/datahub.*` | background threads: system sampling and network requests |
| `src/sysmon.*` | CPU, memory, processes, GPU (PDH counters), disks, network |
| `src/ical.*` | iCalendar parsing and recurrence expansion |
| `src/config.*` | INI configuration with in-place rewriting of single lines |
| `tests/` | unit tests for the calendar parser, configuration writer and formatting |

## License

[MIT](LICENSE)

rainydash is an independent project, inspired by Rainmeter and not affiliated with it.

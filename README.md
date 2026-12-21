# rainydash

Lightweight desktop widgets for Windows — a small native alternative to Rainmeter.
C++20, Direct2D + DirectWrite + DirectComposition, no third-party dependencies.

[Русская версия](README.ru.md)

![rainydash on a desktop](docs/screenshot.png)

*The screenshot uses the built-in demo data (`rainydash.exe --demo`).*

## Features

- **Clock** with the date, ISO week, day of the year and a 24-hour ruler showing today's meetings.
- **Calendar** with daily meeting load. Click to switch between the current month and week.
- **Top processes** by CPU, memory and GPU, with instance counts and optional CPU history.
- **System**: CPU and GPU history, CPU package power, GPU temperature, disk traffic, RAM, dedicated video memory and free disk space.
- **Network**: traffic graphs, LAN and public IP, VPN and connection quality. Click to switch views.
- **Agenda**: upcoming events from any iCalendar feed (Google Calendar and others), with
  recurring events, moved and cancelled occurrences and time zones handled.

Every widget is a separate transparent window pinned to the desktop, below normal windows,
and can be dragged with the mouse. Text is rendered at the native resolution of each
monitor, including fractional scaling such as 150%.

## Design principles

One native executable, no required account or cloud service. Keep data local, integrations
optional and the main readings visible at a glance. Update only what's needed and measure
CPU and memory costs. See the [design principles](docs/principles.md).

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
reload or open the configuration, lock widgets, start with Windows, check for updates, exit.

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
- **Sampling.** `[general] sampling_interval_ms = 2500` samples System, Processes and
  Network together every 2.5 seconds (range: 500–600000 ms). An `interval_ms` in any of
  those sections takes precedence. Remove old overrides to sync the widgets. The calendar
  and public IP refresh intervals are independent.
- **Updates.** After the daily check the SYS footer shows `RAINYDASH v1.2.0 · LATEST`, or
  `RAINYDASH v1.2.0 → v1.3.0` when a newer release exists. Until GitHub has answered, only
  the version is shown. With a newer release the menu gains "Update to v1.3.0" and "What's new". Nothing is installed until you choose it.
  The update downloads the new executable from the release, checks its SHA-256, puts it in
  place of the running one and restarts rainydash. If that fails, for example in a folder
  that isn't writable, the old executable stays and rainydash offers to open the release
  page. `[general] update_check = 0` turns the daily check off. "Check for updates" in the
  menu asks GitHub right away, with either setting, and shows the answer in a dialog.
- **Theme.** `[theme]` sets colors and fonts. Orange (`accent`) marks the current event
  and date. Blue (`active`) indicates calendar loading or CPU/GPU activity at or above
  `[system] active_percent` (50% by default), including individual entries in Processes.
  Red (`warn`) flags RAM, VRAM or disk pressure, lost connectivity and failed calendar
  updates. `STALE` means the last calendar is still visible. After recovery, `RECONNECTED`
  or `SYNCED` appears in green (`success`) for five seconds.
- **Fonts.** `.ttf` and `.otf` files in a `fonts` folder next to the configuration can be
  used without installing them.
- **Calendar.** Put the address of an iCalendar feed into `[events] url`. For Google
  Calendar this is the "Secret address in iCal format" from the calendar's settings.
  Treat it like a password: anyone who has it can read the calendar.
  With `[events]` enabled, Calendar uses the same feed, independently of the agenda row
  limit. Bars show time in timed events (full at 8 hours); overlaps count once, all-day
  events don't count. Out-of-office time is shown in grey after the events and is left out
  of the hours. The feed has no event types, so such events are recognized by title:
  `[calendar] away_titles` lists parts of titles, comma-separated and in any case. The default
  `Нет на рабочем месте, Out of office, (вне)` covers Google's own titles for them; put the tag
  `(вне)` into the title of any other absence. Set `[calendar] view = week` to start in week view.
- **Processes.** `×N` counts all running instances with the same name. In `[processes]`,
  `count = 5` sets the number of rows in each CPU and MEM list (1–20). `gpu_count = 3`
  sets the GPU rows (0 to `count`; 0 hides GPU). Idle processes stay eligible even at 0.0%.
  `cpu_style = absolute` uses the full CPU as the scale; `relative` scales to the leader.
  `history` shows the last 12 samples on the absolute scale, with gaps outside the top list.
- **System.** In `[system]`, `show_history = 0` hides CPU/GPU trends and `show_vram = 0`
  hides dedicated memory (adapter with the most VRAM; `--` if unavailable). Disk bars show
  space used. Set e.g. `disk_d_warn_free_gb = 150` to warn at or below 150 GB free on D:
  instead of using `warn_percent`. Sizes use powers of 1024. CPU package power (watts, next
  to the CPU label) comes from the Windows energy meter counters (RAPL) and is hidden where
  Windows doesn't provide them; GPU temperature (next to the GPU label) comes from D3DKMT and
  is hidden when the driver doesn't report it. `DISK I/O` shows combined `READ` and `WRITE`
  traffic of the listed drives in MB/s, with the busiest drive letter highlighted next to the
  label and in `STORAGE`; `show_disk_io = 0` hides it.

- **Network.** Click NET to cycle through traffic, quality and optional services. Choose the
  initial `[network] view` (`traffic`, `quality` or `services`). `VPN` means Windows reports
  an active adapter identified by type or name as a VPN, not that all traffic is protected.
  Link speed is the IPv4 route adapter's reported receive speed, not measured throughput.
  The header always shows the sampling interval. The traffic view shows the last 30 probes
  under each metric, newest at right. Each bar covers two probes: peak round-trip time,
  largest change between replies, or any missed reply. The numbers use individual probes.
  `PING` measures the displayed target, not necessarily the internet. `JITTER` averages absolute
  differences between adjacent successful round trips. `LOSS` counts missed replies in the last
  30 probes (900 ms timeout); a gateway can block ICMP while the connection is healthy.
  The bottom strip tracks 30 Windows connectivity samples, newest at right. `DROPS` counts
  transitions out of online, not missed pings. Daily totals cover time monitored since launch
  and reset at local midnight. No history is written to disk.

## Privacy and network

rainydash has no telemetry. It makes only these requests:

- the calendar feed you configure in `[events] url`, every 10 minutes by default;
- your public IP address from `https://checkip.amazonaws.com/`, every 5 minutes by default.
  Clear `[network] wan_url` to turn this off, or point it at another service that returns
  the address as plain text;
- one ICMP echo per NET sample (default 2.5 s, at most one outstanding) to the IPv4 route's
  gateway. Set `[network] ping_target = off` to disable it or specify a single IPv4 address
  instead of `gateway`. No gateway means no automatic probe;
- optional HTTP(S) GET checks of up to three health endpoints. Set `[network] service_1_name`
  and `service_1_url` (also `_2_`, `_3_`). Only 2xx is healthy; redirects aren't followed.
  `service_interval_s = 60` is the pause between rounds (30–86400 s). Clear URLs to disable
  checks; none are configured by default;
- one request to `https://github.com/dotpixel/rainydash/releases/latest` a minute after start
  and then once a day, to learn the tag of the latest release. It sends no version or
  identifier and downloads no response body. Set `[general] update_check = 0` to turn it off.
  "Check for updates" in the menu sends the same request when you choose it.
  Choosing "Update" in the menu downloads two files from that release.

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
| `src/update.*` | update check, download, checksum and replacing the executable |
| `src/ical.*` | iCalendar parsing and recurrence expansion |
| `src/config.*` | INI configuration with in-place rewriting of single lines |
| `src/rainydash.ico` | application icon; redraw it with `tools/make_icon.py` (Python with numpy and Pillow) |
| `tests/` | unit tests for the calendar parser, configuration writer, formatting and release tags |

## License

[MIT](LICENSE)

rainydash is an independent project, inspired by Rainmeter and not affiliated with it.

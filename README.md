# Thermograph

![Thermograph showing the fan speed over 24 hours and three suspected leftovers in a simulated recording](share/overview.png)

A local, read-only resource monitor for Omarchy Linux, made for a 2013 Mac Pro. It runs on any x86-64 Omarchy machine and shows a dash for a sensor the machine does not have. Press **Super + Space**, type **Thermograph**, and choose a reading on the left. Hover over the graph for a timestamp and value. Click it to pin all the readings and the process list at that time. Press Escape to return to live data.

A background service takes a sample every 10 seconds, separately from the window: closing the window does not stop it. It keeps the last 24 hours, about 5 MB, in `~/.local/state/thermograph/history.sqlite` (or under `XDG_STATE_HOME`). The database is private to the account. New samples expire old records. Time before installation, while the service was not running, and sleep gaps cannot be reconstructed.

## Install

Each [release](https://github.com/Ruzo/thermograph/releases) has an `install.sh` for that version. Its SHA-256 is in the release notes. The script checks the app it downloads against a checksum of its own, so checking the script covers both.

```sh
version=0.4.0
curl -fsSLO "https://github.com/Ruzo/thermograph/releases/download/v$version/install.sh"
sha256sum install.sh
bash install.sh
```

It installs for the current user under `~/.local`, needs no root and asks nothing. It enables and starts `thermograph.service`, and finishes once a sample is recorded. Run it again, or run a newer one, to repair or update: the recorded history stays. It needs `qt6-base`, `qt6-declarative`, `qt6-svg`, `qt6-wayland` and `sqlite`, which Omarchy has, and names any that are missing or too old.

The service restarts after a crash. It starts when you sign in, or at boot without anyone signing in if lingering is on: `loginctl enable-linger`.

`bash install.sh --uninstall` stops the recording and removes the app. The history stays unless you add `--purge`.

## Reading the window

- **Heat** shows the Apple SMC's measured fan speed, the Intel CPU package temperature (`coretemp`), the edge temperatures of up to two GPUs in PCI address order (`amdgpu`, `radeon` or `nouveau`), and the PCIe switch diode. Other fan, CPU and GPU drivers are not read. The [MacPro6,1 sensor list](https://raw.githubusercontent.com/acidanthera/VirtualSMC/master/Docs/iStat.txt#L2518) identifies `Te0t` as the switch diode. The recorder falls back to `Te0T` when needed. A missing reading displays as a dash.
- **Load** shows system-wide busy CPU time between samples, excluding I/O wait. Memory usage is total minus available RAM. The first CPU reading needs two samples.
- **Swap** shows used and total GB on the left and percentage used in the graph. A full swap device alone cannot tell you when memory ran low. Select Swap to see [Linux memory stalls](https://docs.kernel.org/accounting/psi.html), the percentage of time at least one task waited for memory, averaged over 10 seconds. Peak is the highest such reading in the selected range. Pin a sample to check its stall reading against available memory and the other metrics.
- **Disk** tracks bytes available to this user on the home filesystem, in decimal GB. The hourly change is the net difference over up to 15 minutes, divided by the elapsed time in hours. It starts after one continuous minute. A negative number means space is disappearing. The rate resets after a recording gap over 30 seconds or a capacity change.
- **Leftovers** lists possible abandoned test workers and development servers for this account, oldest first. The scanner checks common runtimes, test commands and TCP listeners. A process must be at least one minute old and have a deleted working folder or a parent chain leading to PID 1 or systemd, including through common wrappers. Managed services with intact folders are excluded. A detached process can be intentional, and unfamiliar runners or processes still attached to a live supervisor can be missed. The monitor never signals a candidate or changes fan settings.
- Hover over a process for its working directory. The port is the lowest visible listening TCP port. Per-process CPU is measured in units of one core and needs two observations. Age measures time since launch. Only identified candidates' names, PIDs, ages, working directories, CPU usage, ports and flags are saved. Command arguments are inspected locally and never stored.

## Keyboard

| Key | Action |
| --- | --- |
| ↑ / ↓ | Select a reading |
| 1 / 2 / 3 / 4 / 5 | Last 15 minutes, 1 hour, 3 hours, 6 hours, 24 hours |
| ← / → | Step through saved samples |
| Space / Esc | Toggle the pinned time / return to live |
| L | Graph the number of suspected leftovers |
| PgUp / PgDown | Scroll the process list |
| ? | Show shortcuts |
| Q | Close the window and keep recording |

## JSON for other programs

`thermograph status --json` prints the latest sample and the suspected leftovers. `thermograph history --json` adds `samples`, every sample of the last 24 hours, oldest first, which is about 4 MB. Neither needs a display.

```json
{
  "formatVersion": 1,
  "recording": true,
  "message": null,
  "lastSampleTime": 1798494506,
  "latest": { "time": 1798494506, "free": 411813040128, "rate": -2015232, "pcieTemp": null, "…": "…" },
  "rowTime": 1798494506,
  "rows": []
}
```

**Check `recording` first.** It is true only while the recorder runs and its last sample is at most 25 seconds old. Otherwise `message` says what is wrong, `latest` is null, `rows` and `samples` are empty, and `lastSampleTime` is when recording stopped, or null if there is no sample. The exit status is 0 while recording and 3 when not. The output is JSON in both cases.

| Field of `latest` and `samples` | Meaning |
| --- | --- |
| `time` | When the sample was taken, in Unix seconds |
| `free`, `capacity` | Bytes available to this user on the home filesystem, and its size |
| `rate`, `span` | Change of `free` in bytes per hour, negative when space is disappearing, and the seconds it was measured over (60 to 900) |
| `cpu`, `memory`, `swap`, `memoryPressure` | Percent. `memoryPressure` is the kernel's `some avg10` from `/proc/pressure/memory` |
| `ramBytes`, `swapUsedBytes`, `swapTotalBytes` | Bytes. Swap sizes are logical, including when the device is [compressed RAM](https://docs.kernel.org/admin-guide/blockdev/zram.html) |
| `cpuTemp`, `gpu1`, `gpu2`, `pcieTemp` | °C |
| `gpu1Id`, `gpu2Id`, `pcieSensor` | The PCI address of each GPU, and the SMC key behind `pcieTemp` |
| `fan` | RPM |
| `leftovers` | Number of suspected leftovers, listed in `rows` |
| `machine` | The computer's model |
| `scanError`, `portsMissing` | True when processes or listening ports could not be read |

Every field is always there. A value is null when the machine has no such sensor, when it could not be read, or when it needs more samples: `cpu` needs two, `rate` one continuous minute. New fields can appear at any time. `formatVersion` goes up when a field is renamed, removed or changes meaning.

## Build from source

Requires a C++17 compiler, CMake, Qt 6 (base, declarative, SVG and Wayland), SQLite and a user systemd session. On Omarchy, from this directory run

```sh
bin/test
cmake --install build --prefix "$HOME/.local"
systemctl --user daemon-reload
systemctl --user enable thermograph.service
systemctl --user restart thermograph.service
```

The service runs `thermograph record` and accepts only one local writer per history directory.

To release, raise the version in `CMakeLists.txt` and the one under Install, merge, and push a tag such as `v0.4.0`. The Release workflow tests, builds and publishes it. `bin/package` makes the same files in `build/dist`.

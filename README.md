# Thermograph

![Thermograph showing a swap usage and three suspected leftovers in a simulated recording](share/overview.png)

A local, read-only resource monitor for a Mac Pro running Omarchy Linux. Press **Super + Space**, type **Thermograph**, and choose a reading on the left. Hover over the graph for a timestamp and value. Click it to pin all the readings and the process list at that time. Press Escape to return to live data.

The user service takes a sample every 10 seconds, even with the window closed. It keeps the last six hours in `~/.local/state/thermograph/history.sqlite` (or under `XDG_STATE_HOME`). The database is private to the account. New samples expire old records. Time before installation, periods without a user session, and sleep gaps cannot be reconstructed.

## Reading the window

- **Heat** shows the Apple SMC's measured fan speed, the Intel CPU package temperature, the two GPU edge temperatures in PCI address order, and the PCIe switch diode. The [MacPro6,1 sensor list](https://raw.githubusercontent.com/acidanthera/VirtualSMC/master/Docs/iStat.txt#L2518) identifies `Te0t` as the switch diode. The recorder falls back to `Te0T` when needed. A missing reading displays as a dash.
- **Load** shows system-wide busy CPU time between samples, excluding I/O wait. Memory usage is total minus available RAM. The first CPU reading needs two samples.
- **Swap** shows used and total GB on the left and percentage used in the graph. A full swap device alone cannot tell you when memory ran low. Select Swap to see [Linux memory stalls](https://docs.kernel.org/accounting/psi.html), the percentage of time at least one task waited for memory, averaged over 10 seconds. Peak is the highest such reading in the selected range. Pin a sample to check its stall reading against available memory and the other metrics.
- **Disk** tracks bytes available to this user on the home filesystem, in decimal GB. The hourly change is the net difference over up to 15 minutes, divided by the elapsed time in hours. It starts after one continuous minute. A negative number means space is disappearing. The rate resets after a recording gap over 30 seconds or a capacity change.
- **Leftovers** lists possible abandoned test workers and development servers for this account, oldest first. The scanner checks common runtimes, test commands and TCP listeners. A process must be at least one minute old and have a deleted working folder or a parent chain leading to PID 1 or systemd, including through common wrappers. Managed services with intact folders are excluded. A detached process can be intentional, and unfamiliar runners or processes still attached to a live supervisor can be missed. The monitor never signals a candidate or changes fan settings.
- Hover over a process for its working directory. The port is the lowest visible listening TCP port. Per-process CPU is measured in units of one core and needs two observations. Age measures time since launch. Only identified candidates' names, PIDs, ages, working directories, CPU usage, ports and flags are saved. Command arguments are inspected locally and never stored.

## Keyboard

| Key | Action |
| --- | --- |
| ↑ / ↓ | Select a reading |
| 1 / 2 / 3 / 4 | Last 15 minutes, 1 hour, 3 hours, 6 hours |
| ← / → | Step through saved samples |
| Space / Esc | Toggle the pinned time / return to live |
| L | Graph the number of suspected leftovers |
| PgUp / PgDown | Scroll the process list |
| ? | Show shortcuts |
| Q | Close the window and keep recording |

## Build and run

Requires a C++17 compiler, CMake, Qt 6 (base, declarative, SVG and Wayland), SQLite and a user systemd session. On Omarchy, from this directory run

```sh
bin/test
cmake --install build --prefix "$HOME/.local"
systemctl --user daemon-reload
systemctl --user enable --now thermograph.service
thermograph
```

For an update, restart the service after installation with `systemctl --user restart thermograph.service`. Use `systemctl --user disable --now thermograph.service` to stop recording and disable automatic startup. The saved data will remain on disk.

`thermograph status --json` prints the latest sample and candidate details without a display. `thermograph history --json` adds the six-hour metric series. The raw units are Unix seconds, bytes, bytes per hour, percent, RPM and °C. The service runs `thermograph record` and accepts only one local writer per history directory.

The JSON fields `pcieTemp` and `pcieSensor` identify the switch temperature and SMC key. `swapUsedBytes` and `swapTotalBytes` are logical swap sizes, including when the device is [compressed RAM](https://docs.kernel.org/admin-guide/blockdev/zram.html). `swap` is the percentage used when swap is enabled. `memoryPressure` is the kernel's `some avg10` percentage from `/proc/pressure/memory`. Samples recorded before these readings were introduced omit them.

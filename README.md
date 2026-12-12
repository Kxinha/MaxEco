# MaxEco

**A power saving slider in the system tray, from 0 % to 100 % in steps of 10 %. 0 % is off: everything runs exactly as it was. 100 % puts the CPU and the graphics cards at the lowest power, clocks and voltage the hardware accepts. Every step in between moves each limit that much of the way down, so 30 % is a light cut that games barely notice and 70 % is a deep one. Going back to 0 % puts everything back exactly as it was.**

[Português (BR)](README.pt-BR.md)

Install in one line, on Arch, Debian, Ubuntu, Fedora, openSUSE and their derivatives:

```sh
curl -fsSL https://raw.githubusercontent.com/Kxinha/MaxEco/main/install.sh | bash
```

The tray menu:

| Entry | What it does |
|---|---|
| **0% Off**, **10%** ... **90%**, **100% Max** | The level, one of them is always marked. The mouse wheel over the icon moves 10 % per notch too, down toward 100 % and up toward 0 % |
| **60 Hz Screens at 100%** | Off by default. When checked, every screen faster than 60 Hz goes to 60 Hz while 100 % is on. Changing the refresh rate makes the screens go black for a second or two, which is why it is optional |
| **Start With System** | Starts the tray icon at login. The level that was on when you logged out or shut down is applied again |
| **Check for Updates** | Downloads the new release, checks its SHA256, installs it and restarts the icon, which keeps the level that is on. **Check for Updates Every Day** does the looking on its own |
| **Quit** | Always goes back to 0 % first, then closes the program |

The icon fills up with the level: a grey outline at 0 %, a green leaf that fills from the bottom by 10 % per step, fully lit with a glow at 100 %. It never blinks or animates.

![The tray icon from 0 % to 100 %, on a dark and a light panel](docs/tray-icons.png)

Coming from 1.3 or older, Eco becomes 50 % and MaxEco 100 %.

## What each level changes

N % means each limit goes N % of the way from where it was (0 %) down to the lowest the hardware accepts (100 %).

| Part | N % (1 to 99) | 100 % |
|---|---|---|
| CPU (any cpufreq driver: amd-pstate, intel_pstate, acpi-cpufreq) | highest frequency N % of the way from the top clock to the lowest one (on a Ryzen 7 9800X3D 4.80 GHz at 10 %, 2.94 GHz at 50 %, 1.07 GHz at 90 %). Governor `powersave`, energy preference `balance_performance` up to 33 %, `balance_power` up to 66 %, `power` above. Drivers without an energy preference (acpi-cpufreq) get `schedutil` instead of `performance`, because their `powersave` would pin the lowest clock | highest frequency = the lowest one, governor `powersave`, energy preference `power` |
| AMD graphics (amdgpu) | power cap N % of the way from its default to its minimum. A card with no screen and no power cap (an unused integrated GPU) goes to `low` | power cap at its minimum and `power_dpm_force_performance_level = low` |
| NVIDIA graphics (through NVML, the driver's own library) | power limit N % of the way from the default to the card's minimum, graphics and memory clocks capped N % of the way down (rounded up to the next clock the card has) | power limit at its minimum, graphics and memory clocks locked at their lowest values |
| Motherboard fans (Nuvoton nct67xx chips, found on most ASUS, MSI and ASRock boards) | every spinning fan gets a quiet curve written into the chip itself, following the CPU temperature: 35 % up to 55 °C, 60 % at 70 °C, 100 % from 80 °C | the same curve |
| NVIDIA fans | left as they were | left as they were |
| Screens | not touched | not touched, or 60 Hz with the option above |

Lower clocks also mean lower voltage: the CPU and the GPU pick their voltage from the clock they run at, so 100 % is the lowest voltage, heat and power the chips allow on their own. MaxEco never undervolts or goes past the limits the hardware reports, so no level can harm the hardware, and a CPU at 100 % use while capped is still drawing little power.

A level never raises a limit. When something was already set lower (by you or another tool), it stays where it was.

Switching between levels goes straight from one to the other, without passing through 0 %, and a fan curve that is already running is not written again.

Before changing anything, the root helper writes the current values to `/run/maxeco/state`. **0%** writes them back. `/run` lives in memory, so a reboot (or a power cut) always starts clean: nothing is changed on disk.

The fan curves run inside the fan chip, not in a program, so they keep speeding the fans up if something heats up even if MaxEco is closed or stuck. A chip that refuses the curve gets its fan back at 100 %.

The graphics card fans are left alone on purpose. NVML reports 30 % as the lowest speed of an RTX 3060 Ti, but at 30 % its fans do not spin at all (0 RPM, measured), so a fixed low speed is not safe. The card's own automatic curve is not quiet either: it held 53 % at 46 °C, louder than the 47 % the owner already had. Every level draws less than 0 %, so the fans you already use are enough.

Screens are the only part KDE remembers across a reboot, so when the 60 Hz option is used the tray keeps their previous modes in `~/.config/maxeco/display`. If the PC is turned off at 100 % with screens at 60 Hz, the next login puts them back (the tray does it when it starts with the system, otherwise a small autostart entry, `maxeco --restore-display`, that removes itself afterwards). GNOME has no command line tool for this, so there the option does nothing.

Not touched on purpose: the power-profiles-daemon profile, the boost/turbo switch (power-profiles-daemon writes the per core boost files itself, and the frequency limit already rules out turbo), PCIe ASPM, and USB power saving.

### Measured

Ryzen 7 9800X3D + RTX 3060 Ti, Roblox open in the background (a light scene), averages over 8 seconds, measured with MaxEco 1.2 (its Eco sat between today's 50 % and 80 %, its MaxEco is today's 100 %):

| | 0 % | old Eco | 100 % |
|---|---|---|---|
| CPU package (RAPL) | 38.8 W | 28.5 W | 23.9 W |
| GPU (NVML) | 106.5 W | 57.1 W | 33.7 W |
| GPU busy | 16 % | 31 % | 98 % |

At 100 % the graphics card works at 98 % just to show that light scene, which is why games crawl there (about 30 FPS in Roblox). Lower levels leave it plenty of room. With Roblox in front and moving, 100 % took the GPU from 164.9 W to 32.4 W.

The CPU number cannot go much lower on this chip: most of the 24 W is the I/O die, the cores themselves drop to 0.2 W at 100 %.

## How light is it

The tray program is written in C **without any C library**: its own system calls, its own minimal D-Bus client and nothing else. The binary has 37 KB.

| | |
|---|---|
| Memory (RSS, PSS and private are all equal) | 60 to 64 KB |
| CPU while idle | 0 (it sleeps in `ppoll()` and only wakes up when the tray host talks to it) |
| Wakeups while idle | 0 (measured on the running tray over 3 minutes: 0 context switches, 0 ns of CPU) |

The icon costs the panel nothing either. It is always reported as *Active* (Plasma only pulses tray icons that ask for attention), it is a plain SVG with no animation, and the panel is told to redraw it only when the level really changes.

The root part (`maxeco-helper`) only runs for a fraction of a second when the level changes (about 0.2 s on the PC above).

## Requirements

Linux on x86_64 with systemd and polkit 0.106 or newer (the version that reads JavaScript rules), glibc 2.34 or newer, and a tray that speaks StatusNotifierItem: KDE Plasma out of the box, GNOME with the *AppIndicator and KStatusNotifierItem Support* extension, and most other panels. For other architectures build from source with `make LIBC=1` (same program, linked to the C library, about 1.8 MB RSS because of the shared library).

The update window is a small Qt 6 program that only runs while updating (Qt 6 Widgets, already there on KDE Plasma). Without Qt 6 the updater uses notifications instead.

## Install

```sh
curl -fsSL https://raw.githubusercontent.com/Kxinha/MaxEco/main/install.sh | bash
```

The installer takes the package for your distro from the latest release, installs it only if its sha256 matches the release's `SHA256SUMS`, and uses the distro's own package manager (pacman, apt, dnf, zypper or rpm-ostree). It asks for the password once, with sudo in a terminal or the desktop's password dialog otherwise, and then starts the tray icon. To update, use **Check for Updates** in the tray menu (or run the command again).

Options go on the bash side of the pipe, for example `curl -fsSL .../install.sh | MAXECO_MIRROR=gitlab bash`:

| Option | What it does |
|---|---|
| `MAXECO_MIRROR=gitlab` | downloads from the [GitLab mirror](https://gitlab.com/kxinha/MaxEco) instead of GitHub |
| `MAXECO_VERSION=1.2.0` | installs that release instead of the latest one |
| `MAXECO_FORMAT=deb` | forces the package type (`arch`, `deb` or `rpm`) |
| `MAXECO_NO_START=1` | does not start the tray icon at the end |

Or download the package yourself from [Releases](https://github.com/Kxinha/MaxEco/releases/latest):

| Distro | File | Install | Remove |
|---|---|---|---|
| Arch, CachyOS, Manjaro, EndeavourOS | `maxeco-1.4.0-1-x86_64.pkg.tar.zst` | `sudo pacman -U ./maxeco-1.4.0-1-x86_64.pkg.tar.zst` | `sudo pacman -R maxeco` |
| Debian, Ubuntu, Mint, Pop!_OS | `maxeco_1.4.0-1_amd64.deb` | `sudo apt install ./maxeco_1.4.0-1_amd64.deb` | `sudo apt remove maxeco` |
| Fedora, Nobara | `maxeco-1.4.0-1.x86_64.rpm` | `sudo dnf install ./maxeco-1.4.0-1.x86_64.rpm` | `sudo dnf remove maxeco` |
| openSUSE | `maxeco-1.4.0-1.x86_64.rpm` | `sudo zypper install --allow-unsigned-rpm ./maxeco-1.4.0-1.x86_64.rpm` | `sudo zypper remove maxeco` |
| Bazzite, Silverblue, Kinoite | `maxeco-1.4.0-1.x86_64.rpm` | `rpm-ostree install ./maxeco-1.4.0-1.x86_64.rpm`, then reboot | `rpm-ostree uninstall maxeco` |

`SHA256SUMS` in the same release has the checksum of every file. Removing the package goes back to 0 % first.

From source (any distro, also how the packages are made):

```sh
make
sudo make install PREFIX=/usr
sudo systemctl daemon-reload
```

`packaging/build.sh` builds the source tarball, the three packages and `SHA256SUMS` into `dist/`, without root and on any distro (the `.deb` needs `dpkg-deb`, the `.rpm` needs `rpmbuild`).

Then open **MaxEco** from the application menu.

## How it works

```
tray (maxeco, user)
  1 to 100 %  systemctl start maxeco-level@N.service   first pulls in maxeco.service:
                                                         ExecStart = maxeco-helper save
  0 %         systemctl stop maxeco.service              ExecStop  = maxeco-helper off

maxeco-level@N.service (root, oneshot)
  ExecStart = maxeco-helper level N
```

`/usr/share/polkit-1/rules.d/50-maxeco.rules` lets the user sitting at the machine start `maxeco-level@1.service` to `maxeco-level@100.service` and start and stop `maxeco.service`, and nothing else, without a password. The menu uses steps of 10 %, but any whole percent works by hand, for example `systemctl start maxeco-level@35.service`. The helper keeps the current level in `/run/maxeco/level`, and `maxeco-resume.service` applies it again after a suspend, because graphics drivers forget clock locks while the card is powered off.

If another tool also tunes the GPU or the fans (an overclock service, a fan control panel), it must not fight MaxEco. `contrib/max-desempenho/` has the drop-ins used with max-desempenho and PC Panel: the fan panel is paused while a level is on, and both run again after going back to 0 %.

## Tests

```sh
tests/t_helper.sh                                          # helper against a fake sysfs tree (CPU, GPUs, fan chips), several levels
dbus-run-session -- python3 -I tests/t_tray.py build/maxeco  # tray on a private bus, fake tray host, systemctl and kscreen-doctor
tests/t_install.sh                                         # install.sh with fake curl, sudo and package managers, after packaging/build.sh
tests/t_update.sh                                          # the updater and its Qt window offscreen, fake curl, pacman and pkexec
```

None of them touches the real machine.

## License

MIT

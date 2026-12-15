# brain-deck

RAM-only Linux for the SHARP Brain PW-H7800 (PW-Sx5, i.MX283), built on
[buildbrain](https://github.com/brain-hackers/buildbrain)'s kernel, U-Boot and
Buildroot. buildbrain is a standalone clone in `buildbrain/` (pinned at
`2e954a9`); nothing in it is modified.

Only the PW-Sx5 generation is supported: the device trees (`imx28-pwsh5`), the
keyboard map, the sound codec module and the U-Boot build are for it. The
charger and power settings in `deckd` were measured on one PW-H7800 (register
dumps in `docs/`); other Sx5 models likely match, other generations need their
own device tree and must not use these charger values untested.

## Screenshots

Captured from the Brain's framebuffer (854x480).

| | |
|---|---|
| ![Home screen](docs/screenshots/home.png) Home screen | ![Read article](docs/screenshots/read-article.png) Internet > Read article: bookmarks saved for offline reading (`*`) |
| ![Reader mode](docs/screenshots/reader.png) A saved article in reader mode ([List of fallacies](https://en.wikipedia.org/wiki/List_of_fallacies), Wikipedia, CC BY-SA 4.0) | ![Dice](docs/screenshots/dice.png) Dungeon master's tools: a dice roll |
| ![Session prep](docs/screenshots/session-prep.png) Session prep: the example session | ![Battery health](docs/screenshots/battery-health.png) Settings > Battery health |
| ![Settings](docs/screenshots/settings-ibm-vga.png) Settings, in the IBM VGA font | ![Brogue](docs/screenshots/brogue.png) Brogue CE |

## Layout

| Path | What |
|---|---|
| `kernel/deck.config` | Kernel fragment over `brain_defconfig` (USB serial gadget, built-in initramfs, LZO, trimmed drivers) |
| `kernel/imx28-pwsh5-deck.dts` | Stock Sx5 device tree + micro-USB as device, RTC, power button, no SGTL5000 sound node |
| `kernel/patches/` | Kernel fixes applied to `linux-brain` at build time (the only change made inside `buildbrain/`) |
| `rootfs/` | Buildroot fragment, overlay (inittab, `/data` mount, USB gadget, nanorc), post-build hook |
| `br2-external/` | Buildroot packages: `deck-launcher` (from `launcher/`), `spleen-font`, `terminus-font`, `bitmap-fonts` |
| `launcher/deck.c` | Home screen on tty1: Terminal, Files, Internet, Notes, games, Tools, Settings, ... |
| `boot/uEnv.txt` | Read by the existing U-Boot: SD-only boot, quiet console, deck kernel/DT, `rootfstype=ramfs` (a tmpfs root is capped at half the RAM, ~48.5 MB, and the image's files take more: boot then stops while unpacking) |
| `docs/` | `BACKLOG.md` (ideas not started), `TRIMMED.md` (what was removed from the image and how to restore it), power register dumps |

## On the device

- The LCD shows the home screen. Arrows move, Enter/Right opens, Back/Home/Left returns.
- **Remote (computer on USB)** opens an SSH shell on the computer (`deck-remote`; target in
  `/data/.deck/remote`). If the computer doesn't answer and USB is in Computer mode, it first
  resets the link (switches the port to Accessories and back, as you would in Settings > USB:
  `S30usbgadget relink`) and waits up to about 20 s for it to come back.
- **Notes** are plain text files in `/data/notes`, edited with nano (`^O` save, `^X` exit).
  `/data` is the SD card's ext4 partition; everything else is in RAM and resets at boot.
- **Settings** groups USB, Bluetooth, Sound, Text font, Text size, Theme (Amber, Green phosphor, Nord;
  remembered in `/data/.deck/theme`), **Background** (Dark or Light: each theme has a light
  version, dark text on a light background, which hides reflections on the glossy screen;
  mc then uses its `modarcon16-defbg` skin) and **Battery health**: a text chart of the charge
  over the last day (half-block area chart, hours below; bright charging, dim plugged in,
  normal on battery, gaps while off or asleep), the charge/discharge rate and time to full/empty, from
  `/data/.deck/battery.log` (deckd, one line a minute). The chart takes the rows the text leaves;
  with large text, Up/Down and PgUp/PgDn scroll the screen.
- **Text font** (Settings) cycles nine hand-drawn bitmap fonts: Spleen, Terminus, Terminus Bold, Tamzen, Tamzen Bold, UW ttyp0, UW ttyp0 Bold, Leggie and IBM VGA (IBM's VGA and XGA fonts from the Oldschool PC Font Pack). The console shows each pixel on or off, so outline fonts (JetBrains Mono, Ubuntu Mono, dropped) looked jagged. Tamzen, ttyp0, Leggie and IBM are converted by `br2-external/package/bitmap-fonts/font2psf.c`, which doubles the pixels of a smaller size where a font lacks a large one. **Text size** cycles Very small / Small / Medium / Large: cells about 16, 20, 24 and 32 pixels tall (8x16 / 10x20 / 12x24 / 16x32 is 106x30, 85x24, 71x20 and 53x15 characters; ttyp0 uses 8x16 / 9x18 / 11x22 / 14x30, Leggie 9x16 / 9x18 / 12x24 / 18x32, IBM 9x16 / 12x20 / 12x24 / 16x32). Spleen has no size near 10x20 and skips Small: in Spleen, Small shows as its nearest size, and other fonts go back to Small. Both are remembered; the default is UW ttyp0, Small.
- The USB serial port still gives a root login (see below).
- **Keyboard help**: the Sym-key layer (Sym + Q..P = 1..0, add Shift for !@#...) and mc keys.
- **Files** opens Midnight Commander: /data left, /mnt right (mount a USB stick there).
- **Internet**: web (links, starting at DuckDuckGo Lite), **Read article** (reader mode: `deck-read
  <address>` shows only a page's article text, via rdrview, in links; it lists the pages bookmarked
  in links, newest first, so `a` in links on a page sends it there, or type an address. Pages are
  saved for later: reading one keeps its article text in `/data/.deck/saved/`, `s` saves every
  bookmark not saved yet, and saved pages (marked `*`) open offline; `r` saves a page again, `x`
  deletes the copy, and removing the bookmark in links deletes it too) and IRC (irssi). Needs Wi-Fi, or
  macOS Internet Sharing to the Brain's USB Ethernet device; the Brain then also syncs its clock (ntpd).
  `make deploy` finds the Brain at its sharing address (`tools/brain-addr.sh`).
- **Notes**: also "Today's journal" (a dated note, opened at its end) and "Search notes".
- **Notes > Read a note aloud...**: pick a note and flite reads it (`say -f`, which skips
  Markdown markers such as `#`, `-`, `*`, and speaks one sentence at a time so they get a
  pause between them); any key stops it.
- **Notes > Voice notes**: record from the built-in microphone into `/data/voice`
  (16 kHz mono WAV named by start time, ~1.9 MB a minute), with a timer, level meter and a
  rolling level graph; play back with a progress bar (Space pause, Left/Right 5 s), or
  delete. `deck-voice` does the recording and playback through arecord/aplay.
- **Music**: MP3s in `/data/music` (copy them with Files, a USB stick or scp), played by
  mpg123 with its own keys (Space pause, f/d next/previous, +/- volume, q quit).
- **Tools > Timer and alarm**: a timer in minutes or an alarm at HH:MM (`deck-alarm`; in RAM,
  a reboot forgets them). When one rings the screen comes on, "Ringing: ..." shows above the
  key hints and it beeps; any key silences it. The RTC can't wake the Brain, so while one is
  pending, sleep (power key, lid) only turns the screen off.
- **Tools > Speak** and `say "text"` / `say -f FILE`: text to speech with flite (US English,
  kal16 voice: ~4x faster than real time). flite lives on the SD card in
  `/data/.deck/extras` (4.7 MB, copied by `make deploy`), not in the RAM rootfs.
- **Beeps**: the console bell (Rogue, NetHack, the shell's `\a`) plays a beep through
  `deckd`'s uinput "deck-bell" device; on battery, two beeps at 15 % and at 5 %.
- **Sound**: the BU26154 codec (module from Mingyang Li's buildbrain audio branch, loaded
  by `S35sound`). **Settings > Sound**: volume, output (Auto, Speaker, Headphone), microphone
  gain, kept in `/data/.deck/sound` (`deck-sound`), with a test beep on each change. Auto
  follows the headphone jack: its switch is GPIO0_24 (low with a plug in), a
  `SW_HEADPHONE_INSERT` in the device tree's gpio-keys, tracked by `deckd` in `/tmp/deck-jack`.
- **Probe**: debug probes on the powered hub (USB set to Accessories). *ST-Link: RTT CLI*
  runs OpenOCD (generic Cortex-M over SWD, no reset/flash) and opens the SEGGER RTT channel;
  *Black Magic: target UART* opens the BMP's UART port; *USB board: serial monitor* opens a
  board's own USB serial port (XIAO ESP32-C6, Nicla Vision: native USB CDC, `ttyACM`) or a
  USB-serial adapter (CH340, CP2102, FTDI, PL2303: `ttyUSB`, baud from `USB_BAUD`) as a
  device monitor: you type on your own bottom line and Enter sends it (`USB_EOL`, default lf). Target output is amber, your typing white; PageUp scrolls
  back (tmux). The line being typed (until the target ends it) is white. Up/Down recall earlier
  commands (`/data/.deck/probe-history-rtt`, `-uart`, `-usb`). Settings (RAM range, channel, baud) in `/data/.deck/probe.conf`. Leave a
  terminal with Ctrl+Q.
- **Tools**: calculator (bc), calendar, and a to-do list (`/data/todo.txt`).
- **Tools > Network** (`deck-net`, on the interface with the default route, else the cable):
  devices on the network with vendor names (arp-scan), open common TCP ports on a host (nc;
  nmap needs C++, which the toolchain lacks), packet capture to `/data/captures/*.pcap` for
  Wireshark (tcpdump, Ctrl+C stops), route and loss to a host (mtr), and an iperf3 server
  (`iperf3 -c <Brain>` on the computer). Also in the shell: `socat`, `nc`, `picocom`, `flashrom`
  (CH341A SPI programmer: `flashrom -p ch341a_spi -r dump.bin`). Only on networks and devices
  you own or may test.
  These tools and flite live on the SD card in `/data/.deck/extras` (8.3 MB, copied by `make deploy`;
  the list is in `rootfs/post-build.sh`), with a small wrapper at each program's usual path in RAM.
- **Games > Dungeon master's tools (5E)** (`deck-dm`, on the SD card like the extras): monster,
  spell and item search (type part of a name and/or keys such as `cr5`, `cr1/2`, `dragon`, `forest`,
  `lvl3`, `cantrip`, `wizard`, `ritual`, `rare`, `wondrous`, `attunement`; Enter shows the entry),
  dice (`d20+5`, `4d6kh3`, `adv+7`, `dis`, `d%`; the total shows big in a box until the next key,
  the history below with the newest marked), random tables and an encounter generator (party
  size, level, difficulty, environment; DMG XP budget, monsters from the monster books only).
  **Session prep** keeps sessions as text files in `/data/ttrpg/sessions/<name>.txt`: notes,
  `# headings` for scenes, and while a session is open the tools add to it with `a` (a statblock,
  spell or item as a link, an encounter, a table roll). Enter on a line opens what it refers to
  (an encounter lists its monsters); `o` edits the file in nano (to reorder or write long notes).
  `make ttrpg` converts your own exported statblocks (monsters, spells, items; `TTRPG_SRC`, set on the command
  line or in `local.mk`) with `tools/ttrpg-convert.py` and copies them to `/data/ttrpg`: personal use, never in the
  image or this repo. Tables are `/data/ttrpg/tables/<name>.txt`, one entry per line (`3x ` weighs
  one, a book's `1-4.` ranges work, `{2d6}` rolls dice, `{name}` rolls on another table,
  `{2d6*name}` that many times; `_name` tables are parts, not listed). The list groups tables by
  the word before the first `-` (`gems-10`, `gems-50`... under Gems); a word with one table is
  listed by itself. Starters in `ttrpg/tables/` (NPCs, weather, rumors, dungeon rooms, traps,
  doors, trinkets), not overwritten on the Brain. `make ttrpg` also writes `magic-item-<rarity>`
  tables from your items and, from your DMG PDF (`DMG_PDF`; `tools/ttrpg-dmg.py`, pypdf in a venv
  in `out/`), the DMG's treasure: `hoard-cr0-4` ... `hoard-cr17`, `individual-cr0-4` ...
  `individual-cr17`, gems and art by value and Magic Item Tables A-I with the book's ranges. The
  app uses deck's theme colors.
- **Games > Text adventures** lists Z-machine games in `/data/games` and runs them in frotz
  (`make games` downloads the starter set in `tools/games.list`; add any .z3/.z5/.z8/.zblorb file).
- **Games > Roguelikes**: Rogue 5.4.4, Umoria 5.6, NetHack 5.0 (tty), Angband 4.2 and Brogue CE,
  all terminal builds in the image (`br2-external/package/`). `deck-roguelike` runs each with its
  saves, scores and options in `/data/games/<game>`; Brogue needs 100x34, so it runs in Terminus
  8x14 (106x34, filling the screen) and deck restores your font afterwards. The toolchain has no C++, which
  rules out Umoria 5.7+, Incursion and DCSS; Frozen Depths is closed-source x86 only.
- **Wi-Fi** (Settings) scans, connects, forgets networks and restarts (3: `deck-wifi down` then `up`) (`deck-wifi`, wpa_supplicant; the status refreshes until connected, and starts and stops are logged in `/data/.deck/wifi.log`) with a
  USB dongle on the hub, USB set to Accessories. Tested dongle: ASUS USB-N10 Nano B1 (RTL8188EUS,
  staging `r8188eu`, a module that `make deploy` puts in `/data/.deck/kmod`). Networks live in
  `/data/.deck/wpa_supplicant.conf` (keys hashed); deckd starts Wi-Fi when the dongle appears, so
  known networks join by themselves. The Brain calls itself `brain-deck` on the network, so the Mac
  finds it over Wi-Fi too (`tools/brain-addr.sh`: cable first, then `brain-deck`); `make deploy` and SSH
  work either way. Without the cable, `computer` (deck-remote) is the Mac on the LAN: `make deploy`
  leaves its name and address in `/data/.deck/computer`.
- **Bluetooth** (Settings) pairs keyboards with bluetoothctl (USB dongle on a powered hub, USB set to
  Accessories). Pairings live in `/data/.deck/bluetooth`; trusted devices reconnect at boot.
- **USB: Computer / Accessories** (Settings) switches the port by hand (the ID pin can't detect OTG
  adapters) and is remembered (`/data/.deck/usb-role`); the Brain starts in Accessories until
  Computer is chosen. Accessories needs a hub with its own power input; the Brain never supplies
  5 V, and the hub's power also charges it. Switch back to Computer for SSH and serial over the cable (or use Wi-Fi).
- **Power** sleeps and wakes; **ツール / 一覧から選ぶ** set brightness down / up and the
  **volume-marked page keys** (bottom left, ︽ / ︾) the volume, with a beep at the new level (`deckd`).
  **音声** is Ctrl; Alt is Sym + 音声, or Esc then the key.
- **Charging**: `deckd` runs the i.MX28 charger at 250 mA (Windows CE uses 100; 4.2 V limit),
  stopping at 4.17 V under charge (about 90%) and restarting below 4.0 V. To charge to 100%
  instead (the charger then stays on, as on Windows CE), type `f` + Enter in **Settings > Battery
  health**, or run `deck-charge full` (`deck-charge limit` goes back). The percentage is
  estimated from the voltage, corrected for the charge current and for the system's load
  when it runs from the battery, so it doesn't jump when you plug in or unplug. When USB sags too far
  under the Brain's load, the chip's 4.2 V rail browns out and nothing charges (seen through
  a USB-C hub: 4.4 V under load); the menus then say "USB power too weak to charge". The title bar shows `CHG` only
  while the chip reports charge current, `USB` when merely powered. After booting on battery
  and plugging USB in later, `deckd` first powers up the chip's charge path, which the
  stock loader only sets up when USB is present at power-on (logged in
  `/data/.deck/charge.log`). The system then still runs from the battery, so it charges more slowly (Battery health says so);
  only if no current flows at all do the menus show "Reboot with USB cable in to charge.". A boot
  with the cable in moves the system onto USB power. With the cable in at power-on, `deckd` switches the
  4.2 V rail to the settings Windows CE charges a flat battery with. Charging continues
  while the Brain sleeps. A USB power drop while charging (unplug, switching the USB mode)
  leaves the chip's 4.2 V rail in brown-out; `deckd` notices and restarts the charge path.

## Setup (once)

The project lives on a case-sensitive volume (the kernel tree has case-colliding
files). After a reboot, remount it:

    hdiutil attach ~/brain-deck.sparsebundle -mountpoint ~/brain-deck -nobrowse

The Docker images and Buildroot output volume come from buildbrain
(`make docker-build docker-buildroot-build docker-buildroot-full` in `buildbrain/`).

## Build

    make

Output in `out/`: `zImage-deck` (kernel with the rootfs inside), both device
trees (`imx28-pwsh5-deck.dtb`, `imx28-pwsh5-deck-otg.dtb`, which the Brain
boots), `uEnv.txt`, the sound module `brain-bu26154.ko`, `kmod/` (the Wi-Fi
driver) and `extras/` (programs kept on the SD card, such as flite and deck-dm).

Per-machine settings go in `local.mk` (git-ignored), e.g.:

    TTRPG_SRC = /Volumes/<disk>/<your exported statblocks>
    DMG_PDF = /Volumes/<disk>/<Dungeon Master's Guide>.pdf
    BRAIN = root@10.42.0.1

## Deploy

Over the USB cable (Brain running and plugged in, Settings > USB set to Computer):

    make ssh-key     # once: project key in keys/ (git-ignored), authorized on the Brain
    make deploy      # build, install on the SD boot partition, reboot
    make settime     # set clock + RTC and time zone from the Mac (re-run after DST changes)
    make grow-data   # once per card: back up /data to backup/, make /data fill the card
    make games       # download tools/games.list into games/, copy to /data/games
    make ttrpg       # your exported statblocks and DMG tables to /data/ttrpg (TTRPG_SRC, DMG_PDF)

Where the Brain is: `tools/brain-addr.sh` tries the cable (`10.42.0.1`, or the
address macOS Internet Sharing leased it), then Wi-Fi (`brain-deck`, the name it
gives the router, or `BRAIN_WIFI=<address>`). Pass `BRAIN=root@<address>` to
skip the lookup. Small targets work over Wi-Fi, but use the cable for `make
deploy`: the 26 MB kernel upload has dropped over the USB Wi-Fi dongle. A
dropped upload changes nothing: `tools/boot-install.sh` checks every file
arrived before it touches the boot partition.

U-Boot (rarely needed: the image runs the original one):

    make uboot         # build U-Boot (pwsh5 + uboot/patches/) as out/edsh5exe.bin
    make deploy-uboot  # install it on the SD card (old one kept as .prev), reboot

A broken U-Boot stops Linux from booting, but Windows CE still boots with the
card removed. To recover, put the card in the Mac and copy the original
`edsh5exe.bin` (Brainux's `nk/edsh5exe.bin`) back onto its boot volume.

`deploy` keeps the previous files as `*.prev` on the boot partition: if a new
kernel does not boot, put the card in the Mac and rename them back.
`grow-data` recreates the `/data` filesystem (the stock image's ext4 uses
features this e2fsprogs cannot check) and restores all of `/data` from the
backup it just made; it stops before formatting unless every file arrived.

First install, by SD card: flash buildbrain's `sd_buildroot.img`, copy
`nk/edsh5exe.bin` to the root of the boot partition (direct boot), then:

    cp out/* /Volumes/boot/ && diskutil eject /Volumes/boot

## Clock

The i.MX28 RTC (disabled by Brainux) is enabled in `imx28-pwsh5-deck.dts`, with
its watchdog disabled in `deck.config` (it would force USB-recovery boot after a
watchdog reset). The kernel restores the time from the RTC at boot.

The RTC can lose the time (after reset-button presses it read 1996). A clock
earlier than the image's build (`/etc/deck-build-epoch`) is taken as wrong:
`S60clock` then asks the computer on the cable for the time every 30 s, over
Remote's SSH login (`/data/.deck/remote`; macOS needs Remote Login on), and
sets the clock and RTC once it answers. With Internet Sharing, NTP sets it too.

## Connect over USB

One cable gives both a serial console and an Ethernet link.

**SSH / files** (the Brain is `10.42.0.1`; the Mac gets `10.42.0.x` by DHCP,
with no route or DNS, so the Mac's internet is unaffected):

    ssh -i keys/deck -o UserKnownHostsFile=keys/known_hosts root@10.42.0.1
    rsync -av -e "ssh -i keys/deck -o UserKnownHostsFile=keys/known_hosts" root@10.42.0.1:/data/notes/ ~/brain-notes/   # pull notes
    rsync -av -e "ssh -i keys/deck -o UserKnownHostsFile=keys/known_hosts" ~/brain-notes/ root@10.42.0.1:/data/notes/   # push notes
    scp -O -i keys/deck -o UserKnownHostsFile=keys/known_hosts file root@10.42.0.1:/data/   # -O: no sftp-server on the Brain

SSH takes keys only (password logins are off, `-s` in `rootfs/overlay/etc/default/dropbear`):
`make ssh-key` creates the project key and authorizes it. On a card with no key
authorized yet, SSH can't log in to do that: log in on the serial console below
and append `keys/deck.pub` to `/root/.ssh/authorized_keys` (kept on `/data`).
SSH answers on the USB link and, with Wi-Fi up, on the Wi-Fi address.

**Serial console** (works even if networking is broken):

    screen /dev/tty.usbmodem* 115200

Log in as `root`. Quit `screen` with `Ctrl-a k`.

## Issues

Report bugs and findings in the repository's
[Issues](https://github.com/gsivori/brain-deck/issues). Hardware findings
(register dumps, what a peripheral or dongle does) are welcome too. Include:

- the model (PW-H7800 or another Brain) and what's plugged in (hub, dongle, keyboard)
- what you did, what you expected and what happened, and whether it repeats
- the USB mode (Computer or Accessories) and whether it booted on battery or USB
- logs from the Brain, if you can reach it: `dmesg`, `/var/log/messages`,
  `/tmp/boot-times`, and `/data/.deck/wifi.log` or `/data/.deck/charge.log`
  for Wi-Fi or charging

Check logs before posting them: they can contain your network names and addresses.

## Contributing

Pull requests are welcome. Before you start:

- Read `AGENTS.md`: how to build, deploy and test, and the known hardware
  hazards (charger values, warm reboots, U-Boot recovery).
- Change this repo, not `buildbrain/`; kernel fixes go in `kernel/patches/`.
- Test on a Brain, not only the build, and say in the pull request what you
  checked on the device. If you can't test some of it, say what's untested.
- Don't write power or pinmux registers with values that weren't measured, and
  put new measurements in `docs/`.
- Keep book-derived or other copyrighted game data out of the repo: `make
  ttrpg` reads it from your own files into `out/` only.
- Ideas not started yet are in `docs/BACKLOG.md`; what was removed from the image is
  in `docs/TRIMMED.md`.

## License

GPL-2.0-only (`LICENSE`), the kernel's license. Downloaded and built
software (buildbrain, Buildroot packages, fonts, games) keeps its own license.

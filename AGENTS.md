# AGENTS.md

Working notes for agents (and humans) changing brain-deck: a RAM-only Linux
"cyberdeck" for the SHARP Brain PW-H7800 (i.MX283, 128 MB RAM, 854x480 LCD).
What the system does is in `README.md`; ideas not started are in
`docs/BACKLOG.md`; what was removed from the image is in `docs/TRIMMED.md`.

## Ground rules

- Never add AI attribution to commits or PRs (no Co-Authored-By, no
  "Generated with" lines). Commit only when the user asks.
- Change things in this repo, not in `buildbrain/` (an upstream clone). The
  one exception is kernel fixes: keep them as patches in `kernel/patches/`,
  applied idempotently by `make kernel`.
- Hardware is part of the loop: a passing build proves little. Deploy, then
  check on the device (see "Verify on the device").
- Hardware pokes: reads are fine; ask before writing registers whose effect
  you can't undo (POWER block, pinmux), and restore anything you change by
  hand. Never enable the charger with values that weren't measured (see
  `docs/hw_power-*.txt`).

## Environment (macOS host)

- The project lives on a case-sensitive volume (the kernel tree breaks on
  APFS's default). After a Mac reboot:
  `hdiutil attach ~/brain-deck.sparsebundle -mountpoint ~/brain-deck -nobrowse`
- Builds run in Docker (OrbStack, amd64 under Rosetta): images
  `buildbrain-builder:local` (kernel, dtc) and `buildbrain-buildroot:local`
  (Buildroot), output in the named volume `buildbrain-buildroot-output`.
  Inspect it with `docker run --rm -v buildbrain-buildroot-output:/o alpine ...`.
- Full Buildroot builds with new packages take 10+ minutes: run them in the
  background. Incremental `make deploy` takes a few minutes.
- Editor diagnostics for `launcher/*.c` (missing `linux/input.h`, `EV_*`) come
  from macOS clang and are expected; the real compile happens in Buildroot.
- Shell gotchas: zsh doesn't word-split `$VAR` (use a function like
  `b() { ssh ... "$@" </dev/null; }`); use `/usr/bin/grep` if `grep` is
  shadowed; use `$HOME`, not `~`, inside arguments like `if=`.

## Build and deploy

```
make            # rootfs (Buildroot) -> kernel with built-in initramfs -> dtbs -> out/
make deploy     # build, copy out/* to the SD boot partition over SSH, reboot
make games      # download tools/games.list, copy to /data/games
make settime    # set clock + RTC + time zone from the Mac
make ssh-key    # once: keys/deck, authorized on the Brain
```

- `make deploy` installs via `tools/boot-install.sh`: it writes `*.new`, then
  swaps, keeping one `*.prev` per file (the boot partition is only 63 MB, so
  older `.prev` copies are deleted first). Rollback from the Mac: rename
  `zImage-deck.prev` to `zImage-deck` on the card's boot volume.
- The Brain boots `imx28-pwsh5-deck-otg.dtb` (`boot/uEnv.txt`); both DTBs are
  always built and installed. `imx28-pwsh5-deck-otg.dts` includes the plain one.
- Buildroot never removes files when you deselect a package/option: delete
  them from the target dir (see `build/packages-file-list.txt`) and rebuild
  affected packages (e.g. `busybox-rebuild` to restore applet links).
- `deck-launcher` (launcher/) is rebuilt every time (`-dirclean` in `make
  rootfs`); other packages only when Buildroot thinks they changed
  (`<pkg>-dirclean` forces it, e.g. after adding a patch).

## U-Boot (edsh5exe.bin)

- `make uboot` builds U-Boot as Brainux's CI does (`pwsh5_defconfig`, wrapped
  into an NK.bin by `nkbin_maker/bsd-ce`) plus `uboot/patches/*.patch`, as
  `out/edsh5exe.bin`. `make deploy-uboot` installs only that file (via
  `tools/boot-install.sh` with `FILES=edsh5exe.bin`), keeping `.prev`.
- The stock bootloader runs `edsh5exe.bin` from the SD card's boot
  partition; U-Boot then loads the kernel. A broken U-Boot means Linux won't
  boot from the card, but **Windows CE still boots with the card removed**.
- Recovery: on the Mac, copy the original back onto the card's boot volume:
  `cp backup/uboot-20261109-204054/files/edsh5exe.bin /Volumes/<boot>/`
  (md5 7d464fa6855929064ac341d19cb03b63; identical to Brainux's
  `nk/edsh5exe.bin`, which is also on the card). Ask the user before any
  `deploy-uboot`, and only test U-Boot changes with that path ready.
- We run the original U-Boot (no patches). The 4.2 V charging rail is set up
  by the stock Sharp loader *before* U-Boot whenever USB power is present at
  power-on, so U-Boot can't help with charging (tried 2026-11-09).

## Reaching the Brain

- The Brain starts in Accessories mode (powered hub: Wi-Fi, Bluetooth,
  charging) unless Settings > USB was last set to Computer
  (`/data/.deck/usb-role`). `tools/brain-addr.sh` prints the first address
  that answers SSH: the cable's (`10.42.0.1`, or the Internet Sharing lease
  `192.168.2.x`), then Wi-Fi (`brain-deck` in the router's DNS, or
  `BRAIN_WIFI=<address>`). Or pass `BRAIN=root@<address>` to make.
- USB cable to the Mac (Computer mode): composite gadget (ACM serial + ECM
  Ethernet).
- SSH: `ssh -i keys/deck -o UserKnownHostsFile=keys/known_hosts root@$(tools/brain-addr.sh)`
  (key only; passwords are off). Serial console: `/dev/tty.usbmodem*`.
- In Accessories mode there is no cable link: SSH only over Wi-Fi. If Wi-Fi
  is down, the user switches to "Computer" and reconnects the Mac cable.
- Brain to Mac (`ssh computer`, deck-remote): the Mac's `~/.ssh/authorized_keys`
  limits the Brain's key to `from="10.42.0.1,192.168.2.*,<home LAN>.*"`
  (cable, Internet Sharing, the home LAN).
- If the Mac's `en8` has no address after Internet Sharing was turned off,
  the user must replug the cable.
- The rootfs is RAM: edits on the device vanish at reboot. Persistent state
  is on `/data` (SD card ext4): `/data/.deck/` holds settings, keys, pairings.
- To keep a test running while the link drops, start it with `setsid ... &`
  and write results to `/data` or `/tmp`, then read them after reconnecting.

## Verify on the device

- `cat /tmp/boot-times` (per-init-script timings) and
  `dmesg | grep "Run /init"`; keep boot time in mind when adding packages.
- `/tmp/hw_power-boot.txt`: POWER block as the bootloader/Windows CE left it.
- `cat /tmp/deck-battery`, `devmem 0x80044030 32` (charger), `/sys/class/udc/*/state`.
- Things only the user can check: anything on the LCD, sound, touch, the
  keyboard, the lid, and anything needing Accessories mode. Ask them, and
  give exact steps.

## Known hazards

- A warm reboot while the charger runs hangs the next boot after U-Boot
  ("loading device tree ... OK"). The fix is `killall deckd` as the first
  inittab shutdown action; if you must reboot an old image, first
  `kill -STOP $(pidof deckd); devmem 0x80044030 32 0x00010000`.
  The user recovers a hang with the reset button.
- `deckd` rewrites the charger register every 5 s: freeze it (`kill -STOP`)
  before experimenting with `HW_POWER_CHARGE`, and `kill -CONT` afterwards.
- Don't blank the framebuffer (`FBIOBLANK`) without testing it first: the
  stock Brain LCD driver then stopped updating. kernel/patches/0003 should fix
  that (disable now marks the pipe off and enable re-initialises the panel),
  but only suspend/resume has been tested.
- Sleep: deckd turns the backlight off, and the LCD driver puts the panel to
  sleep (Display Off + Sleep In, patch 0003). Measured 2026-12-03: ~13 mV/h
  asleep (was ~43), ~94 mV/h idle awake. The kernel's i.MX28 suspend is only
  a WFI (no DRAM self-refresh), so most of what's left is SoC and DRAM.
  Tried and dropped:
  - CPU on the 24 MHz crystal around the WFI (CLKSEQ.BYPASS_CPU): the Brain
    never woke up.
  - Stopping SAIF0's MCLK to the BU26154 across suspend: sound was gone after
    a long sleep (registers looked fine) until a reboot.
  - Cutting the USB port's power in Accessories mode: nothing to save, the
    Brain never supplies 5 V there.
- `gpio-keys` must be unbound at shutdown (inittab), or warm reboots hang.
- The console is `quiet loglevel=1`: kernel messages don't reach the LCD;
  use `dmesg` or `/var/log/messages`.
- RAM at boot: the initramfs sits in the kernel image *and* unpacked in RAM
  until `/init` runs. Stored raw, a 39 MB cpio (the roguelikes) made a 49 MB
  Image and boot stopped at 2.6 s on a black screen with a Mem-Info dump
  (2026-11-12); it is now LZO-compressed (27 MB Image). Watch `ls -la
  images/rootfs.cpio` when adding packages, and `free -m` after boot.
- Warm state hides missing init: a reboot keeps SoC and codec registers, and
  "power off" with the USB cable in doesn't remove power either. Only a
  power-on from the battery starts from reset values. Example: the SAIF clock
  mux (DIGCTL) was set by Windows CE long ago and survived; after a battery
  power-on, capture hung until brain-bu26154 set it itself (2026-11-13).
  Test hardware bring-up after a battery power-on.
- Recovery without an SD reader: boot Windows CE, connect USB to the Mac and
  choose the memory-card PC connection: the card's boot partition mounts on
  the Mac. To see why Linux hangs, drop `quiet loglevel=1` from `uEnv.txt`
  for one boot.

## Where things live

| Path | What |
|---|---|
| `launcher/deck.c` | Home screen on tty1 (menus, notes, games, tools, settings, touch) |
| `launcher/deckd.c` | Power button, lid, brightness, charger, battery % (`/tmp/deck-battery`) |
| `rootfs/overlay/` | inittab, init scripts, network, tmux/shell config, helper scripts |
| `rootfs/buildroot.config`, `rootfs/busybox.config` | Package selection |
| `rootfs/post-build.sh` | Symlinks into `/data`, removed Buildroot scripts |
| `kernel/deck.config`, `kernel/*.dts`, `kernel/patches/` | Kernel fragment, device trees, patches |
| `br2-external/` | Local Buildroot packages and package patches (`patches/<pkg>/`) |
| `tools/` | Mac-side helpers (deploy, settime, grow-data, games, brain-addr) |
| `kernel/modules/` | Out-of-tree modules (BU26154 codec), built by `make kernel`, copied to `/data/.deck/modules` by `make deploy` |
| `out/extras/` | Built programs kept on the SD card, not in the RAM rootfs (flite): moved there by `post-build.sh`, copied to `/data/.deck/extras` by `make deploy` |
| `docs/` | Backlog, trimmed items, register dumps, hardware findings |

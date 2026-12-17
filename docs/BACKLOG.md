# Backlog

Ideas agreed on but not started, roughly in priority order.

## Known issues (short list)
- Charging needs Windows CE's 4.2 V rail setup after every cold start
  (power off, flat battery, reset button). See next section.
- USB link can stay "suspended" after the Brain sleeps or after a replug
  (UDC state `suspended`/`powered`, Mac shows no device). Workaround:
  replug into a port directly on the Mac, or on the Brain:
  `echo disconnect > /sys/class/udc/ci_hdrc.0/soft_connect; sleep 1;
  echo connect > /sys/class/udc/ci_hdrc.0/soft_connect`. After a sleep,
  deckd now relinks by itself (S30usbgadget relink) if the state is still
  `suspended`/`powered` about 8 s after resume; deployed 2026-12-15, the
  stuck case not yet seen with it. A stuck link after a replug (no sleep)
  is not covered.
- The Brain isn't detected through the user's USB-C dock (2026-11-09);
  direct Mac ports work.
- Reset button while charging can hang the next boot at the U-Boot screen
  (2026-11-10; a second reset boots). Probably the same cause as the
  warm-reboot hang (charger left on); a reset gives deckd no chance to stop it.
- Probe menu: RTT (generic Cortex-M33, STM32U375) and BMP UART untested
  against real targets.
- Unplugging the hub/OTG adapter in Accessories mode locks the Brain up
  (2026-11-16; reset button needed). Workaround: switch USB to Computer
  first. Look at it with enough battery: dmesg/`/var/log/messages` of a
  replug, the hub's devices (Wi-Fi, Bluetooth) going away, deckd's
  sourcing_vbus() and the charger while the port's power vanishes.
- Through the user's USB-C dock, charging fails near empty (2026-11-16,
  3.39-3.45 V): "4.2V rail brown-out" every minute in charge.log, VDD5V
  ~5.0 V. A powered hub on the OTG adapter (Accessories) charged it.

## Sleep drain
Asleep, the Brain still loses about 7 %/h. On 2026-12-15/16 it went from 98 %
(4.09 V, just off the charger) to 31 % (3.61 V) in 9.5 h, about 50 mV/h, or
40-45 mV/h once the first-hour relaxation off the charger is allowed for. A
full charge lasts about 14 h asleep. That's about what it was before the LCD
panel sleep (kernel patch 0003), so most of the draw is elsewhere.

Main suspect (from the code, 2026-12-17): Linux's "deep" sleep on the i.MX28
is only `cpu_do_idle()` (arch/arm/mach-mxs/pm.c). PLL0 stays at 480 MHz, the
CPU/HBUS/EMI clocks at full speed, the DRAM isn't put into self-refresh and
VDDD isn't lowered, so asleep is about idle with the screen off. There's no
cpufreq either. Freescale's own kernel (arch/arm/mach-mx28/pm.c plus an
assembly routine run from on-chip SRAM) did real sleep: DRAM self-refresh,
CPU onto the 24 MHz crystal, PLLs off, VDDD down. Windows CE on the Brain most
likely does the same (Sharp built on Freescale's BSP; the charger setup
already matched it).

Steps:
1. Baseline under Windows CE: charge full, boot the original dictionary
   (no Linux), sleep overnight unplugged, note times and %. That shows what
   the hardware reaches.
2. Cheap check under Linux: one hour awake with the screen off against one
   hour asleep, on battery, compared in battery.log. Nearly equal drain
   confirms that sleep saves almost nothing.
3. Small, safe extras to try along the way, one per night:
   - Audio: SAIF0 clock (22.6 MHz) still runs; power the codec and speaker
     amp down before sleep.
   - USB0 PHY stays on (480 MHz) after unplugging; turn it off in suspend
     when no cable is in. In Accessories mode, make sure VBUS to the hub and
     Wi-Fi adapter is cut before sleep.
   - SD (vddio-sd0, SSP0 57.6 MHz) and the backlight supply: small, check last.
4. Port Freescale's sleep in stages, each checked over one night:
   a. CPU and HBUS onto the 24 MHz crystal before idling, back on wake.
   b. PLL0 off while asleep.
   c. DRAM self-refresh, from a routine in on-chip SRAM.
   d. VDDD lowered.
   These write POWER/CLKCTRL registers: ask before each step (AGENTS.md). A
   failed DRAM hand-off freezes the Brain until the reset button and loses
   only the session.
Not suspects: Wi-Fi (no adapter in Computer mode), RTC, LRADC.
If a current meter or USB power meter is at hand, the sleep current itself
would replace the night-long tests.

## Accessories (hub) as the default: what's left
Done 2026-11-16: the Brain starts in Accessories (remembered choice), the Mac
finds it over Wi-Fi, `computer` is the Mac on the LAN. Left: the unplug
lock-up above; Wi-Fi away from home (no `brain-deck` name in other routers'
DNS: use `BRAIN_WIFI=<address>`, or mDNS some day).

## Charging after a cold start (4.2 V rail)
Linux can't charge after a cold start: the charger feeds from the 4.2 V
rail (HW_POWER_DCDC4P2 + 5VCTRL), which only Windows CE configures; the
config survives warm reboots, so charging "worked" until the battery ran
flat on 2026-11-08. Cold start: DCDC4P2=0x00000018, 5VCTRL=0x04300115
(4P2 off, CHARGE_4P2_ILIMIT=0, PWD_CHARGE_4P2 set, ILIMIT_EQ_ZERO set).
Working (Windows CE): DCDC4P2=0x10C00000, 5VCTRL=0x0403F113.
Writing those values by hand, in various orders, did not produce charge
current (battery voltage didn't rise; 4P2 brown-out flag when DCDC was
switched to 4P2). Next: port the documented sequence from
buildbrain/u-boot-brain/arch/arm/cpu/arm926ejs/mxs/spl_power_init.c
(mxs_enable_4p2: FETs/linregs, 4P2 params, ENABLE_LOAD while ramping
CHARGE_4P2_ILIMIT, then DCDC source switch) into deckd, and verify with a
voltage rise, not CHRGSTS (CHRGSTS reads 1 with no current flowing).
Also: 300 mA charging (tried) browned out the rail at ~3.6 V battery.

Tried 2026-11-08: a faithful port of U-Boot's mxs_power_enable_4p2() (core
supplies on linregs, 4P2 params, ENABLE_LOAD, PWD_CHARGE_4P2 cleared, DC-DC
input to 4P2 with the ENGR00115837 dance, BO-guided ILIMIT ramp) run from
Linux userspace (deckd --4p2, after writing the cold-start values) killed
the device outright (needed the reset button). Likely cause: DC-DC (which
powers the CPU) is switched to 4P2 before the 4P2 capacitor has charged.
The code was removed again. Measured in the same run: Windows CE's setup
(as it stands after warm reboots: DCDC4P2=0x10C00000, 5VCTRL=0x0403F113)
gives a 56 mV rise at 100 mA; cold-start values give none. Right after
Windows CE, DCDC4P2=0x00C01000 and 5VCTRL=0x04027153.
Ideas if retried: bring up 4P2 *without* the DC-DC handover (charger only),
or do it in U-Boot before Linux starts (u-boot-brain), where U-Boot's own
code is designed to run.

Found 2026-11-09: the stock Sharp loader (before U-Boot) brings the rail
up itself whenever USB power is present at power-on; a reboot with the cable
in gives Windows CE's values (DCDC4P2=0x10C00000, 5VCTRL=0x0403F113) and
charging works. The rail is off only after booting on battery and plugging
USB in later (a flat battery forces exactly that). A U-Boot command for it
(deck4p2) was built and tested but could never trigger, and was removed.
Fixed in deckd (now charge_path_restart): only 5VCTRL is needed (PWD_CHARGE_4P2 off,
ILIMIT ramped to 0x3F, ILIMIT_EQ_ZERO off): +45 mV in 20 s at 100 mA.
But the system then still runs from the battery (no ENABLE_DCDC), and 100 mA
barely matched its draw: plugged in overnight, the battery went flat
(2026-11-10; the status bar showed CHG and a frozen 57%). Now deckd charges at
250 mA in that case, lets the percentage fall, and the menus show "Reboot
with USB cable in to charge." To verify: battery voltage trend over 10+ min.
Later on 2026-11-11, flat battery (3.4 V) after a boot with the cable in
(loader setup, DCDC4P2=0x10C00000, 5VCTRL ILIMIT 0x27): 4P2 brown-out, no
voltage step with the charger off/100/250 mA, ILIMIT 0x3F didn't help. The
log shows 4P2 brown-outs all through 2026-11-10 at 3.6-3.9 V too. Windows CE
while charging has DCDC4P2=0x00C01000 (DROPOUT_CTRL source 4P2, BO 0x10);
next test (needs the user's OK): write that by hand. Also: Windows CE stops
charging when it sleeps (user, 2026-11-11). Linux sleep does not: 10 min
asleep raised the charger-off voltage 3690 -> 3698 mV, registers unchanged.
Run-time switch loader <-> Windows CE DCDC4P2 value at 3.7 V: survives, both
charge (+56 / +62 mV). deckd now switches the loader's value to Windows CE's
when fed from USB; whether that lets a flat battery charge is still unproven.
Root cause found later on 2026-11-11: a USB power drop while charging (role
switch to Accessories, unplug) leaves 4P2 in brown-out for good: no charge
current, system on battery. Restarting the charge path (charger off,
PWD_CHARGE_4P2 set, ILIMIT 0, 1 s, then the usual ramp) cleared it at 3.46 V:
+65 mV step, and the charger-off voltage rose 150 mV (system back on USB).
deckd now does that whenever it sees the brown-out while plugged in (at most
once a minute, logged with STS after).
2026-11-12: battery at rest 3802 mV (~48%); +51 mV at 100 mA, +80 at 250 mA;
system load on the battery ~100 mV (first read as 150, which made unplugged
readings ~15 points high): internal resistance roughly 0.3-0.5 ohm
(worn?). deckd now charges at 250 mA always, corrects the percentage for load
sag, and logs the battery each minute (Settings > Battery health). Next: from
a full charge + discharge in the log, estimate the capacity left.
Same day: brown-out every minute and no charge current at 100 or 250 mA:
USB at the Brain sagged to 4.38-4.46 V under load (5.02 V with the charge
path off) through a RayCue USB-C hub; a direct cable to the Mac gave 4.57 V
and charged (+90 mV in 5 min, no brown-out). deckd now reports "USB power
too weak to charge" when the rail is still browned out after its restart,
and doesn't count that as CHG.

## Text size from anywhere
A key combination that cycles the text size (Settings > Text size) from any
screen, not just the Settings menu: e.g. in probe terminals, where the
smallest font is hard to read (user request 2026-11-10).

## E-book reading
Plain-text books (Project Gutenberg) in a pager tuned for the screen.

## Internet over Bluetooth (phone tethering)
Bluetooth PAN from an iPhone (Personal Hotspot over Bluetooth), using the
Plugable dongle already paired for the keyboard. Needs CONFIG_BT_BNEP (bluetoothd
logs "kernel lacks bnep-protocol support"), BlueZ's network plugin, and a DHCP
client on bnep0 (reuse udhcpc-usb0.sh). ~1-2 Mbit/s; works away from the Mac.
Still needs USB Accessories mode + powered hub. iPhone PAN can be pickier than
Android. Alternative later: a Wi-Fi dongle (driver + wpa_supplicant).

## Sound (speaker, microphone)
Working since 2026-11-12: the codec at i2c0 0x1a is a ROHM BU26154 (even
register indexes read, odd ones write: hence each value "at two neighbouring
addresses" in docs/codec-0x1a-regs.txt; MAPCON 0, CLKSEL 6, SAI 0x80 match).
Driver: Mingyang Li's bring-up module from buildbrain branch
lmy/buildroot-audio (tested there on a PW-SA3 with the PW-SH3 tree; the SH3
and SH5 share imx28-brain.dtsi's audio wiring), in kernel/modules/, loaded by
S35sound. Speaker tone and an intelligible microphone recording confirmed on
the PW-H7800. Limits: 44.1 kHz S16_LE only (asound.conf converts), one stream
at a time, mono mic (left slot) and quiet even at 27 dB.
Done since: Settings > Sound (volume, output, mic gain), Voice notes, and the
headphone jack: GPIO0_24 (GPMI_RDN pad, already GPIO), low with a plug in,
found by sampling HW_PINCTRL_DIN while replugging (2026-11-12); Auto output
switches within a second. Headphone *audio* itself is untested.
Done 2026-11-12: the console bell as a beep (uinput), low-battery beeps,
Timer and alarm, Music (mpg123, +0.23 MB zImage / +0.44 MB rootfs with the
rest), Speak (flite kal16 on /data, 4.7 MB; slt sounded better but took 7 s
of CPU for 1.6 s of speech). espeak-ng needs C++ (not in our toolchain).
Next: a proper DT-bound codec + machine driver instead of the module's
hard-coded setup; headphone audio itself is untested.

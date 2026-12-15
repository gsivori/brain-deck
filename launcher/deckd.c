/*
 * deckd: hardware keys that must work everywhere (also inside nano or a shell).
 *
 *   Power (press + release)    suspend to RAM; Power again resumes
 *   Lid closed                 suspend to RAM; opening it resumes
 *   Brightness down / up       backlight (Brain: ツール / 一覧から選ぶ)
 *   Volume up / down           deck-sound (Brain: ︽ / ︾, volume marks)
 *
 * Reads every /dev/input/event* device without grabbing it, so the same
 * keys still reach the console. Brightness is remembered on /data.
 *
 * Also runs the battery charger, which nothing else does under Linux (see
 * charge_tick()), and starts Wi-Fi when a dongle appears (wifi_tick()).
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define BACKLIGHT_DIR "/sys/class/backlight"
#define BRIGHT_PREF   "/data/.deck/brightness"
#define MAX_DEVS      8

static char bl_path[256];   /* .../brightness */
static int bl_max = 7;

static int read_int(const char *path, int fallback)
{
	FILE *f = fopen(path, "r");
	int v = fallback;

	if (f) {
		if (fscanf(f, "%d", &v) != 1)
			v = fallback;
		fclose(f);
	}
	return v;
}

static int write_str(const char *path, const char *s)
{
	int fd = open(path, O_WRONLY), ok;

	if (fd < 0)
		return -1;
	ok = write(fd, s, strlen(s)) == (ssize_t)strlen(s);
	close(fd);
	return ok ? 0 : -1;
}

static void set_brightness(int v)
{
	char s[16];

	snprintf(s, sizeof s, "%d", v);
	write_str(bl_path, s);
}

static void find_backlight(void)
{
	DIR *d = opendir(BACKLIGHT_DIR);
	struct dirent *e;
	char p[256];

	while (d && (e = readdir(d))) {
		if (e->d_name[0] == '.')
			continue;
		snprintf(p, sizeof p, BACKLIGHT_DIR "/%s/max_brightness", e->d_name);
		bl_max = read_int(p, 7);
		snprintf(bl_path, sizeof bl_path, BACKLIGHT_DIR "/%s/brightness", e->d_name);
		break;
	}
	if (d)
		closedir(d);
}

static void change_brightness(int delta)
{
	int v = read_int(bl_path, bl_max) + delta;
	FILE *f;

	if (v < 1)
		v = 1;                 /* never fully dark: 0 is reserved for sleep */
	if (v > bl_max)
		v = bl_max;
	set_brightness(v);
	f = fopen(BRIGHT_PREF, "w");
	if (f) {
		fprintf(f, "%d\n", v);
		fclose(f);
	}
}

/* ---- battery charger -------------------------------------------------
 *
 * The i.MX28 charger lives in the POWER block and has no Linux driver; at
 * boot it is powered down (HW_POWER_CHARGE = 0x00010000). Windows CE leaves
 * it at 0x00000408 while on USB: 100 mA, stop threshold 50 mA, 4.2 V
 * (docs/hw_power-*.txt). We charge at 250 mA (2.5x faster; measured fine
 * 2026-11-12): the 4.2 V rail brown-outs that once made 300 mA look unsafe
 * turned out to come from USB power drops, and charge_path_restart() now
 * recovers from them. The 4.2 V
 * limit is enforced by the hardware; the hardware does not end the charge,
 * so we do: off at CHARGE_STOP_MV (read under charge, roughly 90 %), back on
 * below CHARGE_RESUME_MV. With CHARGE_FULL_FILE present (deck-charge full) it
 * stays on while powered, as Windows CE does, and the hardware's 4.2 V limit
 * ends the charge at ~100 %. Whether current really flows comes from HW_POWER_STS
 * (CHRGSTS), not from our own setting.
 *
 * The charger is fed through the 5V->4P2 charge path (HW_POWER_5VCTRL). The
 * stock loader powers it up only when USB is present at power-on; after
 * booting on battery it stays down (PWD_CHARGE_4P2 set, current limit 0) and
 * the charger delivers nothing. charge_path_restart() then does what the loader
 * would: current limit ramped up gently, path powered, ILIMIT_EQ_ZERO off.
 * Only 5VCTRL is touched; the DC-DC (CPU supply) input is left alone.
 * Measured 2026-11-09: +45 mV in 20 s at 100 mA after such a boot.
 *
 * But then the whole system still runs from the battery (the loader also
 * feeds the DC-DC from 4P2, DCDC4P2.ENABLE_DCDC; switching that at run time
 * killed the device), and 100 mA in barely matched what it draws: the
 * battery went flat while plugged in (2026-11-10). At 250 mA it does charge,
 * only slower, so without ENABLE_DCDC the status file says "slow" while
 * current flows and asks for a reboot with the cable in (the full setup) only
 * when none does.
 *
 * The loader's full setup (DCDC4P2=0x10C00000, 5VCTRL=0x04027113) differs
 * from Windows CE's while charging (DCDC4P2=0x00C01000: DC-DC input source
 * always 4P2, 4P2 brown-out level 0x10; 5VCTRL ENABLE_LINREG_ILIMIT). With
 * the loader's, a flat battery (3.4 V) got no charge current (4P2 brown-out,
 * 2026-11-11), while Windows CE charges it, so we switch to Windows CE's
 * values (switching at run time, both ways, tested 2026-11-11 at 3.7 V).
 */
#define LRADC_DIR        "/sys/bus/iio/devices/iio:device0"
#define LRADC_BATT       7
#define LRADC_VDD5V      15
#define POWER_BASE       0x80044000
#define HW_POWER_5VCTRL  0x10                /* +4 set, +8 clear */
#define V5_PWD_CHARGE_4P2 (3u << 20)
#define V5_ILIMIT_SHIFT   12
#define V5_ILIMIT_MASK    (0x3fu << V5_ILIMIT_SHIFT)
#define V5_ILIMIT_EQ_ZERO (1u << 2)
#define HW_POWER_CHARGE  0x30                /* +4 set, +8 clear */
#define CHARGE_ENABLE_LOAD (1u << 22)
#define CHARGE_STOP_50MA 0x00000400          /* STOP_ILIMIT: 50 mA */
#define CHARGE_250MA     0x14                /* BATTCHRG_I: 0x10 200 mA + 0x04 50 mA */
#define HW_POWER_DCDC4P2 0x80
#define DCDC4P2_ENABLE_DCDC (1u << 23)       /* system runs from 5 V via 4P2 */
#define DCDC4P2_LOADER   0x10C00000          /* the stock loader's full setup */
#define DCDC4P2_WINCE    0x00C01000          /* Windows CE's, while charging */
#define V5_ENABLE_LINREG_ILIMIT (1u << 6)
#define HW_POWER_STS     0xc0
#define STS_CHRGSTS      (1u << 11)          /* charger is delivering current */
#define STS_DCDC_4P2_BO  (1u << 10)          /* 4.2 V rail browned out */
#define CHARGE_LOG       "/data/.deck/charge.log"
#define CHARGE_PWD       (1u << 16)          /* PWD_BATTCHRG */
#define CHARGE_STOP_MV   4170                /* under 250 mA: ~4.09 V at rest */
#define CHARGE_RESUME_MV 4000
#define CHARGE_PERIOD_S  5
#define CHARGE_FULL_FILE "/data/.deck/charge-full"  /* present: no 90 % stop */
/*
 * The battery's voltage moves with its current (internal resistance roughly
 * 0.3-0.5 ohm), so the state-of-charge estimate corrects for it: charging at
 * 250 mA raises it ~140 mV, the system running from the battery (LCD, CPU)
 * lowers it ~100 mV. Without the second, the shown value dropped 15 points
 * on unplugging. The rise, from charger on/off steps a minute apart in
 * battery.log (2026-12): +140..146 mV at 3.7-3.9 V, +114..127 mV near full
 * (the charge current tapers), and charging -> battery -245 mV (140 + 100).
 * 80 mV, used before, left a ~10 point jump on plugging in.
 */
#define RISE_CHARGE_MV   140
/*
 * Started on battery (weak, see charge_tick) the charger's 250 mA goes into
 * the battery node next to the system's load, and lifts it more: switching
 * the charger off and on moved 3944 <-> 4058 mV (2026-11-21).
 */
#define RISE_CHARGE_WEAK_MV 115
#define SAG_LOAD_MV      100
#define BATTERY_LOG      "/data/.deck/battery.log"  /* "<epoch> <mV> <pct> <state>" per minute */
#define BATTERY_LOG_MAX  65536               /* then -> .old: the two hold > 1 day */
#define BATTERY_FILE     "/tmp/deck-battery"   /* "<percent> CHG|USB|BAT", for deck */

static volatile uint32_t *power_regs;

static int lradc_mv(int ch)
{
	char path[96];
	double raw = -1, scale = -1;
	FILE *f;

	snprintf(path, sizeof path, LRADC_DIR "/in_voltage%d_raw", ch);
	if ((f = fopen(path, "r"))) {
		if (fscanf(f, "%lf", &raw) != 1)
			raw = -1;
		fclose(f);
	}
	snprintf(path, sizeof path, LRADC_DIR "/in_voltage%d_scale", ch);
	if ((f = fopen(path, "r"))) {
		if (fscanf(f, "%lf", &scale) != 1)
			scale = -1;
		fclose(f);
	}
	return raw >= 0 && scale > 0 ? (int)(raw * scale) : -1;
}

static int cmp_int(const void *a, const void *b)
{
	return *(const int *)a - *(const int *)b;
}

/* Median of 5 quick readings: one sample can sag under a CPU/LCD burst. */
static int battery_mv(void)
{
	int v[5], i;

	for (i = 0; i < 5; i++) {
		v[i] = lradc_mv(LRADC_BATT);
		usleep(20000);
	}
	qsort(v, 5, sizeof v[0], cmp_int);
	return v[2];
}

/*
 * Rough state of charge of a 1-cell Li-ion from its resting voltage (no fuel
 * gauge on this board).
 */
static int battery_percent(int mv)
{
	static const int curve[][2] = {    /* mV, % */
		{ 3300, 0 }, { 3500, 5 }, { 3600, 14 }, { 3700, 30 }, { 3800, 48 },
		{ 3900, 63 }, { 4000, 78 }, { 4100, 90 }, { 4200, 100 },
	};
	int i, n = sizeof curve / sizeof curve[0];

	if (mv <= curve[0][0])
		return 0;
	for (i = 1; i < n; i++)
		if (mv < curve[i][0])
			return curve[i - 1][1] + (mv - curve[i - 1][0]) *
				(curve[i][1] - curve[i - 1][1]) / (curve[i][0] - curve[i - 1][0]);
	return 100;
}

/*
 * Publish a steady percentage for the status bar. Readings are averaged
 * (time constant ~20 s) and, on battery or while charging, the shown value
 * only moves in the expected direction (down, up), so
 * load changes from redraws don't make it jitter. A change of power state
 * restarts the average, since the voltage steps then.
 */
static int battery_reset = 1;           /* set after resume, too */

/*
 * mv: measured, corr: correction to the resting voltage (see SAG_LOAD_MV).
 * state: 0 BAT, 1 USB, 2 CHG. weak: powered but the system runs from the
 * battery (see charge_tick): the shown value may then go down while
 * charging. hint: a word for deck's warning row ("reboot", "lowusb:<mV>"), or
 * for Battery health only ("slow": charging, but the system runs from the
 * battery).
 * Returns the shown percentage.
 */
/* Start a program detached (double fork: nothing left to reap), output discarded. */
static void run_detached(char *const argv[])
{
	if (fork() == 0) {
		if (fork() == 0) {
			int null = open("/dev/null", O_RDWR);

			dup2(null, 0);
			dup2(null, 1);
			dup2(null, 2);
			setsid();
			execvp(argv[0], argv);
		}
		_exit(0);
	}
	wait(NULL);
}

/* Run a program and wait for it, output discarded. */
static void run_wait(char *const argv[])
{
	pid_t pid = fork();

	if (pid == 0) {
		int null = open("/dev/null", O_RDWR);

		dup2(null, 0);
		dup2(null, 1);
		dup2(null, 2);
		execvp(argv[0], argv);
		_exit(127);
	}
	if (pid > 0)
		waitpid(pid, NULL, 0);
}

/*
 * Wi-Fi: `deck-wifi up` when a dongle's wlan0 appears (it then joins a known
 * network by itself), `deck-wifi down` when it goes away. Compared by
 * interface index, so a replug or driver reload between two checks (a new
 * wlan0) still restarts it: udhcpc stays bound to the old one otherwise
 * (2026-11-16).
 */
static void wifi_tick(void)
{
	static int last;                        /* ifindex of wlan0, 0: none */
	int now = read_int("/sys/class/net/wlan0/ifindex", 0);

	if (now != last) {
		char *down[] = { "deck-wifi", "down", NULL };
		char *up[] = { "deck-wifi", "up", NULL };

		if (last)
			run_detached(down);
		if (now) {
			if (last)
				sleep(1);               /* let down finish */
			run_detached(up);
		}
		last = now;
	}
}

/*
 * Low battery: beep twice when the charge (on battery) first drops to 15 %,
 * and again at 5 %; plugging in re-arms both.
 */
static void low_battery_beep(int pct, int on_battery)
{
	static int warned = 100;                /* lowest threshold beeped since plug-in */
	static const int at[] = { 15, 5 };
	char *beep2[] = { "sh", "-c", "deck-voice beep; sleep 0.2; deck-voice beep", NULL };
	unsigned i;

	if (!on_battery) {
		warned = 100;
		return;
	}
	for (i = 0; i < sizeof at / sizeof at[0]; i++)
		if (pct <= at[i] && warned > at[i]) {
			warned = at[i];
			run_detached(beep2);
		}
}

static int battery_publish(int mv, int corr, int state, int weak, const char *hint)
{
	static const char *const names[] = { "BAT", "USB", "CHG" };
	static double avg;
	static int last_state = -1, shown;
	char tmp[] = BATTERY_FILE ".new";
	int pct;
	FILE *f;

	if (mv <= 0)
		return -1;
	mv += corr;
	if (battery_reset || state != last_state) {
		avg = mv;
		pct = battery_percent(mv);
	} else {
		avg += (mv - avg) * 0.25;
		pct = battery_percent((int)avg);
		if (state == 2 ? pct < shown && !weak : state == 0 && pct > shown)
			pct = shown;            /* USB without charging: no direction */
	}
	battery_reset = 0;
	last_state = state;
	shown = pct;
	if ((f = fopen(tmp, "w"))) {
		fprintf(f, "%d %s%s%s\n", pct, names[state], *hint ? " " : "", hint);
		if (fclose(f) == 0)
			rename(tmp, BATTERY_FILE);
	}
	return pct;
}

/* One line a minute for Settings > Battery health (deck-battery). */
static void battery_log(int mv, int pct, int state)
{
	static const char *const names[] = { "BAT", "USB", "CHG" };
	struct stat st;
	FILE *f;

	if (pct < 0)
		return;
	if (stat(BATTERY_LOG, &st) == 0 && st.st_size > BATTERY_LOG_MAX)
		rename(BATTERY_LOG, BATTERY_LOG ".old");
	if ((f = fopen(BATTERY_LOG, "a"))) {
		fprintf(f, "%ld %d %d %s\n", (long)time(NULL), mv, pct, names[state]);
		fclose(f);
	}
}

static void charge_log(const char *fmt, int batt, uint32_t reg)
{
	FILE *f = fopen(CHARGE_LOG, "a");
	time_t now = time(NULL);

	if (f) {
		fprintf(f, "%s ", strtok(ctime(&now), "\n"));
		fprintf(f, fmt, batt, reg);
		fputc('\n', f);
		fclose(f);
	}
}

static int charge_path_down(void)
{
	uint32_t v5 = power_regs[HW_POWER_5VCTRL / 4];

	return (v5 & V5_PWD_CHARGE_4P2) || !(v5 & V5_ILIMIT_MASK);
}

/*
 * (Re)start the 5V->4P2 charge path: charger off, path down, then powered
 * up with the current limit ramped gently, as the loader does. Used when the
 * path is down (booted on battery) and when 4P2 browned out while plugged
 * in: a USB power drop (unplug, role switch) leaves 4P2 in brown-out and the
 * charger dead until the path is restarted (tested by hand 2026-11-11: no
 * charge current before, +65 mV step after, also with Windows CE's setup).
 * The system runs from the battery meanwhile. Logs 5VCTRL before and STS
 * after (bit 10 set: still in brown-out).
 */
static void charge_path_restart(int batt, const char *what)
{
	volatile uint32_t *v5 = &power_regs[HW_POWER_5VCTRL / 4];
	uint32_t i;

	power_regs[HW_POWER_CHARGE / 4] = CHARGE_PWD;   /* charger off ... */
	power_regs[HW_POWER_CHARGE / 4 + 1] = CHARGE_ENABLE_LOAD;
	v5[1] = V5_PWD_CHARGE_4P2;              /* ... path down ... */
	v5[2] = V5_ILIMIT_MASK;
	sleep(1);
	v5[2] = V5_PWD_CHARGE_4P2;              /* ... powered again ... */
	for (i = 1; i <= 0x3f; i++) {           /* ... ramp, no inrush */
		*v5 = (*v5 & ~V5_ILIMIT_MASK) | i << V5_ILIMIT_SHIFT;
		usleep(1000);
	}
	v5[2] = V5_ILIMIT_EQ_ZERO;
	power_regs[HW_POWER_CHARGE / 4 + 2] = CHARGE_ENABLE_LOAD;
	usleep(200000);
	charge_log(what, batt, power_regs[HW_POWER_STS / 4]);
}

/* True if the system is fed from 5 V (the loader's full setup). */
static int dcdc_from_usb(void)
{
	return power_regs && (power_regs[HW_POWER_DCDC4P2 / 4] & DCDC4P2_ENABLE_DCDC);
}

/* The loader's full setup -> Windows CE's (see the comment above). */
static void charge_setup_wince(int batt)
{
	volatile uint32_t *d4 = &power_regs[HW_POWER_DCDC4P2 / 4];

	if (*d4 != DCDC4P2_LOADER)
		return;
	*d4 = DCDC4P2_WINCE;                    /* no set/clear aliases here */
	power_regs[HW_POWER_5VCTRL / 4 + 1] = V5_ENABLE_LINREG_ILIMIT;
	charge_log("4.2V rail set up as Windows CE does: batt=%d mV DCDC4P2 was 0x%08X",
		   batt, DCDC4P2_LOADER);
}

static void charger_set(int on)
{
	if (power_regs)
		power_regs[HW_POWER_CHARGE / 4] = on ? CHARGE_STOP_50MA | CHARGE_250MA : CHARGE_PWD;
}


static int map_power(void)
{
	int fd = open("/dev/mem", O_RDWR | O_SYNC);
	void *p;

	if (fd < 0)
		return -1;
	p = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, POWER_BASE);
	close(fd);
	if (p == MAP_FAILED) {
		fprintf(stderr, "deckd: charger: %s\n", strerror(errno));
		return -1;
	}
	power_regs = p;
	return 0;
}

static void charger_init(void)
{
	if (map_power() != 0)
		return;
	/*
	 * Snapshot of the POWER block as the bootloader (or Windows CE, when
	 * Linux is launched from its apps menu) left it, before we change it.
	 */
	FILE *f = fopen("/tmp/hw_power-boot.txt", "w");
	if (f) {
		for (unsigned o = 0; o <= 0x170; o += 0x10)
			fprintf(f, "0x%08x 0x%08X\n", POWER_BASE + o, power_regs[o / 4]);
		fclose(f);
	}
	charger_set(0);                         /* known state; charge_tick decides */
}

/*
 * True if the Brain itself drives 5 V onto the USB port (host/OTG role,
 * regulator "usb0_vbus"). VDD5V then reads ~5 V although it comes from our
 * own battery, and charging from it would just drain the battery in a loop.
 * Unknown counts as "sourcing", so that we never charge from ourselves.
 */
static int sourcing_vbus(void)
{
	DIR *d = opendir("/sys/class/regulator");
	struct dirent *e;
	char path[128], s[32];
	int sourcing = 0, found = 0;
	FILE *f;

	while (d && (e = readdir(d))) {
		if (e->d_name[0] == '.')
			continue;
		snprintf(path, sizeof path, "/sys/class/regulator/%s/name", e->d_name);
		if (!(f = fopen(path, "r")))
			continue;
		found = fgets(s, sizeof s, f) && strcmp(s, "usb0_vbus\n") == 0;
		fclose(f);
		if (!found)
			continue;
		snprintf(path, sizeof path, "/sys/class/regulator/%s/state", e->d_name);
		sourcing = 1;
		if ((f = fopen(path, "r"))) {
			if (fgets(s, sizeof s, f) && strcmp(s, "disabled\n") == 0)
				sourcing = 0;
			fclose(f);
		}
		break;
	}
	if (d)
		closedir(d);
	return sourcing;
}

/* Monotonic second of the last battery.log line; -60 logs on the next tick. */
static double battery_logged = -60;

static void charge_tick(void)
{
	int vbus = lradc_mv(LRADC_VDD5V), batt = battery_mv();
	int on = power_regs && !(power_regs[HW_POWER_CHARGE / 4] & CHARGE_PWD);
	int full = access(CHARGE_FULL_FILE, F_OK) == 0;
	int powered = vbus >= 4000 && !sourcing_vbus(), flowing, weak, sagging;
	static double last_restart = -60;
	int state, pct, on_battery, low_usb;
	char hint[24] = "";
	struct timespec ts;
	uint32_t sts;

	if (!powered || batt <= 0)
		on = 0;                         /* no external power, or can't tell */
	else if (on && batt >= CHARGE_STOP_MV && !full)
		on = 0;
	else if (!on && (batt < CHARGE_RESUME_MV || full))
		on = 1;
	if (!power_regs)
		on = 0;
	if (on && dcdc_from_usb())
		charge_setup_wince(batt);
	clock_gettime(CLOCK_MONOTONIC, &ts);
	/*
	 * Charge path down or 4.2 V rail browned out: until the restart below
	 * takes, the system runs from the battery, so its reading is loaded (seen
	 * 2026-12-12 at boot: 3690 mV showed 27 % for a moment, between 47 and 43).
	 */
	sagging = on && (charge_path_down() ||
			 (power_regs[HW_POWER_STS / 4] & STS_DCDC_4P2_BO));
	if (on && charge_path_down()) {
		charge_path_restart(batt, "charge path powered up: batt=%d mV sts=0x%08X");
	} else if (on && (power_regs[HW_POWER_STS / 4] & STS_DCDC_4P2_BO) &&
		   ts.tv_sec - last_restart >= 60) {   /* at most once a minute */
		last_restart = ts.tv_sec;
		charge_path_restart(batt, "4.2V rail brown-out, charge path restarted: batt=%d mV sts=0x%08X");
	}
	charger_set(on);
	sts = power_regs ? power_regs[HW_POWER_STS / 4] : 0;
	/*
	 * A 4.2 V rail still browned out after the restart above: USB sags too
	 * far under the Brain's load (no headroom), so the charger delivers
	 * nothing, whatever CHRGSTS says. Seen 2026-11-12 through a USB-C hub:
	 * 4.4 V under load (5.0 V unloaded); a direct port gave 4.57 V and charged.
	 */
	low_usb = on && (sts & STS_DCDC_4P2_BO);
	flowing = on && (sts & STS_CHRGSTS) && !low_usb;
	weak = powered && !dcdc_from_usb();
	on_battery = !powered || weak || sagging || low_usb; /* load on the battery */
	state = flowing ? 2 : powered ? 1 : 0;
	if (low_usb)
		snprintf(hint, sizeof hint, "lowusb:%d", vbus);
	else if (weak)
		snprintf(hint, sizeof hint, "%s", flowing ? "slow" : on ? "reboot" : "");
	pct = battery_publish(batt, (on_battery ? SAG_LOAD_MV : 0) -
			      (flowing ? weak ? RISE_CHARGE_WEAK_MV : RISE_CHARGE_MV : 0),
			      state, weak, hint);
	low_battery_beep(pct, !powered);
	if (ts.tv_sec - battery_logged >= 60) {
		battery_logged = ts.tv_sec;
		battery_log(batt, pct, state);
	}
}

/* Shutdown/poweroff: nobody watches the cutoff once we are gone. */
static void on_term(int sig)
{
	(void)sig;
	charger_set(0);
	_exit(0);
}

static double now_s(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

/*
 * Blocks until resume. deckd switches the backlight off; the kernel puts the
 * panel to sleep itself (kernel/patches/0003).
 */
/*
 * Pending timers and alarms (deck-alarm: a file each in ALARMS_DIR). The RTC
 * can't wake the Brain, so with one pending, "sleep" only turns the
 * backlight off (dim_saved) and any key or opening the lid turns it back on.
 */
#define ALARMS_DIR "/tmp/deck-alarms"
static int dim_saved;                   /* brightness to restore, 0: not dimmed */

static int alarms_pending(void)
{
	DIR *d = opendir(ALARMS_DIR);
	struct dirent *e;
	int found = 0;

	while (d && !found && (e = readdir(d)))
		found = e->d_name[0] != '.';
	if (d)
		closedir(d);
	return found;
}

static void undim(void)
{
	if (dim_saved) {
		set_brightness(dim_saved);
		dim_saved = 0;
	}
}

static void suspend(void)
{
	int saved = read_int(bl_path, bl_max);

	if (alarms_pending()) {
		if (!dim_saved)
			dim_saved = saved > 0 ? saved : bl_max;
		set_brightness(0);
		return;
	}
	set_brightness(0);
	sync();
	if (write_str("/sys/power/state", "mem") != 0)
		fprintf(stderr, "deckd: suspend failed: %s\n", strerror(errno));
	set_brightness(saved > 0 ? saved : bl_max);
}

/*
 * After a resume the USB link in Computer mode can stay dead: UDC state
 * "suspended" or "powered", no device on the computer, until a replug. Once,
 * some seconds after resume (the host needs a moment to resume the bus), and
 * only in one of those states, reset it as Remote does (S30usbgadget relink,
 * which does nothing outside Computer mode). No cable ("not attached") or a
 * working link ("configured") leaves it alone.
 */
#define UDC_STATE    "/sys/class/udc/ci_hdrc.0/state"
#define USB_SETTLE_S 8
static double usb_check_at;             /* 0: nothing to check */

static void usb_link_tick(double now)
{
	char *relink[] = { "sh", "-c", "logger -t deckd \"USB link $(cat " UDC_STATE
			   ") after resume: relink\"; /etc/init.d/S30usbgadget relink", NULL };
	char st[32] = "";
	FILE *f;

	if (!usb_check_at || now < usb_check_at)
		return;
	usb_check_at = 0;
	if ((f = fopen(UDC_STATE, "r"))) {
		if (!fgets(st, sizeof st, f))
			st[0] = 0;
		fclose(f);
	}
	if (strcmp(st, "suspended\n") == 0 || strcmp(st, "powered\n") == 0)
		run_detached(relink);
}

/* Suspend (power key or lid), then reset what may have changed meanwhile. */
static void sleep_now(double *next_charge)
{
	battery_logged = -60;                   /* a line just before and after */
	charge_tick();                          /* the sleep, to measure it */
	suspend();
	*next_charge = 0;                       /* USB may have changed */
	battery_reset = 1;                      /* voltage relaxed meanwhile */
	battery_logged = -60;
	usb_check_at = now_s() + USB_SETTLE_S;
}

/* True if KEY_POWER is currently held on this device. */
static int power_held(int fd)
{
	unsigned char keys[KEY_MAX / 8 + 1] = { 0 };

	if (ioctl(fd, EVIOCGKEY(sizeof keys), keys) < 0)
		return 0;
	return (keys[KEY_POWER / 8] >> (KEY_POWER % 8)) & 1;
}

/*
 * Headphone jack (SW_HEADPHONE_INSERT from gpio-keys): the state goes to
 * JACK_FILE, and deck-sound re-applies the output ("Auto" follows the jack).
 */
#define JACK_FILE "/tmp/deck-jack"           /* "1": a plug is in the jack */

static void jack_changed(int in)
{
	FILE *f = fopen(JACK_FILE ".new", "w");

	if (f) {
		fprintf(f, "%d\n", in);
		fclose(f);
		rename(JACK_FILE ".new", JACK_FILE);
	}
	char *apply[] = { "deck-sound", "apply", NULL };

	run_detached(apply);
}

/*
 * The console bell as a beep: a uinput device that can "make sound"
 * (EV_SND), so the VT keyboard handler sends it the bell that Rogue,
 * NetHack and the shell ring (\a), and we play deck-voice's beep instead
 * of the PC speaker the Brain doesn't have.
 */
static int bell_open(void)
{
	struct uinput_setup us = { .id = { .bustype = BUS_VIRTUAL } };
	int fd = open("/dev/uinput", O_RDWR | O_NONBLOCK);

	if (fd < 0)
		return -1;
	strcpy(us.name, "deck-bell");
	if (ioctl(fd, UI_SET_EVBIT, EV_SND) < 0 ||
	    ioctl(fd, UI_SET_SNDBIT, SND_BELL) < 0 ||
	    ioctl(fd, UI_SET_SNDBIT, SND_TONE) < 0 ||
	    ioctl(fd, UI_DEV_SETUP, &us) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
		close(fd);
		return -1;
	}
	return fd;
}

/*
 * The volume keys (︽ / ︾, printed with volume marks; see the device tree's
 * keymap): one volume step through deck-sound (saved, like Settings > Sound), then a beep at the
 * new level as feedback. deck-sound runs to completion first, so quick
 * repeated presses don't race on its settings file.
 */
static void change_volume(int up)
{
	char *step[] = { "deck-sound", "vol", up ? "+" : "-", NULL };
	char *beep[] = { "deck-voice", "beep", NULL };

	run_wait(step);
	run_detached(beep);
}

static void bell_event(const struct input_event *ev)
{
	static double last;
	char *beep[] = { "deck-voice", "beep", NULL };

	/* A tone starts (value: pitch, or 1 for the bell); at most 3 a second. */
	if (ev->type != EV_SND || ev->value == 0 || now_s() - last < 0.3)
		return;
	last = now_s();
	run_detached(beep);
}

/* The jack's state at startup, from whichever device reports the switch. */
static void jack_initial(struct pollfd *fds, int n)
{
	unsigned char bits[SW_MAX / 8 + 1], sw[SW_MAX / 8 + 1];
	int i;

	for (i = 0; i < n; i++) {
		memset(bits, 0, sizeof bits);
		if (ioctl(fds[i].fd, EVIOCGBIT(EV_SW, sizeof bits), bits) < 0 ||
		    !(bits[SW_HEADPHONE_INSERT / 8] >> (SW_HEADPHONE_INSERT % 8) & 1))
			continue;
		memset(sw, 0, sizeof sw);
		if (ioctl(fds[i].fd, EVIOCGSW(sizeof sw), sw) >= 0)
			jack_changed(sw[SW_HEADPHONE_INSERT / 8] >> (SW_HEADPHONE_INSERT % 8) & 1);
		return;
	}
}

static int open_devices(struct pollfd *fds)
{
	DIR *d = opendir("/dev/input");
	struct dirent *e;
	char p[64];
	int n = 0;

	while (d && n < MAX_DEVS && (e = readdir(d))) {
		if (strncmp(e->d_name, "event", 5) != 0)
			continue;
		snprintf(p, sizeof p, "/dev/input/%s", e->d_name);
		fds[n].fd = open(p, O_RDONLY | O_NONBLOCK);
		if (fds[n].fd >= 0)
			fds[n++].events = POLLIN;
	}
	if (d)
		closedir(d);
	return n;
}

int main(void)
{
	struct pollfd fds[MAX_DEVS];
	struct input_event ev;
	int n, i, b, power_blocked = 0, power_armed = 0, bell = -1;
	double swallow_until = 0, next_charge = 0;

	charger_init();
	signal(SIGTERM, on_term);
	find_backlight();
	if (!bl_path[0]) {
		fprintf(stderr, "deckd: no backlight found\n");
		return 1;
	}
	b = read_int(BRIGHT_PREF, -1);
	if (b >= 1 && b <= bl_max)
		set_brightness(b);

	n = open_devices(fds);
	if (n == 0) {
		fprintf(stderr, "deckd: no input devices\n");
		return 1;
	}
	jack_initial(fds, n);
	/* Last in the poll set: our own uinput bell device (not an evdev node). */
	if (n < MAX_DEVS && (fds[n].fd = bell_open()) >= 0) {
		fds[n].events = POLLIN;
		bell = n++;
	}
	/* A power key already held at startup is not a request to sleep. */
	for (i = 0; i < n; i++)
		if (power_held(fds[i].fd))
			power_blocked = 1;

	for (;;) {
		if (now_s() >= next_charge) {
			charge_tick();
			wifi_tick();
			usb_link_tick(now_s());
			next_charge = now_s() + CHARGE_PERIOD_S;
		}
		if (poll(fds, n, (int)((next_charge - now_s()) * 1000) + 1) < 0) {
			if (errno == EINTR)
				continue;
			return 1;
		}
		for (i = 0; i < n; i++) {
			if (!(fds[i].revents & POLLIN))
				continue;
			while (read(fds[i].fd, &ev, sizeof ev) == sizeof ev) {
				if (i == bell) {
					bell_event(&ev);
					continue;
				}
				/* Dimmed instead of asleep (an alarm is pending): wake up. */
				if (dim_saved && ((ev.type == EV_KEY && ev.value == 1) ||
				    (ev.type == EV_SW && ev.code == SW_LID && ev.value == 0))) {
					undim();
					if (ev.code == KEY_POWER)
						swallow_until = now_s() + 2.0;
					continue;
				}
				/*
				 * Lid closed: sleep. Opening it wakes us (any edge of the
				 * lid GPIO is a wakeup); its "opened" event is ignored.
				 */
				if (ev.type == EV_SW && ev.code == SW_HEADPHONE_INSERT) {
					jack_changed(ev.value);
					continue;
				}
				if (ev.type == EV_SW && ev.code == SW_LID) {
					if (ev.value == 1) {
						sleep_now(&next_charge);
						swallow_until = now_s() + 2.0;
					}
					continue;
				}
				if (ev.type != EV_KEY)
					continue;
				/*
				 * Power: sleep on the *release* of a press, so the key is
				 * up while suspended and the next press wakes us. The
				 * press/release that woke us is swallowed (until its
				 * release, or 2 s if it ended before we were running).
				 */
				if (ev.code == KEY_POWER) {
					if (now_s() < swallow_until) {
						if (ev.value == 0)
							swallow_until = 0;
					} else if (ev.value == 1) {
						power_armed = !power_blocked;
					} else if (ev.value == 0) {
						if (power_armed) {
							power_armed = 0;
							sleep_now(&next_charge);
							swallow_until = now_s() + 2.0;
						}
						power_blocked = 0;
					}
					continue;
				}
				if (ev.value != 1)
					continue;          /* brightness, volume: presses only */
				if (ev.code == KEY_BRIGHTNESSDOWN) {
					change_brightness(-1);
				} else if (ev.code == KEY_BRIGHTNESSUP) {
					change_brightness(+1);
				} else if (ev.code == KEY_VOLUMEUP) {
					change_volume(1);
				} else if (ev.code == KEY_VOLUMEDOWN) {
					change_volume(0);
				}
			}
		}
	}
}

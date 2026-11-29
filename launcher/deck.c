/*
 * deck: keyboard-driven home screen for brain-deck.
 *
 * Runs on tty1 (from inittab) and draws with ANSI escapes; the kernel's
 * framebuffer console renders the text in the font chosen under "Text
 * font" and "Text size". Brain keys: arrows move, Enter/Right open, Back/Home/Left
 * return.
 */
#define _GNU_SOURCE                     /* strcasestr */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define DATA_DIR   "/data"
#define NOTES_DIR  DATA_DIR "/notes"
#define VOICE_DIR  DATA_DIR "/voice"         /* voice notes, WAV (deck-voice) */
#define SIZE_PREF  DATA_DIR "/.deck/font-size" /* text size: 0..NSIZES-1 */
#define OLD_SIZE_PREF DATA_DIR "/.deck/font"  /* before: 0..2, 8x16/12x24/16x32 */
#define FACE_PREF  DATA_DIR "/.deck/font-face" /* font: 0..NFACES-1 */
#define THEME_PREF DATA_DIR "/.deck/theme"
#define LIGHT_PREF DATA_DIR "/.deck/background" /* 0 dark, 1 light */
#define TZ_FILE    DATA_DIR "/.deck/TZ"     /* written by `make settime` */
#define STATUS_POLL_MS 5000                 /* deckd updates the battery every 5 s */
#define ALARM_MSG_FILE "/tmp/deck-message"   /* a ringing timer/alarm (deck-alarm) */
#define BATTERY_FILE "/tmp/deck-battery"     /* "<percent> CHG|USB|BAT [hint]", from deckd */
#define FONT_DIR   "/usr/share/consolefonts/"
#define MAX_NOTES  256

/*
 * Text sizes: cells about 16, 20, 24 and 32 pixels tall (8x16, 10x20, 12x24,
 * 16x32, or the font's nearest, e.g. ttyp0's 9x18). All are hand-drawn
 * bitmap fonts: the console shows each pixel on or off, so outline fonts
 * looked jagged. Spleen has no size near 10x20 (NULL: it is skipped).
 * Built by the spleen-font, terminus-font and bitmap-fonts packages.
 */
static const char *const sizes[] = { "Very small", "Small", "Medium", "Large" };
#define NSIZES (int)(sizeof sizes / sizeof sizes[0])
static const struct { const char *label, *file[NSIZES]; } faces[] = {
	{ "Spleen", { "spleen-8x16.psfu", NULL, "spleen-12x24.psfu", "spleen-16x32.psfu" } },
	{ "Terminus", { "ter-v16n.psf", "ter-v20n.psf", "ter-v24n.psf", "ter-v32n.psf" } },
	{ "Terminus Bold", { "ter-v16b.psf", "ter-v20b.psf", "ter-v24b.psf", "ter-v32b.psf" } },
	{ "Tamzen", { "tamzen-8x16.psf", "tamzen-10x20.psf", "tamzen-12x24.psf", "tamzen-16x32.psf" } },
	{ "Tamzen Bold", { "tamzenb-8x16.psf", "tamzenb-10x20.psf", "tamzenb-12x24.psf",
			   "tamzenb-16x32.psf" } },
	{ "UW ttyp0", { "ttyp0-8x16.psf", "ttyp0-9x18.psf", "ttyp0-11x22.psf", "ttyp0-14x30.psf" } },
	{ "UW ttyp0 Bold", { "ttyp0b-8x16.psf", "ttyp0b-9x18.psf", "ttyp0b-11x22.psf",
			     "ttyp0b-14x30.psf" } },
	{ "Leggie", { "leggie-9x16.psf", "leggie-9x18.psf", "leggie-12x24.psf", "leggie-18x32.psf" } },
	{ "IBM VGA", { "ibm-9x16.psf", "ibm-12x20.psf", "ibm-12x24.psf", "ibm-16x32.psf" } },
};
#define NFACES (int)(sizeof faces / sizeof faces[0])

static int font = 1;            /* size in use: Small by default */
static int size_pref = 1;       /* size chosen; font differs when the face lacks it */
static int face = 5;            /* UW ttyp0 by default */
static struct termios saved_tty;
static char status[128];        /* one-shot message for the footer */
static int full_redraw = 1;     /* screen may not match what draw() last showed */
static const char *const *menu_hints;   /* footer of a menu with letter keys */
static int menu_nhints;
static int list_first;          /* index of the top visible item (for taps) */
static void touch_flush(void);

enum key { K_NONE, K_UP, K_DOWN, K_OPEN, K_BACK, K_TAP, K_OTHER };
static int key_char;                    /* the character of the last K_OTHER */

/* ---- terminal ------------------------------------------------------- */

/*
 * Console color themes: each redefines the 16 VT colors, so the menu, shell,
 * tmux, mc, nano and games all follow it. Index 0 is the background, 7 the
 * normal text, 8 dim text and 3 ("yellow") the accent: deck's title bar,
 * tmux's status bar, the prompt and the games' text use it. Re-sent after
 * each child program, which may have reset the console (e.g. `reset`).
 *
 * Each theme has a dark and a light background (Settings > Background; light
 * hides reflections on the glossy screen). The light palettes keep the
 * roles: 0 is still the background and 7/15 the text, now dark, and the
 * colors are darkened to read on it. Programs that draw "black on yellow"
 * (title bars) get light text on a dark accent there.
 */
static const struct { const char *label, *color[2][16]; } themes[] = {
	{ "Amber", { {                          /* Gruvbox dark / light */
		"282828", "cc241d", "98971a", "d79921", "458588", "b16286", "689d6a", "ebdbb2",
		"928374", "fb4934", "b8bb26", "fabd2f", "83a598", "d3869b", "8ec07c", "fbf1c7" }, {
		"fbf1c7", "9d0006", "79740e", "9a6512", "076678", "8f3f71", "427b58", "3c3836",
		"7c6f64", "cc241d", "7d7a12", "b57614", "458588", "b16286", "4f7f55", "1d2021" } } },
	{ "Green phosphor", { {                 /* P1 green on black / ink on green paper */
		"050a05", "4f9f4f", "33cc55", "66ff88", "2f7f4f", "4f9f6f", "5fcf8f", "8cff9e",
		"2f5f3f", "7fdf7f", "55ee77", "b3ffc0", "3f9f6f", "70c890", "9fffbf", "d8ffe0" }, {
		"e6f2e2", "8a2b2b", "2d6a2d", "1f6e3a", "1f5a4a", "5a3f6a", "2a6a5a", "143322",
		"5f7f66", "a33a3a", "3d8a3d", "2c8a4c", "2f7a64", "74528a", "3a8a76", "08200f" } } },
	{ "Nord", { {                           /* Nord: Polar Night / Snow Storm */
		"2e3440", "bf616a", "a3be8c", "88c0d0", "81a1c1", "b48ead", "8fbcbb", "d8dee9",
		"4c566a", "bf616a", "a3be8c", "ebcb8b", "5e81ac", "b48ead", "8fbcbb", "eceff4" }, {
		"eceff4", "a3444d", "5f7d45", "3b6e8f", "4c6a92", "7f5a78", "3f7a78", "2e3440",
		"6b7385", "bf616a", "6f8f52", "4a86a8", "5e81ac", "936b8c", "4f8f8c", "1f232b" } } },
};
#define NTHEMES (int)(sizeof themes / sizeof themes[0])
static int theme;                       /* Amber by default */
static int light;                       /* dark background by default */

static void set_palette(void)
{
	int i;

	for (i = 0; i < 16; i++)
		printf("\033]P%X%s", i, themes[theme].color[light][i]);
	/* mc's default skin is white text on blue panels; on a light background
	 * use a skin that keeps the console's own background. */
	setenv("MC_SKIN", light ? "modarcon16-defbg" : "default", 1);
}

static void raw_mode(void)
{
	struct termios t = saved_tty;
	t.c_lflag &= ~(ICANON | ECHO);
	t.c_cc[VMIN] = 1;
	t.c_cc[VTIME] = 0;
	tcsetattr(0, TCSANOW, &t);
	set_palette();
	touch_flush();
	fputs("\033[?25l", stdout);           /* hide cursor */
	full_redraw = 1;                      /* a child program drew over us */
}

static void cooked_mode(void)
{
	tcsetattr(0, TCSANOW, &saved_tty);
	fputs("\033[0m\033[2J\033[H\033[?25h", stdout);
	fflush(stdout);
}

static int byte_ready(int ms)
{
	struct pollfd p = { .fd = 0, .events = POLLIN };
	return poll(&p, 1, ms) > 0;
}

/* ---- touch screen ------------------------------------------------------
 *
 * Taps on the LCD, mapped to character cells with tslib's calibration
 * (pointercal: x = (c0*X + c1*Y + c2) / c6, y = (c3*X + c4*Y + c5) / c6, in
 * pixels). Without a calibration (Tools > Touch calibration) taps are ignored.
 */
#define TOUCH_DEV  "/dev/input/touchscreen"   /* made by S05touchscreen */
#define POINTERCAL DATA_DIR "/.deck/pointercal"
#define LCD_W 854
#define LCD_H 480

static void term_size(int *rows, int *cols);
static int touch_fd = -1;
static int tap_row, tap_col;               /* 1-based cell of the last tap */

static void touch_open(void)
{
	touch_fd = open(TOUCH_DEV, O_RDONLY | O_NONBLOCK);
}

/* Drop queued touch events (made while a child program had the screen). */
static void touch_flush(void)
{
	struct input_event ev;

	while (touch_fd >= 0 && read(touch_fd, &ev, sizeof ev) == sizeof ev)
		;
}

/* Read touch events; on a release, set tap_row/tap_col and return 1. */
static int touch_tap(void)
{
	static int x = -1, y = -1;
	struct input_event ev;
	long long c[7];
	int rows, cols, released = 0, ok;
	FILE *f;

	while (read(touch_fd, &ev, sizeof ev) == sizeof ev) {
		if (ev.type == EV_ABS && ev.code == ABS_X)
			x = ev.value;
		else if (ev.type == EV_ABS && ev.code == ABS_Y)
			y = ev.value;
		else if (ev.type == EV_KEY && ev.code == BTN_TOUCH && ev.value == 0)
			released = 1;
	}
	if (!released || x < 0 || !(f = fopen(POINTERCAL, "r")))
		return 0;
	ok = fscanf(f, "%lld %lld %lld %lld %lld %lld %lld",
		    &c[0], &c[1], &c[2], &c[3], &c[4], &c[5], &c[6]) == 7 && c[6];
	fclose(f);
	if (!ok)
		return 0;
	term_size(&rows, &cols);
	tap_col = (int)((c[0] * x + c[1] * y + c[2]) / c[6]) * cols / LCD_W + 1;
	tap_row = (int)((c[3] * x + c[4] * y + c[5]) / c[6]) * rows / LCD_H + 1;
	return tap_row >= 1 && tap_row <= rows && tap_col >= 1 && tap_col <= cols;
}

/*
 * Wait for a key or a tap; returns K_NONE at each minute boundary (clock)
 * and at least every STATUS_POLL_MS (deckd's battery/USB/CHG state), so the
 * title bar can refresh; draw() repaints it only when its text changed.
 * K_TAP for a tap (see tap_row/tap_col).
 */
static enum key read_key_raw(void)
{
	unsigned char c;
	struct timespec ts;
	struct pollfd p[2] = { { .fd = 0, .events = POLLIN },
			       { .fd = touch_fd, .events = POLLIN } };

	for (;;) {
		long to_minute;

		clock_gettime(CLOCK_REALTIME, &ts);
		to_minute = (60 - ts.tv_sec % 60) * 1000 - ts.tv_nsec / 1000000 + 20;
		if (poll(p, touch_fd >= 0 ? 2 : 1,
			 to_minute < STATUS_POLL_MS ? to_minute : STATUS_POLL_MS) <= 0)
			return K_NONE;
		if (p[0].revents & POLLIN)
			break;
		if (touch_tap())
			return K_TAP;
	}
	if (read(0, &c, 1) != 1)
		return K_NONE;
	if (c == '\n' || c == '\r')
		return K_OPEN;
	if (c != 0x1b) {
		key_char = c;                   /* for screens with letter keys */
		return K_OTHER;
	}
	/* A lone ESC is the Back/Home key; otherwise an escape sequence. */
	if (!byte_ready(50) || read(0, &c, 1) != 1 || c != '[')
		return K_BACK;
	if (read(0, &c, 1) != 1)
		return K_OTHER;
	switch (c) {
	case 'A': return K_UP;
	case 'B': return K_DOWN;
	case 'C': return K_OPEN;
	case 'D': return K_BACK;
	}
	while (c >= '0' && c <= '9' && byte_ready(50) && read(0, &c, 1) == 1)
		;                               /* swallow e.g. PageUp "\e[5~" */
	return K_OTHER;
}

static void term_size(int *rows, int *cols)
{
	struct winsize w;

	if (ioctl(1, TIOCGWINSZ, &w) == 0 && w.ws_row > 0) {
		*rows = w.ws_row;
		*cols = w.ws_col;
	} else {
		*rows = 20;
		*cols = 71;
	}
}

/* ---- drawing -------------------------------------------------------- */

/* Re-read the zone each time so `make settime` takes effect without a restart. */
static void load_tz(void)
{
	char tz[64];
	FILE *f = fopen(TZ_FILE, "r");

	if (f) {
		if (fgets(tz, sizeof tz, f)) {
			tz[strcspn(tz, "\n")] = '\0';
			if (tz[0])
				setenv("TZ", tz, 1);
		}
		fclose(f);
	}
	tzset();
}

static void draw_item(const char *const *items, int i, int first, int sel, int cols)
{
	printf("\033[%d;1H\033[K %s %.*s \033[0m", 3 + i - first,
	       i == sel ? "\033[7m" : "", cols - 4, items[i]);
}

/*
 * deckd's charging hint, for the warning row above the key hints (see
 * charge_tick in deckd.c): "reboot" (on USB, but started on battery, and the
 * charger delivers nothing) or "lowusb:<mV>" (USB power too weak to charge).
 * Anything else ("slow", empty): nothing to say here.
 */
static char charge_hint[80];

/* Right side of the title bar: "62% CHG  00:22" (CHG charging, USB powered). */
static void status_text(char *buf, size_t len)
{
	time_t now = time(NULL);
	struct tm tm;
	char clock[8] = "", state[8] = "", hint[24] = "";
	int pct = -1;
	FILE *f = fopen(BATTERY_FILE, "r");

	if (f) {
		if (fscanf(f, "%d %7s %23s", &pct, state, hint) < 2)
			pct = -1;
		fclose(f);
	}
	if (strcmp(hint, "reboot") == 0)
		snprintf(charge_hint, sizeof charge_hint, "Reboot with USB cable in to charge.");
	else if (strncmp(hint, "lowusb:", 7) == 0)
		snprintf(charge_hint, sizeof charge_hint,
			 "USB power too weak to charge (%.1f V): skip hubs, use a direct port.",
			 atoi(hint + 7) / 1000.0);
	else
		charge_hint[0] = '\0';
	/* A ringing timer or alarm (deck-alarm) takes the row while it shows. */
	if ((f = fopen(ALARM_MSG_FILE, "r"))) {
		char msg[64];

		if (fgets(msg, sizeof msg, f)) {
			msg[strcspn(msg, "\n")] = '\0';
			snprintf(charge_hint, sizeof charge_hint, "Ringing: %s  (any key)", msg);
		}
		fclose(f);
	}
	load_tz();
	if (localtime_r(&now, &tm) && tm.tm_year >= 120)   /* clock was set */
		strftime(clock, sizeof clock, "%H:%M", &tm);
	if (pct < 0)
		snprintf(buf, len, "?%%  %s", clock);
	else
		snprintf(buf, len, "%d%%%s%s  %s", pct,
			 strcmp(state, "BAT") ? " " : "", strcmp(state, "BAT") ? state : "", clock);
}

/*
 * Bottom row: key hints spread evenly over the width ("Up/Down move" at the
 * left edge, the last hint at the right edge, equal gaps between).
 */
static void draw_hints(const char *const *hints, int n, int rows, int cols)
{
	int i, used = 0, width = cols - 2, gap, extra, col = 1;

	for (i = 0; i < n; i++)
		used += strlen(hints[i]);
	gap = n > 1 ? (width - used) / (n - 1) : 0;
	extra = n > 1 ? (width - used) % (n - 1) : 0;
	if (gap < 2) {                          /* too narrow: just separate them */
		gap = 2;
		extra = 0;
	}
	printf("\033[%d;1H\033[K", rows);
	for (i = 0; i < n; i++) {
		printf("\033[%d;%dH%s", rows, col + 1, hints[i]);
		col += strlen(hints[i]) + gap + (i < extra);
	}
}

static void draw_title(const char *title, const char *clock, int cols)
{
	printf("\033[1;1H\033[30;43m %-*s%s \033[0m",
	       cols - 2 - (int)strlen(clock), title, clock);
}

/*
 * Repaint only what changed since the last call: redrawing the whole
 * framebuffer console is slow enough on the ARM926 to flicker visibly, so
 * moving the selection touches just the two affected rows.
 */
static void draw(const char *title, const char *const *items, int n, int sel)
{
	static struct { const char *title; int n, first, sel, rows, cols; char clock[32], hint[80]; } shown;
	static int footer_is_status;
	int rows, cols, list_rows, first, i, full;
	char clock[32];

	term_size(&rows, &cols);
	status_text(clock, sizeof clock);
	list_rows = rows - 4;
	first = sel >= list_rows ? sel - list_rows + 1 : 0;
	full = full_redraw || title != shown.title || n != shown.n ||
	       first != shown.first || rows != shown.rows || cols != shown.cols;

	if (full) {
		printf("\033[0m\033[2J");
		draw_title(title, clock, cols);
		for (i = first; i < n && i - first < list_rows; i++)
			draw_item(items, i, first, sel, cols);
	} else {
		if (strcmp(clock, shown.clock) != 0)
			draw_title(title, clock, cols);
		if (sel != shown.sel) {
			draw_item(items, shown.sel, first, sel, cols);
			draw_item(items, sel, first, sel, cols);
		}
	}
	memcpy(shown.clock, clock, sizeof clock);

	/* The empty row above the key hints: a pending warning. */
	if (full || strcmp(charge_hint, shown.hint) != 0)
		printf("\033[%d;1H\033[K\033[1;33m %.*s\033[0m", rows - 1, cols - 2, charge_hint);
	memcpy(shown.hint, charge_hint, sizeof charge_hint);

	if (full || status[0] || footer_is_status) {
		static const char *const hints[] = { "Up/Down move", "Enter open", "Back return" };

		if (status[0])
			printf("\033[%d;1H\033[K %.*s", rows, cols - 2, status);
		else if (menu_hints)
			draw_hints(menu_hints, menu_nhints, rows, cols);
		else
			draw_hints(hints, 3, rows, cols);
	}
	footer_is_status = status[0] != '\0';
	status[0] = '\0';

	shown.title = title;
	shown.n = n;
	shown.first = first;
	list_first = first;
	shown.sel = sel;
	shown.rows = rows;
	shown.cols = cols;
	full_redraw = 0;
	fflush(stdout);
}

/*
 * A key while a timer/alarm rings (deck-alarm) only silences it: removing
 * the message stops the beeping, and the key does nothing else.
 */
static enum key read_key(void)
{
	enum key k = read_key_raw();

	if (k != K_NONE && access(ALARM_MSG_FILE, F_OK) == 0) {
		unlink(ALARM_MSG_FILE);
		return K_NONE;
	}
	return k;
}

/*
 * A menu that also answers letter keys: returns '\r' when an item is opened
 * (*sel is the item), 0 for Back, or one of the letters in keys (*sel is the
 * item selected). hints, if given, replace the usual footer.
 */
static int choose_key(const char *title, const char *const *items, int n, int *sel,
		      const char *keys, const char *const *hints, int nhints)
{
	int ret = -1;

	menu_hints = hints;
	menu_nhints = nhints;
	while (ret < 0) {
		draw(title, items, n, *sel);
		switch (read_key()) {
		case K_UP:   *sel = *sel > 0 ? *sel - 1 : n - 1; break;
		case K_DOWN: *sel = *sel < n - 1 ? *sel + 1 : 0; break;
		case K_OPEN: ret = '\r'; break;
		case K_BACK: ret = 0; break;
		case K_OTHER:
			if (keys && key_char && strchr(keys, key_char))
				ret = key_char;
			break;
		case K_TAP: {
			/* An item row opens that item; the footer's right side is Back. */
			int rows, cols, i = list_first + tap_row - 3;

			term_size(&rows, &cols);
			if (tap_row >= 3 && tap_row < rows - 1 && i < n) {
				*sel = i;
				ret = '\r';
			} else if (tap_row == rows && tap_col > cols * 2 / 3)
				ret = 0;
			break;
		}
		default:     break;
		}
	}
	menu_hints = NULL;
	if (hints)
		full_redraw = 1;        /* the next menu draws its own footer */
	return ret;
}

/* Returns the selected index, or -1 for Back. */
static int choose(const char *title, const char *const *items, int n, int sel)
{
	return choose_key(title, items, n, &sel, NULL, NULL, 0) ? sel : -1;
}

/* ---- actions -------------------------------------------------------- */

/* Run a program in the foreground on this tty and wait for it. */
static int run(const char *dir, char *const argv[], int stdin_fd)
{
	pid_t pid;
	int st = 0;

	cooked_mode();
	pid = fork();
	if (pid == 0) {
		signal(SIGINT, SIG_DFL);
		signal(SIGQUIT, SIG_DFL);
		signal(SIGTSTP, SIG_DFL);
		signal(SIGTTOU, SIG_DFL);
		if (stdin_fd >= 0)
			dup2(stdin_fd, 0);
		if (dir && chdir(dir) != 0)
			_exit(127);
		execvp(argv[0], argv);
		_exit(127);
	}
	if (pid > 0)
		while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
			;
	tcsetpgrp(0, getpgrp());       /* a job-control shell may have moved it */
	raw_mode();
	if (pid < 0)
		return -1;
	return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* Run a program with no terminal output, staying on the current screen. */
static int run_quiet(char *const argv[])
{
	pid_t pid = fork();
	int st = 0, null;

	if (pid == 0) {
		null = open("/dev/null", O_RDWR);
		dup2(null, 0);
		dup2(null, 1);
		dup2(null, 2);
		execvp(argv[0], argv);
		_exit(127);
	}
	if (pid < 0)
		return -1;
	while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
		;
	return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int data_mounted(void)
{
	char line[256];
	int found = 0;
	FILE *f = fopen("/proc/mounts", "r");

	if (!f)
		return 0;
	while (!found && fgets(line, sizeof line, f))
		found = strstr(line, " " DATA_DIR " ") != NULL;
	fclose(f);
	return found;
}

/* The size the face has nearest to size i (the smaller one on a tie). */
static int nearest_size(int i)
{
	for (int d = 0; d < NSIZES; d++) {
		if (i - d >= 0 && faces[face].file[i - d])
			return i - d;
		if (i + d < NSIZES && faces[face].file[i + d])
			return i + d;
	}
	return i;
}

static void apply_font(void)
{
	char path[128];
	char *argv[] = { "loadfont", NULL };
	int fd;

	snprintf(path, sizeof path, FONT_DIR "%s", faces[face].file[font]);
	fd = open(path, O_RDONLY);
	if (fd < 0) {
		snprintf(status, sizeof status, "Font missing: %s", path);
		return;
	}
	if (run(NULL, argv, fd) != 0)
		snprintf(status, sizeof status, "loadfont failed");
	close(fd);
}

/* Small integer preferences on /data (text size, theme). */
static int pref_load(const char *path, int max, int fallback)
{
	FILE *f = fopen(path, "r");
	int v = fallback;

	if (f) {
		if (fscanf(f, "%d", &v) != 1 || v < 0 || v >= max)
			v = fallback;
		fclose(f);
	}
	return v;
}

static void pref_save(const char *path, int v)
{
	FILE *f;

	if (!data_mounted())
		return;
	mkdir(DATA_DIR "/.deck", 0755);
	if ((f = fopen(path, "w"))) {
		fprintf(f, "%d\n", v);
		fclose(f);
	}
}

struct note { char name[256]; time_t mtime; };

static int newest_first(const void *a, const void *b)
{
	const struct note *x = a, *y = b;
	return (y->mtime > x->mtime) - (y->mtime < x->mtime);
}

/* Regular files in `dir`, newest first; `ext` (e.g. ".wav") filters if set. */
static int list_files(const char *dir, const char *ext, struct note *notes, int max)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	struct stat st;
	char path[512];
	int n = 0;

	if (!d)
		return 0;
	while (n < max && (e = readdir(d))) {
		if (e->d_name[0] == '.')
			continue;
		if (ext && (strlen(e->d_name) <= strlen(ext) ||
			    strcasecmp(e->d_name + strlen(e->d_name) - strlen(ext), ext)))
			continue;
		snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
		if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
			continue;
		snprintf(notes[n].name, sizeof notes[n].name, "%s", e->d_name);
		notes[n++].mtime = st.st_mtime;
	}
	closedir(d);
	qsort(notes, n, sizeof *notes, newest_first);
	return n;
}

/*
 * One line of text typed on the bottom row. Returns 1 on Enter (buf holds
 * the text, possibly empty), 0 on Back/Esc. Cursor keys are ignored.
 */
static int read_line(const char *prompt, char *buf, size_t len)
{
	int rows, cols;
	size_t n = 0;
	unsigned char c;

	term_size(&rows, &cols);
	buf[0] = '\0';
	fputs("\033[?25h", stdout);             /* show cursor */
	for (;;) {
		int room = cols - 3 - (int)strlen(prompt);
		const char *shown = buf + (n > (size_t)room ? n - room : 0);

		printf("\033[%d;1H\033[K %s %s", rows, prompt, shown);
		fflush(stdout);
		if (read(0, &c, 1) != 1)
			continue;
		if (c == '\r' || c == '\n')
			break;
		if (c == 0x1b) {                       /* Back, or an escape sequence */
			if (!byte_ready(50))
				goto cancel;
			while (byte_ready(50) && read(0, &c, 1) == 1 &&
			       !(c >= 'A' && c <= 'Z') && c != '~')
				;
			continue;
		}
		if ((c == 0x7f || c == 0x08) && n > 0)
			buf[--n] = '\0';
		else if (c >= 0x20 && c < 0x7f && n + 1 < len) {
			buf[n++] = c;
			buf[n] = '\0';
		}
	}
	fputs("\033[?25l", stdout);
	full_redraw = 1;
	return 1;
cancel:
	fputs("\033[?25l", stdout);
	full_redraw = 1;
	return 0;
}

/* Open a note in nano; line > 0 puts the cursor there (search results). */
static void edit_note(const char *name, int line)
{
	char at[16];
	char *with_line[] = { "nano", at, (char *)name, NULL };
	char *plain[] = { "nano", (char *)name, NULL };

	snprintf(at, sizeof at, "+%d", line);
	run(NOTES_DIR, line > 0 ? with_line : plain, -1);
	sync();
}

/*
 * Today's journal: notes/YYYY-MM-DD, created with a dated heading, opened
 * at its end so writing continues below what is already there.
 */
static void journal(void)
{
	char name[32], heading[64];
	time_t now = time(NULL);
	struct tm tm;
	char path[128];
	FILE *f;

	load_tz();
	localtime_r(&now, &tm);
	strftime(name, sizeof name, "%Y-%m-%d", &tm);
	snprintf(path, sizeof path, NOTES_DIR "/%s", name);
	if (access(path, F_OK) != 0 && (f = fopen(path, "w"))) {
		strftime(heading, sizeof heading, "%A %e %B %Y", &tm);
		fprintf(f, "# %s\n\n", heading);
		fclose(f);
	}
	edit_note(name, 999999);                /* nano clamps to the last line */
}

/* Notes whose text contains `word` (any case), with the first matching line. */
static void search_notes(void)
{
	static struct note notes[MAX_NOTES];
	static char labels[MAX_NOTES][300];
	static int lines[MAX_NOTES];
	const char *items[MAX_NOTES], *hit[MAX_NOTES];
	char word[64], path[512], text[512];
	int n, i, found = 0, sel = 0, ln;
	FILE *f;

	if (!read_line("Search notes for:", word, sizeof word) || !word[0])
		return;
	n = list_files(NOTES_DIR, NULL, notes, MAX_NOTES);
	for (i = 0; i < n; i++) {
		snprintf(path, sizeof path, NOTES_DIR "/%s", notes[i].name);
		if (!(f = fopen(path, "r")))
			continue;
		for (ln = 1; fgets(text, sizeof text, f); ln++) {
			if (!strcasestr(text, word) && !strcasestr(notes[i].name, word))
				continue;
			text[strcspn(text, "\n")] = '\0';
			snprintf(labels[found], sizeof labels[found], "%s: %s",
				 notes[i].name, text + strspn(text, " \t#"));
			lines[found] = ln;
			hit[found] = notes[i].name;
			items[found] = labels[found];
			found++;
			break;
		}
		fclose(f);
	}
	if (!found) {
		snprintf(status, sizeof status, "No note contains \"%s\"", word);
		return;
	}
	for (;;) {
		sel = choose("Search results", items, found, sel);
		if (sel < 0)
			return;
		edit_note(hit[sel], lines[sel]);
	}
}

/* ---- voice notes ---------------------------------------------------- */

/*
 * Voice notes: WAV files in /data/voice named by their start time
 * (2026-11-12_21-40-05.wav), recorded and played by deck-voice, which draws
 * its own screen (timer, level meter and graph; progress bar).
 */
static void voice_note(const char *name)
{
	static const char *const actions[] = { "Play", "Delete" };
	static const char *const confirm[] = { "Keep it", "Delete for good" };
	char path[512], title[300];
	int sel = 0;

	snprintf(path, sizeof path, VOICE_DIR "/%s", name);
	snprintf(title, sizeof title, "Voice note %s", name);
	for (;;) {
		sel = choose(title, actions, 2, sel);
		if (sel < 0)
			return;
		if (sel == 0) {
			char *argv[] = { "deck-voice", "play", path, NULL };
			run(VOICE_DIR, argv, -1);
		} else if (choose("Delete this voice note?", confirm, 2, 0) == 1) {
			unlink(path);
			sync();
			snprintf(status, sizeof status, "Deleted %s", name);
			return;
		}
	}
}

static void voice_screen(void)
{
	static struct note notes[MAX_NOTES];
	static char labels[MAX_NOTES][64];
	const char *items[MAX_NOTES + 1];
	char path[512], name[64];
	struct stat st;
	int n, i, sel = 0, secs;

	mkdir(VOICE_DIR, 0755);
	for (;;) {
		n = list_files(VOICE_DIR, ".wav", notes, MAX_NOTES);
		items[0] = "+ Record a voice note";
		for (i = 0; i < n; i++) {
			/* "2026-11-12_21-40-05.wav" -> "2026-11-12 21:40   0:23" */
			const char *f = notes[i].name;

			snprintf(path, sizeof path, VOICE_DIR "/%s", f);
			secs = stat(path, &st) == 0 && st.st_size > 44 ? (st.st_size - 44) / 32000 : 0;
			if (strlen(f) >= 16 && f[10] == '_')
				snprintf(labels[i], sizeof labels[i], "%.10s %.2s:%.2s   %d:%02d",
					 f, f + 11, f + 14, secs / 60, secs % 60);
			else
				snprintf(labels[i], sizeof labels[i], "%.40s   %d:%02d",
					 f, secs / 60, secs % 60);
			items[1 + i] = labels[i];
		}
		sel = choose("Voice notes", items, 1 + n, sel > n ? 0 : sel);
		if (sel < 0)
			return;
		if (sel == 0) {
			time_t now = time(NULL);
			struct tm tm;

			load_tz();
			localtime_r(&now, &tm);
			strftime(name, sizeof name, "%Y-%m-%d_%H-%M-%S.wav", &tm);
			snprintf(path, sizeof path, VOICE_DIR "/%s", name);
			char *argv[] = { "deck-voice", "record", path, NULL };
			if (run(VOICE_DIR, argv, -1) == 0)
				snprintf(status, sizeof status, "Saved %s", name);
			else
				snprintf(status, sizeof status, "Recording failed: no audio from the sound card.");
			sync();
			sel = 1;                /* the new note is the newest */
		} else {
			voice_note(notes[sel - 1].name);
		}
	}
}

/*
 * Read a note aloud (say -f, flite on the SD card) while showing a small
 * screen; any key stops it.
 */
static void read_aloud(const char *name)
{
	char path[512];
	int rows, cols, st;
	pid_t pid;

	snprintf(path, sizeof path, NOTES_DIR "/%s", name);
	pid = fork();
	if (pid == 0) {
		int null = open("/dev/null", O_RDWR);

		dup2(null, 0);
		dup2(null, 1);
		dup2(null, 2);
		setpgid(0, 0);                  /* say and its flite, stopped together */
		execlp("say", "say", "-f", path, (char *)NULL);
		_exit(127);
	}
	if (pid < 0)
		return;
	term_size(&rows, &cols);
	printf("\033[0m\033[2J");
	draw_title("Reading aloud", "", cols);
	printf("\033[3;1H  %.*s\033[5;1H  \033[2mAny key stops.\033[0m", cols - 4, name);
	fflush(stdout);
	for (;;) {
		if (waitpid(pid, &st, WNOHANG) == pid) {
			if (WIFEXITED(st) && WEXITSTATUS(st) != 0)
				snprintf(status, sizeof status,
					 "Speech not installed: run `make deploy` (it copies flite to /data)");
			break;
		}
		if (byte_ready(200)) {
			unsigned char c[8];

			if (read(0, c, sizeof c) > 0) {
				kill(-pid, SIGTERM);
				waitpid(pid, &st, 0);
				break;
			}
		}
	}
	full_redraw = 1;
}

/* Notes > Read a note aloud: pick one. */
static void read_aloud_screen(void)
{
	static struct note notes[MAX_NOTES];
	const char *items[MAX_NOTES];
	int n, i, sel = 0;

	n = list_files(NOTES_DIR, NULL, notes, MAX_NOTES);
	if (n == 0) {
		snprintf(status, sizeof status, "No notes yet");
		return;
	}
	for (i = 0; i < n; i++)
		items[i] = notes[i].name;
	for (;;) {
		sel = choose("Read a note aloud", items, n, sel);
		if (sel < 0)
			return;
		read_aloud(notes[sel].name);
	}
}

enum { N_NEW, N_JOURNAL, N_VOICE, N_READ, N_SEARCH, N_FIRST };

static void notes_screen(void)
{
	static struct note notes[MAX_NOTES];
	const char *items[MAX_NOTES + N_FIRST];
	int n, i, sel = 0;

	if (!data_mounted()) {
		snprintf(status, sizeof status,
			 "No SD storage at " DATA_DIR ": notes unavailable");
		return;
	}
	mkdir(NOTES_DIR, 0755);
	for (;;) {
		n = list_files(NOTES_DIR, NULL, notes, MAX_NOTES);
		items[N_NEW] = "+ New note";
		items[N_JOURNAL] = "+ Today's journal";
		items[N_VOICE] = "Voice notes";
		items[N_READ] = "Read a note aloud...";
		items[N_SEARCH] = "Search notes...";
		for (i = 0; i < n; i++)
			items[N_FIRST + i] = notes[i].name;
		sel = choose("Notes", items, N_FIRST + n, sel >= N_FIRST + n ? 0 : sel);
		if (sel < 0)
			return;
		if (sel == N_NEW) {
			/* nano asks for a file name on save (^O). */
			char *argv[] = { "nano", NULL };
			run(NOTES_DIR, argv, -1);
			sync();
		} else if (sel == N_JOURNAL) {
			journal();
		} else if (sel == N_VOICE) {
			voice_screen();
		} else if (sel == N_READ) {
			read_aloud_screen();
		} else if (sel == N_SEARCH) {
			search_notes();
		} else {
			edit_note(notes[sel - N_FIRST].name, 0);
		}
	}
}

/* ---- music ----------------------------------------------------------- */

static int by_name(const void *a, const void *b)
{
	return strcasecmp(((const struct note *)a)->name, ((const struct note *)b)->name);
}

/*
 * Music: MP3s in /data/music (copy them with Files, a USB stick or scp),
 * played by mpg123 with its keyboard controls (-C): Space pause, f/d next and
 * previous, +/- volume, q quit.
 */
#define MUSIC_DIR DATA_DIR "/music"

static void music_screen(void)
{
	static struct note songs[MAX_NOTES];
	const char *items[MAX_NOTES + 2];
	int n, i, sel = 0;

	if (!data_mounted()) {
		snprintf(status, sizeof status, "No SD storage at " DATA_DIR);
		return;
	}
	mkdir(MUSIC_DIR, 0755);
	for (;;) {
		n = list_files(MUSIC_DIR, ".mp3", songs, MAX_NOTES);
		qsort(songs, n, sizeof *songs, by_name);
		if (n == 0) {
			snprintf(status, sizeof status, "No .mp3 files in " MUSIC_DIR " yet");
			return;
		}
		items[0] = "Play all, shuffled";
		items[1] = "Play all, in order";
		for (i = 0; i < n; i++)
			items[2 + i] = songs[i].name;
		sel = choose("Music", items, 2 + n, sel > 1 + n ? 0 : sel);
		if (sel < 0)
			return;
		/* mpg123 -C: keys; the rest of the folder follows the chosen song. */
		char *argv[MAX_NOTES + 6];
		int a = 0;

		argv[a++] = "mpg123";
		argv[a++] = "-C";
		if (sel == 0)
			argv[a++] = "-z";
		for (i = sel >= 2 ? sel - 2 : 0; i < n; i++)
			argv[a++] = songs[i].name;
		argv[a] = NULL;
		run(MUSIC_DIR, argv, -1);
	}
}

/* ---- games: text adventures ------------------------------------------ */

#define GAMES_DIR DATA_DIR "/games"            /* filled by `make games` */
#define MAX_GAMES 128

/* Z-machine story files frotz can run: .z1-.z8, Blorb (.zblorb, .zlb). */
static int is_story(const char *name)
{
	const char *ext = strrchr(name, '.');

	if (!ext)
		return 0;
	return (ext[1] == 'z' && ext[2] >= '1' && ext[2] <= '8' && !ext[3]) ||
	       !strcmp(ext, ".zblorb") || !strcmp(ext, ".zlb");
}

static void adventures_screen(void)
{
	static struct note games[MAX_GAMES];
	static char titles[MAX_GAMES][256];
	const char *items[MAX_GAMES];
	DIR *d;
	struct dirent *e;
	int n = 0, i, sel = 0;

	if (!data_mounted() || !(d = opendir(GAMES_DIR))) {
		snprintf(status, sizeof status, "No games: run `make games` on the computer");
		return;
	}
	while (n < MAX_GAMES && (e = readdir(d)))
		if (e->d_name[0] != '.' && is_story(e->d_name))
			snprintf(games[n++].name, sizeof games[0].name, "%s", e->d_name);
	closedir(d);
	if (n == 0) {
		snprintf(status, sizeof status, "No games in " GAMES_DIR ": run `make games`");
		return;
	}
	qsort(games, n, sizeof *games, by_name);
	for (i = 0; i < n; i++) {               /* show "Zork I", not "Zork I.z3" */
		snprintf(titles[i], sizeof titles[i], "%s", games[i].name);
		*strrchr(titles[i], '.') = '\0';
		items[i] = titles[i];
	}
	for (;;) {
		sel = choose("Text adventures", items, n, sel);
		if (sel < 0)
			return;
		/* Saves (SAVE / RESTORE) land next to the games. */
		/* Amber text and status line, like the rest of the deck. */
		char *argv[] = { "frotz", "-f", "yellow", "-b", "black", games[sel].name, NULL };
		run(GAMES_DIR, argv, -1);
	}
}

/* ---- roguelikes ------------------------------------------------------- */

/* Built into the image; deck-roguelike keeps their saves in /data/games/<id>. */
static const struct { const char *label, *id; } roguelikes[] = {
	{ "Rogue: the 1980 original",        "rogue"   },
	{ "Moria: into the mines, 1983",     "moria"   },
	{ "NetHack: deep, huge, unforgiving", "nethack" },
	{ "Angband: Moria's big successor",  "angband" },
	{ "Brogue: modern and elegant",      "brogue"  },
};
#define NROGUELIKES (int)(sizeof roguelikes / sizeof roguelikes[0])

static void roguelikes_screen(void)
{
	const char *items[NROGUELIKES];
	int i, sel = 0;

	for (i = 0; i < NROGUELIKES; i++)
		items[i] = roguelikes[i].label;
	for (;;) {
		sel = choose("Roguelikes", items, NROGUELIKES, sel);
		if (sel < 0)
			return;
		char *argv[] = { "deck-roguelike", (char *)roguelikes[sel].id, NULL };
		run("/root", argv, -1);
		apply_font();                   /* Brogue switches to a small one */
	}
}

static void games_screen(void)
{
	static const char *const items[] = { "Text adventures", "Roguelikes",
					     "Dungeon master's tools (5E)" };
	int sel = 0;

	for (;;) {
		sel = choose("Games", items, 3, sel);
		if (sel < 0)
			return;
		if (sel == 0)
			adventures_screen();
		else if (sel == 1)
			roguelikes_screen();
		else {
			char *argv[] = { "deck-dm", NULL };
			run("/root", argv, -1);
		}
	}
}

/*
 * Cheat sheet for the symbol layer in the Brain keyboard's device tree
 * (keymap-symbol in imx28-pwsh5.dts) under the console's US keymap. ASCII
 * only, since the console fonts have no kana: keys are named by their
 * romanized labels. Fits the Large font (53x15).
 */
static const char *const keys_sheet[] = {
	"Hold Sym (kigou) + key. Add Shift for column 3.",
	"",
	"  Q W E R T  1 2 3 4 5   ! @ # $ %",
	"  Y U I O P  6 7 8 9 0   ^ & * ( )",
	"  D  ` ~    F  = +    G  \\ |    H  ; :",
	"  J  ' \"    K  [ {    L  ] }    N  , <",
	"  M  . >    -  / ?    (- alone: -, Shift: _)",
	"",
	"  Ctrl = Onsei   Alt = Sym+Onsei (or Esc, then key)",
	"  Tab = Brain Eng.  PgUp = Kokugo  PgDn = Eiwa",
	"  Volume: page-up/down keys   Brightness: Tool / List",
	"  Esc = Back/Home   Power: sleep/wake",
	"",
	"Files (mc): no F-keys, so press Esc, then a digit.",
	"  Esc 3 view    Esc 4 edit     Esc 5 copy",
	"  Esc 6 move    Esc 7 mkdir    Esc 8 delete",
	"  Esc 9 menu    Esc 0 quit     Tab other panel",
	"",
	"Terminal (tmux; Ctrl = Onsei key):",
	"  PgUp (Kokugo) scroll back, q to stop",
	"  Ctrl+b d  back to menu, session kept",
	"  Ctrl+b c  new window   Ctrl+b n  next window",
	"  Ctrl+b %  split side   Ctrl+b \"  split top/bottom",
	"  Ctrl+b o  other pane   exit  close shell",
	"",
	"Probe terminals: Ctrl+Q leaves, Up/Down recall, PgUp scrolls.",
};

/* Read-only page of text; Up/Down scroll when it doesn't fit. */
static void text_screen(const char *title, const char *const *lines, int n)
{
	char clock[32];
	int rows, cols, i, top = 0, page, redraw = 1;
	enum key k = K_NONE;

	term_size(&rows, &cols);
	page = rows - 3;                        /* title, blank, ..., footer */
	for (;;) {
		if (redraw) {
			status_text(clock, sizeof clock);
			printf("\033[0m\033[2J");
			draw_title(title, clock, cols);
			for (i = top; i < n && i - top < page; i++)
				printf("\033[%d;1H %.*s", 3 + i - top, cols - 2, lines[i]);
			{
				static const char *const scroll[] = { "Up/Down scroll", "Back return" };

				draw_hints(n > page ? scroll : scroll + 1, n > page ? 2 : 1, rows, cols);
			}
			fflush(stdout);
			redraw = 0;
		}
		k = read_key();
		if (k == K_BACK || k == K_OPEN || k == K_TAP)   /* any tap closes */
			break;
		if (k == K_UP && top > 0) {
			top--;
			redraw = 1;
		} else if (k == K_DOWN && top + page < n) {
			top++;
			redraw = 1;
		} else if (k == K_NONE) {               /* clock / battery tick */
			status_text(clock, sizeof clock);
			draw_title(title, clock, cols);
			fflush(stdout);
		}
	}
	full_redraw = 1;
}

/* ---- tools ------------------------------------------------------------ */

#define TODO_FILE DATA_DIR "/todo.txt"   /* "[ ] text" / "[x] text" per line */
#define MAX_TODO  128

/* This month and the next, from BusyBox cal. */
static void calendar(void)
{
	static char buf[64][64];
	const char *lines[64];
	time_t now = time(NULL);
	struct tm tm;
	char cmd[64];
	int n = 0, k;
	FILE *p;

	load_tz();
	localtime_r(&now, &tm);
	for (k = 0; k < 2; k++) {
		int m = (tm.tm_mon + k) % 12 + 1, y = tm.tm_year + 1900 + (tm.tm_mon + k) / 12;

		snprintf(cmd, sizeof cmd, "cal %d %d", m, y);
		if (!(p = popen(cmd, "r")))
			break;
		while (n < 63 && fgets(buf[n], sizeof buf[n], p)) {
			buf[n][strcspn(buf[n], "\n")] = '\0';
			lines[n] = buf[n];
			n++;
		}
		pclose(p);
		lines[n] = "";
		buf[n][0] = '\0';
		n++;
	}
	text_screen("Calendar", lines, n);
}

static void calculator(void)
{
	char *argv[] = { "sh", "-c",
		"echo 'Calculator (bc). Type e.g. 2*(3+4) or sqrt(2), Enter.'; "
		"echo 'Back: type quit'; echo; exec bc -l", NULL };

	run("/root", argv, -1);
}

static int todo_load(char items[][256], int max)
{
	FILE *f = fopen(TODO_FILE, "r");
	int n = 0;

	if (!f)
		return 0;
	while (n < max && fgets(items[n], 256, f)) {
		items[n][strcspn(items[n], "\n")] = '\0';
		if (items[n][0])
			n++;
	}
	fclose(f);
	return n;
}

static void todo_save(char items[][256], int n)
{
	FILE *f = fopen(TODO_FILE ".new", "w");
	int i;

	if (!f)
		return;
	for (i = 0; i < n; i++)
		fprintf(f, "%s\n", items[i]);
	if (fclose(f) == 0)
		rename(TODO_FILE ".new", TODO_FILE);
	sync();
}

/* "+ Add", the items (Enter ticks / unticks), "Remove ticked" if any. */
static void todo_screen(void)
{
	static char todo[MAX_TODO][256];
	const char *items[MAX_TODO + 2];
	char text[200];
	int n, i, j, done, sel = 0;

	if (!data_mounted()) {
		snprintf(status, sizeof status, "No SD storage: to-do list unavailable");
		return;
	}
	for (;;) {
		n = todo_load(todo, MAX_TODO);
		items[0] = "+ Add";
		for (i = done = 0; i < n; i++) {
			if (strncmp(todo[i], "[x] ", 4) && strncmp(todo[i], "[ ] ", 4)) {
				memmove(todo[i] + 4, todo[i], 252);   /* plain line: untick */
				memcpy(todo[i], "[ ] ", 4);
				todo[i][255] = '\0';
			}
			done += todo[i][1] == 'x';
			items[i + 1] = todo[i];
		}
		if (done)
			items[n + 1] = "Remove ticked";
		sel = choose("To-do", items, n + 1 + !!done, sel > n + !!done ? 0 : sel);
		if (sel < 0)
			return;
		if (sel == 0) {
			if (read_line("New item:", text, sizeof text) && text[0] && n < MAX_TODO) {
				snprintf(todo[n++], 256, "[ ] %s", text);
				todo_save(todo, n);
			}
		} else if (sel <= n) {
			todo[sel - 1][1] = todo[sel - 1][1] == 'x' ? ' ' : 'x';
			todo_save(todo, n);
		} else {
			for (i = j = 0; i < n; i++)
				if (todo[i][1] != 'x')
					memmove(todo[j++], todo[i], 256);
			todo_save(todo, j);
			sel = 0;
		}
	}
}

/*
 * tslib's ts_calibrate draws crosshairs straight on the framebuffer: tap
 * each one with the stylus. The result (pointercal) is used for taps here
 * and by any tslib program.
 */
static void touch_calibrate(void)
{
	char *argv[] = { "ts_calibrate", NULL };

	if (!data_mounted()) {
		snprintf(status, sizeof status, "No SD storage: calibration can't be saved");
		return;
	}
	fputs("\033[?25l\033[2J", stdout);      /* hide the console cursor meanwhile */
	fflush(stdout);
	if (run(NULL, argv, -1) == 0)
		snprintf(status, sizeof status, "Touch calibrated: tap a menu item to open it");
	else
		snprintf(status, sizeof status, "Calibration failed or cancelled");
}

/*
 * Tools > Timer and alarm: deck-alarm runs each one in the background (in
 * RAM: a reboot forgets them); the list shows what is pending, Enter on one
 * cancels it.
 */
static void alarms_screen(void)
{
	static char labels[32][96], pids[32][16];
	const char *items[34];
	char line[160], when[16], arg[16];
	int n, sel = 0;
	FILE *f;

	for (;;) {
		items[0] = "+ Timer (minutes)";
		items[1] = "+ Alarm (HH:MM)";
		n = 0;
		load_tz();
		if ((f = popen("deck-alarm list", "r"))) {
			while (n < 32 && fgets(line, sizeof line, f)) {
				long long epoch;
				int used;
				time_t t;
				struct tm tm;

				if (sscanf(line, "%15s %lld %n", pids[n], &epoch, &used) < 2)
					continue;
				line[strcspn(line, "\n")] = '\0';
				t = (time_t)epoch;
				localtime_r(&t, &tm);
				strftime(when, sizeof when, "%H:%M", &tm);
				snprintf(labels[n], sizeof labels[n], "%s  %s   (Enter: cancel)",
					 when, line + used);
				items[2 + n] = labels[n];
				n++;
			}
			pclose(f);
		}
		sel = choose("Timer and alarm", items, 2 + n, sel > 1 + n ? 0 : sel);
		if (sel < 0)
			return;
		if (sel >= 2) {
			char *argv[] = { "deck-alarm", "cancel", pids[sel - 2], NULL };
			run_quiet(argv);
			snprintf(status, sizeof status, "Cancelled");
			sel = 0;
			continue;
		}
		if (!read_line(sel == 0 ? "Minutes:" : "Time (HH:MM):", arg, sizeof arg) || !arg[0])
			continue;
		char *argv[] = { "deck-alarm", sel == 0 ? "in" : "at", arg, NULL };
		if (run_quiet(argv) != 0)
			snprintf(status, sizeof status, sel == 0 ? "Minutes, e.g. 5" : "Time as HH:MM, e.g. 07:30");
		else
			snprintf(status, sizeof status,
				 "Set. Sleep only dims the screen until it rings.");
	}
}

/* Tools > Speak: a line of text read aloud by flite (`say`, on the SD card). */
static void speak(void)
{
	char text[200];

	while (read_line("Say:", text, sizeof text) && text[0]) {
		char *argv[] = { "say", text, NULL };

		if (run_quiet(argv) != 0) {
			snprintf(status, sizeof status,
				 "Speech not installed: run `make deploy` (it copies flite to /data)");
			return;
		}
	}
}

/* Tools > Network: deck-net runs each tool with the Brain's defaults. */
static void network_screen(void)
{
	const char *items[] = { "Devices on the network", "Open ports on a host",
				"Capture packets to SD", "Route to a host (mtr)",
				"Speed test server (iperf3)" };
	const char *modes[] = { "devices", "ports", "capture", "route", "speed" };
	int sel = 0;

	for (;;) {
		sel = choose("Network", items, 5, sel);
		if (sel < 0)
			return;
		char *argv[] = { "deck-net", (char *)modes[sel], NULL };
		run("/root", argv, -1);
	}
}

static void tools_screen(void)
{
	const char *items[] = { "Calculator", "Calendar", "To-do list", "Timer and alarm",
				"Speak", "Network", "Touch calibration" };
	int sel = 0;

	for (;;) {
		sel = choose("Tools", items, 7, sel);
		switch (sel) {
		case 0: calculator(); break;
		case 1: calendar(); break;
		case 2: todo_screen(); break;
		case 3: alarms_screen(); break;
		case 4: speak(); break;
		case 5: network_screen(); break;
		case 6: touch_calibrate(); break;
		default: return;
		}
	}
}

/* ---- internet --------------------------------------------------------- */

/* True if there is a default route (Wi-Fi, or Internet Sharing on the computer). */
static int online(void)
{
	char line[256], iface[32];
	unsigned long dest;
	int found = 0;
	FILE *f = fopen("/proc/net/route", "r");

	if (!f)
		return 0;
	while (!found && fgets(line, sizeof line, f))
		found = sscanf(line, "%31s %lx", iface, &dest) == 2 && dest == 0;
	fclose(f);
	return found;
}

/*
 * Internet > Read article: the pages bookmarked in links (newest first), to
 * read in reader mode (deck-read), or an address typed in. Bookmarking is
 * how a page gets from links to here: "a" in links adds the page shown.
 * The help pages links ships in its "Links" folder are left out.
 *
 * Saved for later: reading a bookmark keeps its article text in SAVED_DIR,
 * and "s" saves every bookmark not saved yet, so they open offline. Each
 * copy is named by a hash of its address; copies whose bookmark is gone are
 * deleted when the list opens.
 */
#define LINKS_BOOKMARKS DATA_DIR "/.deck/links/bookmarks.html"
#define SAVED_DIR DATA_DIR "/.deck/saved"
#define MAX_BOOKMARKS 64

/* Undo the few HTML entities links writes in titles, in place. */
static void unescape_html(char *s)
{
	static const struct { const char *ent; char c; } ents[] = {
		{ "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' }, { "&quot;", '"' }, { "&#39;", '\'' },
	};
	char *w = s;

	while (*s) {
		size_t i;

		for (i = 0; i < sizeof ents / sizeof ents[0]; i++)
			if (strncmp(s, ents[i].ent, strlen(ents[i].ent)) == 0)
				break;
		if (i < sizeof ents / sizeof ents[0]) {
			*w++ = ents[i].c;
			s += strlen(ents[i].ent);
		} else
			*w++ = *s++;
	}
	*w = '\0';
}

/* SAVED_DIR/<16 hex digits of the address's FNV-1a hash>.html */
static void saved_path(const char *url, char *path, size_t len)
{
	unsigned long long h = 0xcbf29ce484222325ULL;

	while (*url)
		h = (h ^ (unsigned char)*url++) * 0x100000001b3ULL;
	snprintf(path, len, SAVED_DIR "/%016llx.html", h);
}

/* Save one page's article (deck-read -s); 0 if it was saved. */
static int save_article(const char *url, const char *path)
{
	char *argv[] = { "deck-read", "-s", (char *)url, (char *)path, NULL };

	return run_quiet(argv);
}

/* Delete saved copies whose bookmark is gone. */
static void prune_saved(char (*url)[512], int n)
{
	char path[256], keep[MAX_BOOKMARKS][256];
	struct dirent *e;
	DIR *d = opendir(SAVED_DIR);
	int i;

	if (!d)
		return;
	for (i = 0; i < n; i++)
		saved_path(url[i], keep[i], sizeof keep[i]);
	while ((e = readdir(d))) {
		if (e->d_name[0] == '.')
			continue;
		snprintf(path, sizeof path, SAVED_DIR "/%s", e->d_name);
		for (i = 0; i < n && strcmp(path, keep[i]); i++)
			;
		if (i == n)
			unlink(path);
	}
	closedir(d);
}

static void read_screen(void)
{
	static char url[MAX_BOOKMARKS][512], title[MAX_BOOKMARKS][128], label[MAX_BOOKMARKS][132];
	static const char *const hints[] = { "Enter read", "s save all", "r refresh", "x delete", "Back" };
	const char *items[MAX_BOOKMARKS + 1];
	char line[1024], path[256];
	int n = 0, sel = 0, i, key;
	FILE *f = fopen(LINKS_BOOKMARKS, "r");

	while (f && n < MAX_BOOKMARKS && fgets(line, sizeof line, f)) {
		char *h = strstr(line, "<A HREF=\""), *e, *t, *te;

		if (!h || !(e = strchr(h + 9, '"')) || !(t = strchr(e, '>')) || !(te = strstr(t, "</A>")))
			continue;
		*e = *te = '\0';
		if (strstr(h + 9, "links.twibright.com"))
			continue;                       /* links's own help pages */
		snprintf(url[n], sizeof url[n], "%s", h + 9);
		snprintf(title[n], sizeof title[n], "%s", t + 1);
		unescape_html(url[n]);
		unescape_html(title[n]);
		n++;
	}
	if (f) {
		fclose(f);
		if (n < MAX_BOOKMARKS)          /* a full list may have more */
			prune_saved(url, n);
	}
	if (!n)
		snprintf(status, sizeof status, "Bookmark a page in links (a) to read it here");
	for (;;) {
		int saved = 0, b;               /* item sel is bookmark n - sel */

		/* "* " marks a saved page: it opens without the internet. */
		items[0] = "Type an address...";
		for (i = 0; i < n; i++) {       /* links adds new ones at the end */
			int j = n - 1 - i;

			saved_path(url[j], path, sizeof path);
			saved += access(path, F_OK) == 0;
			snprintf(label[j], sizeof label[j], "%s %s", access(path, F_OK) == 0 ? "*" : " ",
				 *title[j] ? title[j] : url[j]);
			items[1 + i] = label[j];
		}
		key = choose_key("Read article", items, n + 1, &sel, "srx", n ? hints : NULL, 5);
		b = n - sel;
		if (sel)
			saved_path(url[b], path, sizeof path);
		if (!key)
			return;
		if (key == '\r' && !sel) {
			char *argv[] = { "deck-read", NULL };

			run("/root", argv, -1);
		} else if (key == '\r') {
			char *argv[] = { "deck-read", url[b], path, NULL };

			if (access(path, F_OK) != 0 && !online())
				snprintf(status, sizeof status, "Not saved yet: connect to the internet to read it");
			else
				run("/root", argv, -1);
		} else if (!online() && key != 'x') {
			snprintf(status, sizeof status, "Offline: connect to the internet to save pages");
		} else if (key == 's') {
			int todo = n - saved, done = 0, failed = 0, rows, cols;

			if (!todo) {
				snprintf(status, sizeof status, n ? "All %d pages are saved" : "No bookmarks to save", n);
				continue;
			}
			mkdir(SAVED_DIR, 0755);
			term_size(&rows, &cols);
			for (i = n - 1; i >= 0; i--) {  /* newest first */
				saved_path(url[i], path, sizeof path);
				if (access(path, F_OK) == 0)
					continue;
				if (byte_ready(0) && read_key() == K_BACK)
					break;          /* Back between pages stops */
				printf("\033[%d;1H\033[K Saving %d of %d (Back stops): %.*s", rows,
				       done + failed + 1, todo, cols > 40 ? cols - 36 : 4,
				       *title[i] ? title[i] : url[i]);
				fflush(stdout);
				if (save_article(url[i], path) == 0)
					done++;
				else
					failed++;
			}
			sync();
			if (failed)
				snprintf(status, sizeof status, "Saved %d; %d had no article or didn't load", done, failed);
			else
				snprintf(status, sizeof status, "Saved %d page%s for offline reading", done, done == 1 ? "" : "s");
		} else if (!sel) {
			snprintf(status, sizeof status, "Select a bookmark first");
		} else if (key == 'r') {
			mkdir(SAVED_DIR, 0755);
			snprintf(status, sizeof status, "Saving...");
			draw("Read article", items, n + 1, sel);
			snprintf(status, sizeof status, save_article(url[b], path) == 0 ? "Saved again" :
				 "Couldn't save it: no article found, or it didn't load");
			sync();
		} else if (unlink(path) == 0) {
			sync();
			snprintf(status, sizeof status, "Deleted the saved copy (the bookmark stays)");
		} else {
			snprintf(status, sizeof status, "This page isn't saved");
		}
	}
}

static void internet_screen(void)
{
	const char *items[] = { "Web (links)", "Read article", "IRC (irssi)" };
	int sel = 0;

	for (;;) {
		if (!online())
			snprintf(status, sizeof status,
				 "Offline: connect Wi-Fi, or share the computer's internet");
		sel = choose("Internet", items, 3, sel);
		if (sel < 0)
			return;
		if (sel == 0) {
			/* DuckDuckGo's text-only page suits links and the small screen. */
			char *argv[] = { "links", "https://lite.duckduckgo.com/lite/", NULL };
			run("/root", argv, -1);
		} else if (sel == 1) {
			read_screen();          /* reader mode: an article's text only */
		} else {
			char *argv[] = { "irssi", NULL };
			run("/root", argv, -1);
		}
	}
}

/*
 * USB port role, switched by hand: the PW-H7800's ID pin doesn't detect OTG
 * adapters. Needs the OTG device tree (dr_mode = "otg"); otherwise the file
 * is missing and the item says so. "gadget" = link to a computer (SSH,
 * serial), "host" = hub with keyboards/drives (needs a powered hub).
 */
#define USB_ROLE "/sys/kernel/debug/usb/ci_hdrc.0/role"
#define USB_PREF DATA_DIR "/.deck/usb-role"  /* applied at boot by S30usbgadget */

static int usb_is_host(void)
{
	char s[16] = "";
	FILE *f = fopen(USB_ROLE, "r");

	if (!f)
		return -1;
	if (!fgets(s, sizeof s, f))
		s[0] = '\0';
	fclose(f);
	return strncmp(s, "host", 4) == 0;
}

static void usb_toggle(void)
{
	int host = usb_is_host();
	FILE *f;

	if (host < 0) {
		snprintf(status, sizeof status, "USB role can't switch (boot the OTG device tree)");
		return;
	}
	f = fopen(USB_ROLE, "w");
	if (!f || fputs(host ? "gadget" : "host", f) < 0 || fclose(f) != 0) {
		snprintf(status, sizeof status, "USB role switch failed");
		return;
	}
	if ((f = fopen(USB_PREF, "w")) != NULL) {  /* kept for the next boot */
		fputs(host ? "gadget\n" : "host\n", f);
		fclose(f);
	}
	snprintf(status, sizeof status, host ? "USB: computer link (SSH, serial)"
		 : "USB: accessories. Needs a hub with its own power.");
}

/* Debug probes on the USB hub (deck-probe does the work). */
static void probe_screen(void)
{
	const char *items[] = { "ST-Link: RTT CLI", "Black Magic: target UART",
				"USB board: serial monitor", "Probe settings" };
	const char *modes[] = { "rtt", "uart", "usb", "settings" };
	int sel = 0;

	for (;;) {
		sel = choose("Probe", items, 4, sel);
		if (sel < 0)
			return;
		char *argv[] = { "deck-probe", (char *)modes[sel], NULL };
		run("/root", argv, -1);
	}
}

/* USB role, Wi-Fi, Bluetooth, sound, text font and size, theme, background, battery health; the toggles show their value. */
/*
 * Settings > Sound: deck-sound keeps the values (/data/.deck/sound) and sets
 * the mixer; deck-voice beep lets you hear the new volume. Enter repeats the
 * selected step, so holding the selection on "Louder" walks the volume up.
 */
static void sound_screen(void)
{
	char vol_item[48], out_item[48], mic_item[40];
	const char *items[] = { vol_item, "Quieter", out_item, mic_item, "Test sound" };
	int sel = 0, vol = 6, mic = 7;
	char out[16] = "Auto", route[16] = "Speaker", line[64] = "";
	FILE *f;

	for (;;) {
		if ((f = popen("deck-sound show", "r"))) {
			if (fgets(line, sizeof line, f))
				sscanf(line, "%d %15s %d %15s", &vol, out, &mic, route);
			pclose(f);
		}
		snprintf(vol_item, sizeof vol_item, "Louder   (volume %d of 25%s)",
			 vol, vol == 0 ? ", muted" : "");
		if (strcmp(out, "Auto") == 0)   /* follows the headphone jack */
			snprintf(out_item, sizeof out_item, "Output: Auto (%s now)", route);
		else
			snprintf(out_item, sizeof out_item, "Output: %s", out);
		snprintf(mic_item, sizeof mic_item, "Microphone gain: %d dB", 6 + 3 * mic);
		sel = choose("Sound", items, 5, sel);
		if (sel < 0)
			return;
		char *vol_up[] = { "deck-sound", "vol", "+", NULL };
		char *vol_down[] = { "deck-sound", "vol", "-", NULL };
		char *toggle[] = { "deck-sound", "out", NULL };
		char *gain[] = { "deck-sound", "mic", NULL };
		char *beep[] = { "deck-voice", "beep", NULL };
		char *const *cmd[] = { vol_up, vol_down, toggle, gain, NULL };

		if (cmd[sel] && run_quiet(cmd[sel]) != 0)
			snprintf(status, sizeof status, "No sound card (is the codec module loaded?)");
		if (sel != 3)
			run_quiet(beep);
		full_redraw = 1;                /* the labels changed */
	}
}

static void settings_screen(void)
{
	char usb_item[40], face_item[40], size_item[32], theme_item[40], bg_item[32];
	const char *items[] = { usb_item, "Wi-Fi", "Bluetooth", "Sound", face_item, size_item, theme_item, bg_item, "Battery health" };
	int sel = 0;

	for (;;) {
		snprintf(usb_item, sizeof usb_item, "USB: %s",
			 usb_is_host() == 1 ? "Accessories (hub)" : "Computer");
		snprintf(face_item, sizeof face_item, "Text font: %s", faces[face].label);
		snprintf(size_item, sizeof size_item, "Text size: %s", sizes[font]);
		snprintf(theme_item, sizeof theme_item, "Theme: %s", themes[theme].label);
		snprintf(bg_item, sizeof bg_item, "Background: %s", light ? "Light" : "Dark");
		sel = choose("Settings", items, 9, sel);
		switch (sel) {
		case 0:
			usb_toggle();
			full_redraw = 1;        /* the label changed, the selection didn't */
			break;
		case 1: {
			char *argv[] = { "deck-wifi", NULL };
			run("/root", argv, -1);
			break;
		}
		case 2: {
			char *argv[] = { "deck-bluetooth", NULL };
			run("/root", argv, -1);
			break;
		}
		case 3:
			sound_screen();
			break;
		case 4:
			face = (face + 1) % NFACES;
			font = nearest_size(size_pref);
			apply_font();
			pref_save(FACE_PREF, face);
			break;
		case 5:
			do                      /* the next size this font has */
				font = (font + 1) % NSIZES;
			while (!faces[face].file[font]);
			size_pref = font;
			apply_font();
			pref_save(SIZE_PREF, font);
			break;
		case 6:
			theme = (theme + 1) % NTHEMES;
			set_palette();
			full_redraw = 1;
			pref_save(THEME_PREF, theme);
			break;
		case 7:
			light = !light;
			set_palette();
			full_redraw = 1;
			pref_save(LIGHT_PREF, light);
			break;
		case 8: {
			char *argv[] = { "deck-battery", NULL };
			run("/root", argv, -1);
			break;
		}
		default:
			return;
		}
	}
}

enum { M_TERMINAL, M_FILES, M_INTERNET, M_REMOTE, M_NOTES, M_MUSIC, M_GAMES, M_TOOLS, M_PROBE, M_KEYS, M_SETTINGS, M_REBOOT, M_POWEROFF, M_COUNT };

int main(void)
{
	const char *items[M_COUNT] = {
		[M_TERMINAL]  = "Terminal",
		[M_FILES]     = "Files",
		[M_INTERNET]  = "Internet",
		[M_REMOTE]    = "Remote (computer on USB)",
		[M_NOTES]     = "Notes",
		[M_MUSIC]     = "Music",
		[M_GAMES]     = "Games",
		[M_TOOLS]     = "Tools",
		[M_PROBE]     = "Probe",
		[M_KEYS]      = "Keyboard help",
		[M_SETTINGS]  = "Settings",
		[M_REBOOT]    = "Reboot",
		[M_POWEROFF]  = "Power off",
	};
	int sel = 0;

	if (tcgetattr(0, &saved_tty) != 0) {
		fprintf(stderr, "deck: stdin is not a terminal\n");
		return 1;
	}
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	signal(SIGTSTP, SIG_IGN);
	signal(SIGTTOU, SIG_IGN);
	setenv("HOME", "/root", 1);
	setenv("TERM", "linux", 1);
	setenv("LANG", "C.UTF-8", 1);           /* tmux needs a UTF-8 locale */
	/* tslib (Tools > Touch calibration), as in /etc/profile.d/tslib.sh */
	setenv("TSLIB_TSDEVICE", TOUCH_DEV, 1);
	setenv("TSLIB_FBDEVICE", "/dev/fb0", 1);
	setenv("TSLIB_CALIBFILE", POINTERCAL, 1);
	setenv("TSLIB_CONFFILE", "/etc/ts.conf", 1);
	touch_open();

	/* The old setting had no 10x20: its Small/Medium/Large are 0, 2, 3. */
	if (access(OLD_SIZE_PREF, F_OK) == 0)
		size_pref = (int[]){ 0, 2, 3 }[pref_load(OLD_SIZE_PREF, 3, 1)];
	size_pref = pref_load(SIZE_PREF, NSIZES, size_pref);
	face = pref_load(FACE_PREF, NFACES, face);
	font = nearest_size(size_pref);
	theme = pref_load(THEME_PREF, NTHEMES, theme);
	light = pref_load(LIGHT_PREF, 2, light);
	apply_font();
	raw_mode();

	for (;;) {
		sel = choose("brain-deck", items, M_COUNT, sel < 0 ? 0 : sel);
		switch (sel) {
		case M_TERMINAL: {
			/* One tmux session, kept when you detach (Ctrl+b d) and reattached here. */
			char *argv[] = { "tmux", "new-session", "-A", "-s", "deck", NULL };
			run("/root", argv, -1);
			break;
		}
		case M_FILES: {
			/* Midnight Commander: SD card left, USB stick mount point right. */
			char *argv[] = { "mc", DATA_DIR, "/mnt", NULL };
			run("/root", argv, -1);
			break;
		}
		case M_REMOTE: {
			char *argv[] = { "deck-remote", NULL };
			run("/root", argv, -1);
			break;
		}
		case M_NOTES:
			notes_screen();
			break;
		case M_INTERNET:
			internet_screen();
			break;
		case M_TOOLS:
			tools_screen();
			break;
		case M_PROBE:
			probe_screen();
			break;
		case M_MUSIC:
			music_screen();
			break;
		case M_GAMES:
			games_screen();
			break;
		case M_KEYS:
			text_screen("Keyboard help", keys_sheet,
				    sizeof keys_sheet / sizeof keys_sheet[0]);
			break;
		case M_SETTINGS:
			settings_screen();
			break;
		case M_REBOOT:
		case M_POWEROFF: {
			char *argv[] = { sel == M_REBOOT ? "reboot" : "poweroff", NULL };
			sync();
			run(NULL, argv, -1);
			printf("\033[2J\033[H%s...\n", sel == M_REBOOT ? "Rebooting" : "Powering off");
			fflush(stdout);
			pause();                       /* init will stop us */
			break;
		}
		}
	}
}

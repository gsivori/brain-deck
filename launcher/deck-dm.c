/*
 * deck-dm, "Dungeon master's tools (5E)" on the Brain: monster, spell and
 * item search, dice, random tables, encounters and session prep (text files
 * in <data>/sessions the other tools add to), all in the terminal.
 *
 * Data in /data/ttrpg ($DECK_DM_DATA overrides):
 *   monsters, spells, items (.idx/.txt)  made by tools/ttrpg-convert.py from
 *       the owner's compendiums (`make ttrpg`); see there for the format.
 *   tables/<name>.txt  one entry per line, written by hand. "#" starts a
 *       comment. "3x " in front weighs an entry 3, and a book's "1-4 " (or
 *       "12. ", "5) ") gives it that range's weight. {2d6} in an entry is
 *       rolled, {other table} rolled on that table, {2d6*other table} rolled
 *       on that many times. Tables named "_..." are such parts, not listed.
 *
 * Keys: arrows, Enter, Back/Home (a lone ESC) returns, PageUp/PageDown.
 *
 * Colors follow deck's theme (Settings > Theme / Background), which sets the
 * console palette: like deck, the title bar is black on the accent (3), a
 * selection reverse video, headings the accent, dim text color 8.
 */
#include <ctype.h>
#include <dirent.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <poll.h>
#include <unistd.h>

enum { K_UP = 256, K_DOWN, K_LEFT, K_RIGHT, K_PGUP, K_PGDN, K_HOME, K_END,
       K_ENTER, K_ESC, K_BKSP };

static struct termios saved_tty;
static int rows = 30, cols = 106;
static char data_dir[256] = "/data/ttrpg";

/* ---- terminal ---------------------------------------------------------- */

static void restore(void)
{
	static const char s[] = "\033[0m\033[2J\033[H\033[?25h";

	tcsetattr(0, TCSANOW, &saved_tty);
	if (write(1, s, sizeof s - 1) < 0)
		return;
}

static void on_signal(int sig)
{
	restore();
	signal(sig, SIG_DFL);
	raise(sig);
}

static void raw_mode(void)
{
	struct termios t = saved_tty;

	t.c_lflag &= ~(ICANON | ECHO);
	t.c_cc[VMIN] = 1;
	t.c_cc[VTIME] = 0;
	tcsetattr(0, TCSANOW, &t);
}

static void term_init(void)
{
	struct winsize w;

	tcgetattr(0, &saved_tty);
	atexit(restore);
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	signal(SIGHUP, on_signal);
	raw_mode();
	if (ioctl(1, TIOCGWINSZ, &w) == 0 && w.ws_row > 0) {
		rows = w.ws_row;
		cols = w.ws_col;
	}
	if (rows < 10)
		rows = 10;
	if (cols < 40)
		cols = 40;
}

static int byte_ready(int ms)
{
	struct pollfd p = { .fd = 0, .events = POLLIN };
	return poll(&p, 1, ms) > 0;
}

static int getkey(void)
{
	unsigned char c;
	int n = 0;

	if (read(0, &c, 1) != 1)
		return K_ESC;
	if (c == '\r' || c == '\n')
		return K_ENTER;
	if (c == 127 || c == 8)
		return K_BKSP;
	if (c != 27)
		return c;
	/* A lone ESC is the Back/Home key; otherwise an escape sequence. */
	if (!byte_ready(50) || read(0, &c, 1) != 1 || (c != '[' && c != 'O'))
		return K_ESC;
	if (read(0, &c, 1) != 1)
		return 0;
	switch (c) {
	case 'A': return K_UP;
	case 'B': return K_DOWN;
	case 'C': return K_RIGHT;
	case 'D': return K_LEFT;
	case 'H': return K_HOME;
	case 'F': return K_END;
	}
	while (c >= '0' && c <= '9') {
		n = n * 10 + c - '0';
		if (!byte_ready(50) || read(0, &c, 1) != 1)
			return 0;
	}
	switch (n) {
	case 5: return K_PGUP;
	case 6: return K_PGDN;
	case 1: case 7: return K_HOME;
	case 4: case 8: return K_END;
	}
	return 0;
}

/* The screen is built in a buffer and written at once: no flicker. */
static char scr[1 << 16];
static size_t scr_len;

static void out(const char *fmt, ...)
{
	va_list ap;
	int n;

	if (scr_len >= sizeof scr)
		return;
	va_start(ap, fmt);
	n = vsnprintf(scr + scr_len, sizeof scr - scr_len, fmt, ap);
	va_end(ap);
	if (n > 0)
		scr_len += (size_t)n < sizeof scr - scr_len ? (size_t)n : sizeof scr - scr_len - 1;
}

static void flush(void)
{
	size_t done = 0;
	ssize_t n;

	while (done < scr_len && (n = write(1, scr + done, scr_len - done)) > 0)
		done += n;
	scr_len = 0;
}

/* Start a frame: cursor home, title bar as deck's (black on the accent). */
static void frame(const char *title, const char *right)
{
	out("\033[?25l\033[H\033[30;43m %-*.*s%s \033[0m\033[K", cols - 2 - (int)strlen(right),
	    cols - 2 - (int)strlen(right), title, right);
}

static void at(int row)
{
	out("\033[%d;1H", row);
}

/* End a line: reset attributes, clear the rest of it. */
static void eol(void)
{
	out("\033[0m\033[K");
}

static char flash[160];                 /* shown once instead of the hints */

static void hints(const char *s)
{
	at(rows);
	if (*flash)
		out(" \033[1;33m%.*s", cols - 2, flash);
	else
		out(" %.*s", cols - 2, s);
	flash[0] = '\0';
	eol();
}

/* Clear from row to the hint line. */
static void clear_rows(int from)
{
	for (; from < rows; from++) {
		at(from);
		eol();
	}
}

static int ci_contains(const char *hay, const char *needle)
{
	size_t n = strlen(needle);

	for (; *hay; hay++)
		if (strncasecmp(hay, needle, n) == 0)
			return 1;
	return n == 0;
}

static long rnd(long n)
{
	return n > 0 ? random() % n : 0;
}

static void message(const char *title, const char *text)
{
	frame(title, "");
	at(3);
	out(" %.*s", cols - 2, text);
	eol();
	clear_rows(4);
	hints("Any key: back");
	flush();
	getkey();
}

/* A line of text with style markers (see wrap): at most width columns; when
 * selected, in reverse video over the whole width, without the markers. */
static void label_out(const char *s, int width, int selected)
{
	int w = 0;

	if (selected)
		out("\033[7m");
	for (; *s && w < width; s++) {
		if (*s == 1 || *s == 2 || *s == 3) {
			if (!selected)
				out(*s == 1 ? "\033[1m" : *s == 3 ? "\033[1;33m" : "\033[0m");
			continue;
		}
		out("%c", *s);
		w += (*s & 0xC0) != 0x80;
	}
	if (selected)
		out("%*s", width - w, "");
}

/*
 * A list to pick from, a line below the title bar (as deck's menus): moves the selection itself and
 * returns K_ENTER (also Right), K_ESC (also Left) or any other key, for the
 * caller to act on. Labels may hold style markers.
 */
static int choose(const char *title, const char *right, char *const *labels, int n,
		  int *sel, int *top, const char *hint)
{
	int list = rows - 3, k, i;

	for (;;) {
		if (*sel >= n)
			*sel = n - 1;
		if (*sel < 0)
			*sel = 0;
		if (*sel < *top)
			*top = *sel;
		if (*sel >= *top + list)
			*top = *sel - list + 1;
		frame(title, right);
		at(2);
		eol();
		for (i = 0; i < list; i++) {
			at(3 + i);
			if (*top + i < n) {
				out(" ");
				label_out(labels[*top + i], cols - 2, *top + i == *sel);
			}
			eol();
		}
		hints(hint);
		flush();
		k = getkey();
		if (k == K_UP)
			(*sel)--;
		else if (k == K_DOWN)
			(*sel)++;
		else if (k == K_PGUP)
			*sel -= list;
		else if (k == K_PGDN)
			*sel += list;
		else if (k == K_HOME)
			*sel = 0;
		else if (k == K_END)
			*sel = n - 1;
		else if (k == K_RIGHT || k == K_ENTER)
			return K_ENTER;
		else if (k == K_LEFT || k == K_ESC)
			return K_ESC;
		else
			return k;
	}
}

/* Type a line (prefilled with buf); Enter keeps it, Back drops it. */
static int line_input(const char *title, const char *prompt, char *buf, size_t n)
{
	int k, i;

	for (;;) {
		int w = cols - 4, len = strlen(buf);

		frame(title, "");
		at(3);
		out(" %s", prompt);
		eol();
		for (i = 0; i < rows - 6; i++) {     /* the text, cut at the width */
			at(5 + i);
			if (i * w <= len)
				out("  \033[1m%.*s%s", w, buf + i * w, len < (i + 1) * w ? "_" : "");
			eol();
		}
		hints("Enter: done   Back: cancel");
		flush();
		k = getkey();
		if (k == K_ESC)
			return 0;
		if (k == K_ENTER)
			return 1;
		if (k == K_BKSP && *buf)
			buf[strlen(buf) - 1] = '\0';
		else if (k >= 32 && k < 127 && strlen(buf) < n - 1) {
			size_t len = strlen(buf);

			buf[len] = k;
			buf[len + 1] = '\0';
		}
	}
}

static int confirm(const char *title, const char *question)
{
	int k;

	frame(title, "");
	at(3);
	out(" %.*s", cols - 2, question);
	eol();
	clear_rows(4);
	hints("y: yes   any other key: no");
	flush();
	k = getkey();
	return k == 'y' || k == 'Y';
}

/* Natural order: "gems-50" before "gems-100", "cr5-10" before "cr11-16". */
static int natcmp(const char *a, const char *b)
{
	while (*a && *b) {
		if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
			char *ea, *eb;
			long x = strtol(a, &ea, 10), y = strtol(b, &eb, 10);

			if (x != y)
				return x < y ? -1 : 1;
			a = ea;
			b = eb;
		} else if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
			return tolower((unsigned char)*a) - tolower((unsigned char)*b);
		} else {
			a++;
			b++;
		}
	}
	return (unsigned char)*a - (unsigned char)*b;
}

/* ---- session prep: the open session's file ----------------------------- */

/*
 * A session is a text file in <data>/sessions, one entry per line: notes as
 * typed, and what the tools add while it is open ("Monster: Goblin",
 * "Encounter: 4 x Goblin; 1 x Bugbear -- Medium ...", "Hoard CR 0-4: ...").
 * "# Heading" lines split it into scenes. It can be edited in nano.
 */
static char session_path[400], session_name[64];

/* Add a line to the open session (tabs and newlines become spaces). */
static void session_add(const char *line)
{
	FILE *f;
	const char *p;

	if (!*session_path)
		return;
	if (!(f = fopen(session_path, "a"))) {
		snprintf(flash, sizeof flash, "Cannot write %s", session_path);
		return;
	}
	for (p = line; *p; p++)
		fputc(*p == '\n' || *p == '\t' || *p == '\r' ? ' ' : *p, f);
	fputc('\n', f);
	fclose(f);
	snprintf(flash, sizeof flash, "Added to %s", session_name);
}

/* ---- data -------------------------------------------------------------- */

struct entry {
	char *name, *summary, *env, *keys;
	double cr;                      /* monsters: CR (-1 none); spells: level; items: 0 */
	long off, len;
};

struct db {
	const char *title, *base, *kind;        /* kind: a session line's label */
	struct entry *e;
	int n;
};

static struct db monsters = { "Monsters", "monsters", "Monster", NULL, 0 };
static struct db spells = { "Spells", "spells", "Spell", NULL, 0 };
static struct db items = { "Items", "items", "Item", NULL, 0 };

static char *slurp(const char *path, long *len)
{
	FILE *f = fopen(path, "rb");
	char *buf = NULL;
	long n;

	if (!f)
		return NULL;
	if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) >= 0 && fseek(f, 0, SEEK_SET) == 0 &&
	    (buf = malloc(n + 1))) {
		if (fread(buf, 1, n, f) != (size_t)n) {
			free(buf);
			buf = NULL;
		} else {
			buf[n] = '\0';
			if (len)
				*len = n;
		}
	}
	fclose(f);
	return buf;
}

static int db_load(struct db *d)
{
	char path[300], *buf, *line, *next;
	int cap = 0;

	if (d->e)
		return d->n;
	snprintf(path, sizeof path, "%s/%s.idx", data_dir, d->base);
	if (!(buf = slurp(path, NULL)))
		return 0;
	for (line = buf; *line; line = next) {
		char *f[7];
		int i;

		next = strchr(line, '\n');
		if (next)
			*next++ = '\0';
		else
			next = line + strlen(line);
		for (i = 0; i < 7; i++) {
			f[i] = line;
			line = strchr(line, '\t');
			if (!line && i < 6)
				break;
			if (line)
				*line++ = '\0';
		}
		if (i < 6)
			continue;
		if (d->n == cap) {
			cap = cap ? cap * 2 : 1024;
			d->e = realloc(d->e, cap * sizeof *d->e);
		}
		d->e[d->n++] = (struct entry){ f[0], f[1], f[3], f[4], atof(f[2]),
					       atol(f[5]), atol(f[6]) };
	}
	return d->n;
}

/* One query word: part of the name, or one of the entry's keys ("cr5",
 * "forest", "wizard", "lvl3"...): its start ("wiz", "attune") while typing,
 * but the whole key when the word has a digit, so that cr1 is not cr10. */
static int word_match(const struct entry *e, const char *w)
{
	const char *k = e->keys;
	size_t n = strlen(w);
	int prefix = strpbrk(w, "0123456789") == NULL;

	if (ci_contains(e->name, w))
		return 1;
	while (*k) {
		size_t len = strcspn(k, " ");

		if ((len == n || (prefix && len > n)) && strncasecmp(k, w, n) == 0)
			return 1;
		k += len;
		while (*k == ' ')
			k++;
	}
	return 0;
}

static int entry_match(const struct entry *e, const char *query)
{
	char w[64];
	const char *q = query;

	while (*q) {
		size_t len;

		while (*q == ' ')
			q++;
		len = strcspn(q, " ");
		if (!len)
			break;
		snprintf(w, sizeof w, "%.*s", (int)(len < sizeof w ? len : sizeof w - 1), q);
		if (!word_match(e, w))
			return 0;
		q += len;
	}
	return 1;
}

/* ---- reading an entry -------------------------------------------------- */

/*
 * Text with style markers, one byte each and zero width:
 * \001 bold, \003 heading (bold, in the accent color), \002 back to normal.
 */
static char **wrapped;
static int nwrapped, capwrapped;

static void add_line(const char *s, size_t n, int style)
{
	char *l = malloc(n + 2), *p = l;

	if (style)
		*p++ = style;
	memcpy(p, s, n);
	p[n] = '\0';
	if (nwrapped == capwrapped) {
		capwrapped = capwrapped ? capwrapped * 2 : 256;
		wrapped = realloc(wrapped, capwrapped * sizeof *wrapped);
	}
	wrapped[nwrapped++] = l;
}

static void free_lines(void)
{
	while (nwrapped)
		free(wrapped[--nwrapped]);
}

/* Visible width: markers and UTF-8 continuation bytes take no column. */
static int is_visible(unsigned char c)
{
	return c >= 32 && (c & 0xC0) != 0x80;
}

static void wrap(const char *s, int width)
{
	int style = 0;

	do {
		const char *p = s, *brk = NULL;
		int w = 0, line_style = style;

		while (*p && w < width) {
			if (*p == 1 || *p == 3)
				style = *p;
			else if (*p == 2)
				style = 0;
			else if (*p == ' ')
				brk = p;
			w += is_visible(*p);
			p++;
		}
		if (*p && *p != ' ' && brk) {   /* back to the last space */
			p = brk;
			style = line_style;
			for (const char *q = s; q < p; q++)
				style = *q == 2 ? 0 : (*q == 1 || *q == 3) ? *q : style;
		}
		add_line(s, p - s, line_style);
		s = p;
		while (*s == ' ')
			s++;
	} while (*s);
}

static void style_out(const char *s)
{
	for (; *s; s++) {
		if (*s == 1)
			out("\033[1m");
		else if (*s == 3)
			out("\033[1;33m");
		else if (*s == 2)
			out("\033[0m");
		else
			out("%c", *s);
	}
}

/* Format paragraphs: "## Head", "**Name.** text", the first line the title. */
static void format_body(char *body, int width)
{
	char *para, *next, buf[8192];
	int first = 1;

	free_lines();
	for (para = body; *para; para = next) {
		next = strchr(para, '\n');
		if (next)
			*next++ = '\0';
		else
			next = para + strlen(para);
		if (first) {
			snprintf(buf, sizeof buf, "\003%s\002", para);
			first = 0;
		} else if (strncmp(para, "## ", 3) == 0) {
			add_line("", 0, 0);
			snprintf(buf, sizeof buf, "\003%s\002", para + 3);
		} else if (strncmp(para, "**", 2) == 0 && strstr(para + 2, ".** ")) {
			char *end = strstr(para + 2, ".** ");

			snprintf(buf, sizeof buf, "\001%.*s.\002 %s", (int)(end - para - 2),
				 para + 2, end + 4);
		} else {
			snprintf(buf, sizeof buf, "%s", para);
		}
		if (*buf)
			wrap(buf, width);
		else
			add_line("", 0, 0);
	}
}

/* Show the wrapped lines; with a session open, "a" adds the line add to it. */
static void pager(const char *title, const char *add)
{
	int top = 0, page = rows - 2, k;

	for (;;) {
		int i, max = nwrapped > page ? nwrapped - page : 0;
		char pos[16];

		if (top > max)
			top = max;
		if (top < 0)
			top = 0;
		pos[0] = '\0';
		if (max)
			snprintf(pos, sizeof pos, "%d%%", top * 100 / max);
		frame(title, pos);
		for (i = 0; i < page; i++) {
			at(2 + i);
			out(" ");
			if (top + i < nwrapped)
				style_out(wrapped[top + i]);
			eol();
		}
		hints(add && *session_path
		      ? "Up/Down scroll   Space/PgDn page   a: add to session   Back: return"
		      : "Up/Down scroll   Space/PgDn page   Back: return");
		flush();
		k = getkey();
		if (k == K_ESC || k == K_LEFT || k == 'q')
			break;
		if (k == 'a' && add)
			session_add(add);
		if (k == K_UP)
			top--;
		else if (k == K_DOWN || k == K_ENTER)
			top++;
		else if (k == K_PGUP || k == 'b')
			top -= page - 1;
		else if (k == K_PGDN || k == ' ')
			top += page - 1;
		else if (k == K_HOME)
			top = 0;
		else if (k == K_END)
			top = max;
	}
	free_lines();
}

static void view(struct db *d, int i)
{
	char path[300], *body;
	FILE *f;

	snprintf(path, sizeof path, "%s/%s.txt", data_dir, d->base);
	if (!(f = fopen(path, "rb")) || !(body = calloc(1, d->e[i].len + 1))) {
		if (f)
			fclose(f);
		message(d->title, "Cannot read the entry's text.");
		return;
	}
	if (fseek(f, d->e[i].off, SEEK_SET) != 0 || fread(body, 1, d->e[i].len, f) != (size_t)d->e[i].len)
		body[0] = '\0';
	fclose(f);
	char add[200];

	format_body(body, cols - 2);
	free(body);
	snprintf(add, sizeof add, "%s: %s", d->kind, d->e[i].name);
	pager(d->e[i].name, add);
}

/* ---- search ------------------------------------------------------------ */

static void search(struct db *d)
{
	char query[64] = "";
	int *hits = NULL, nhits = 0, sel = 0, top = 0, dirty = 1, k;
	int list = rows - 3, namew = cols / 2 - 6;

	if (!db_load(d)) {
		message(d->title, "No data in the data folder: run `make ttrpg` on the computer.");
		return;
	}
	if (namew > 36)
		namew = 36;
	hits = malloc(d->n * sizeof *hits);
	for (;;) {
		char count[32];
		int i;

		if (dirty) {
			nhits = 0;
			for (i = 0; i < d->n; i++)
				if (entry_match(&d->e[i], query))
					hits[nhits++] = i;
			sel = top = 0;
			dirty = 0;
		}
		if (sel >= nhits)
			sel = nhits - 1;
		if (sel < 0)
			sel = 0;
		if (sel < top)
			top = sel;
		if (sel >= top + list)
			top = sel - list + 1;
		snprintf(count, sizeof count, "%d of %d", nhits, d->n);
		frame(d->title, count);
		at(2);
		out(" Search: \033[1m%s\033[0m_", query);
		eol();
		for (i = 0; i < list; i++) {
			at(3 + i);
			if (top + i < nhits) {
				const struct entry *e = &d->e[hits[top + i]];

				out("%s %-*.*s \033[2m%.*s", top + i == sel ? "\033[7m" : "", namew, namew,
				    e->name, cols - namew - 3, e->summary);
			}
			eol();
		}
		hints(d == &monsters
		      ? "Type: name, cr5, cr1/2, dragon, forest, undead...   Enter: open   Back: return"
		      : d == &spells
		      ? "Type: name, lvl3, cantrip, wizard, ritual...   Enter: open   Back: return"
		      : "Type: name, rare, wondrous, potion, weapon, attunement, mundane...   Enter: open   Back: return");
		flush();
		k = getkey();
		if (k == K_ESC || k == K_LEFT)
			break;
		else if (k == K_UP)
			sel--;
		else if (k == K_DOWN)
			sel++;
		else if (k == K_PGUP)
			sel -= list;
		else if (k == K_PGDN)
			sel += list;
		else if ((k == K_ENTER || k == K_RIGHT) && nhits)
			view(d, hits[sel]);
		else if (k == K_BKSP && *query) {
			query[strlen(query) - 1] = '\0';
			dirty = 1;
		} else if (k >= 32 && k < 127 && strlen(query) < sizeof query - 1) {
			size_t n = strlen(query);

			query[n] = tolower(k);
			query[n + 1] = '\0';
			dirty = 1;
		}
	}
	free(hits);
}

/* ---- dice -------------------------------------------------------------- */

/*
 * Roll an expression: terms joined by + or -, each a number or [N]dS
 * (S may be %) with an optional kh/kl/k N (keep highest/lowest), or "adv"
 * and "dis" (2d20, keep the higher / lower). The rolls go to det.
 * Returns 0 on a syntax error.
 */
static int roll_expr(const char *s, long *total, char *det, size_t dn)
{
	size_t dl = 0;
	int sign = 1, terms = 0;

	*total = 0;
	det[0] = '\0';
	for (;;) {
		long n = -1, sides = 0, keep = 0, v[100], sum = 0;
		int high = 1, i, j;

		while (*s == ' ')
			s++;
		if (!strncasecmp(s, "adv", 3) || !strncasecmp(s, "dis", 3)) {
			n = 2, sides = 20, keep = 1, high = tolower(*s) == 'a';
			s += 3;
		} else {
			if (isdigit((unsigned char)*s))
				n = strtol(s, (char **)&s, 10);
			if (tolower(*s) == 'd') {
				s++;
				if (*s == '%')
					sides = 100, s++;
				else if (isdigit((unsigned char)*s))
					sides = strtol(s, (char **)&s, 10);
				else
					return 0;
				if (n < 0)
					n = 1;
				if (tolower(*s) == 'k') {
					s++;
					if (tolower(*s) == 'h' || tolower(*s) == 'l')
						high = tolower(*s++) == 'h';
					keep = isdigit((unsigned char)*s) ? strtol(s, (char **)&s, 10) : 1;
				}
			} else if (n < 0) {
				return 0;
			}
		}
		if (sides) {
			if (n < 1 || n > 100 || sides < 1 || sides > 1000)
				return 0;
			if (keep <= 0 || keep > n)
				keep = n;
			for (i = 0; i < n; i++)
				v[i] = 1 + rnd(sides);
			dl += snprintf(det + dl, dl < dn ? dn - dl : 0, "%s[", terms ? (sign > 0 ? " + " : " - ") : sign < 0 ? "-" : "");
			for (i = 0; i < n; i++) {
				/* Kept if fewer than `keep` dice beat it (ties: earlier first). */
				int better = 0;

				for (j = 0; j < n; j++)
					if (high ? v[j] > v[i] || (v[j] == v[i] && j < i)
						 : v[j] < v[i] || (v[j] == v[i] && j < i))
						better++;
				if (better < keep)
					sum += v[i];
				if (dl < dn)
					dl += snprintf(det + dl, dn - dl, better < keep ? "%s%ld" : "%s(%ld)",
						       i ? "," : "", v[i]);
			}
			if (dl < dn)
				dl += snprintf(det + dl, dn - dl, "]");
		} else {
			sum = n;
			if (dl < dn)
				dl += snprintf(det + dl, dn - dl, "%s%ld", terms ? (sign > 0 ? " + " : " - ") : sign < 0 ? "-" : "", n);
		}
		*total += sign * sum;
		terms++;
		while (*s == ' ')
			s++;
		if (*s == '+')
			sign = 1;
		else if (*s == '-')
			sign = -1;
		else
			return *s == '\0';
		s++;
	}
}

#define HIST 64

/* Digits 3x5, drawn with blocks of the accent color: no font needs them. */
static const char *const big[11][5] = {
	{ "###", "# #", "# #", "# #", "###" }, { " # ", "## ", " # ", " # ", "###" },
	{ "###", "  #", "###", "#  ", "###" }, { "###", "  #", "###", "  #", "###" },
	{ "# #", "# #", "###", "  #", "  #" }, { "###", "#  ", "###", "  #", "###" },
	{ "###", "#  ", "###", "# #", "###" }, { "###", "  #", "  #", "  #", "  #" },
	{ "###", "# #", "###", "# #", "###" }, { "###", "# #", "###", "  #", "###" },
	{ "   ", "   ", "###", "   ", "   " },
};

/* The last roll in a box over the history: the roll, its total big, the dice. */
static void roll_box(const char *expr, long total, const char *det)
{
	char num[24];
	int len = snprintf(num, sizeof num, "%ld", total), w, top = 6, r, i, x;
	int dl = strlen(det), inner;

	w = len * 8 + 6;
	if (w < dl + 6)
		w = dl + 6;
	if (w < 34)
		w = 34;
	if (w > cols - 4)
		w = cols - 4;
	inner = w - 4;
	x = 3;
#define ROW(r) out("\033[%d;%dH\033[7m \033[0m ", top + (r), x)
#define END() out(" \033[7m \033[0m")
	out("\033[%d;%dH\033[7m%*s\033[0m", top, x, w, "");
	for (r = 1; r <= 10; r++) {
		ROW(r);
		if (r == 2) {
			out("\033[1m%-*.*s\033[0m", inner, inner, expr);
		} else if (r >= 4 && r <= 8) {
			int pad = (inner - (len * 8 - 2)) / 2, used = 0;

			out("%*s", pad, "");
			used = pad;
			for (i = 0; i < len; i++) {
				const char *row = big[num[i] == '-' ? 10 : num[i] - '0'][r - 4];

				for (const char *c = row; *c; c++)
					out(*c == '#' ? "\033[43m  \033[0m" : "  ");
				used += 6;
				if (i + 1 < len) {
					out("  ");
					used += 2;
				}
			}
			out("%*s", inner - used, "");
		} else if (r == 10) {
			out("%-*.*s", inner, inner, det);
		} else {
			out("%*s", inner, "");
		}
		END();
	}
	out("\033[%d;%dH\033[7m%*s\033[0m", top + 11, x, w, "");
#undef ROW
#undef END
}

static void dice(void)
{
	static char hist[HIST][192];
	static int nhist;
	static char last[64] = "d20";
	char input[64] = "", box_expr[64] = "", box_det[128] = "";
	long box_total = 0;
	int k, i, box = 0;

	for (;;) {
		frame("Dice", "");
		at(2);
		out(" Roll: \033[1m%s\033[0m_", input);
		eol();
		at(3);
		out("\033[2m d20+5   2d6+3   4d6kh3   adv+7   dis   d%%   8d6     Enter alone: %s again", last);
		eol();
		at(4);
		eol();
		for (i = 0; i < rows - 5; i++) {        /* the newest marked, in the accent */
			at(5 + i);
			if (i == 0 && i < nhist) {
				out("\033[1;33m>");
				for (const char *c = hist[i]; *c; c++)
					if (*c != 1 && *c != 2)
						out("%c", *c);
			} else if (i < nhist) {
				out(" ");
				style_out(hist[i]);
			}
			eol();
		}
		if (box)
			roll_box(box_expr, box_total, box_det);
		hints(box ? "Any key: close" : "Type a roll, Enter   Back: return");
		flush();
		k = getkey();
		if (box) {                      /* a key closes the box; typing goes on */
			box = 0;
			if (k == K_ENTER || k == K_ESC || k == K_LEFT || k == ' ')
				continue;
		}
		if (k == K_ESC || k == K_LEFT)
			return;
		if (k == K_BKSP && *input) {
			input[strlen(input) - 1] = '\0';
		} else if (k >= 32 && k < 127 && strlen(input) < sizeof input - 1) {
			size_t n = strlen(input);

			input[n] = k;
			input[n + 1] = '\0';
		} else if (k == K_ENTER) {
			char det[128];
			const char *expr = *input ? input : last;
			long total;

			memmove(hist[1], hist[0], sizeof hist[0] * (HIST - 1));
			if (roll_expr(expr, &total, det, sizeof det)) {
				snprintf(hist[0], sizeof hist[0], " %-12.12s \001%5ld\002   %.*s", expr, total, cols - 24, det);
				snprintf(box_expr, sizeof box_expr, "%s", expr);
				snprintf(box_det, sizeof box_det, "%s", det);
				box_total = total;
				box = 1;
				if (expr != last)       /* only good rolls repeat */
					snprintf(last, sizeof last, "%s", expr);
			} else {
				snprintf(hist[0], sizeof hist[0], " %-12.12s     ?   not a roll (try 2d6+3)", expr);
			}
			if (nhist < HIST)
				nhist++;
			input[0] = '\0';
		}
	}
}

/* ---- random tables ----------------------------------------------------- */

static int table_roll(const char *name, char *res, size_t rn, int depth);

/* Weight of a table line, and where its text starts ("3x ", "1-4 ", "12. "). */
static int line_weight(const char *l, const char **text)
{
	const char *p = l;
	long lo, hi;

	*text = l;
	if (!isdigit((unsigned char)*p))
		return 1;
	lo = strtol(p, (char **)&p, 10);
	if (*p == 'x' && p[1] == ' ') {
		*text = p + 2;
		return lo > 0 ? lo : 1;
	}
	hi = lo;
	if (*p == '-' && isdigit((unsigned char)p[1])) {
		hi = strtol(p + 1, (char **)&p, 10);
		if (hi == 0)                    /* "91-00" */
			hi = 100;
	} else if (!(*p == '.' || *p == ')' || *p == ':' || *p == '|' || *p == '\t')) {
		return 1;                       /* "3 goblins": text */
	}
	while (*p == '.' || *p == ')' || *p == ':' || *p == '|' || *p == ' ' || *p == '\t')
		p++;
	*text = p;
	return hi >= lo ? hi - lo + 1 : 1;
}

/* Append to res (size rn) at n; returns the new end, never past the buffer. */
static size_t append(char *res, size_t rn, size_t n, const char *fmt, ...)
{
	va_list ap;
	int k;

	if (n + 1 >= rn)
		return n;
	va_start(ap, fmt);
	k = vsnprintf(res + n, rn - n, fmt, ap);
	va_end(ap);
	if (k < 0)
		return n;
	return n + k < rn ? n + k : rn - 1;
}

/* {2d6*gems-10}: roll the count, then that many times on the table; the
 * same result again reads "x2". Returns 0 if the table does not exist. */
static int roll_many(const char *count, const char *table, char *res, size_t rn, int depth)
{
	char det[128], one[1024], *seen[50];
	int times[50], ns = 0, i, j;
	long n;
	size_t len = 0;

	if (!roll_expr(count, &n, det, sizeof det))
		return 0;
	res[0] = '\0';
	for (i = 0; i < n && i < 50; i++) {
		if (!table_roll(table, one, sizeof one, depth))
			return 0;
		for (j = 0; j < ns && strcmp(seen[j], one) != 0; j++)
			;
		if (j < ns) {
			times[j]++;
		} else {
			seen[ns] = strdup(one);
			times[ns++] = 1;
		}
	}
	for (j = 0; j < ns; j++) {
		len = append(res, rn, len, "%s%s", j ? ", " : "", seen[j]);
		if (times[j] > 1)
			len = append(res, rn, len, " x%d", times[j]);
		free(seen[j]);
	}
	if (!ns)
		append(res, rn, 0, "none");
	return 1;
}

/* Copy text to res, rolling {dice}, {tables} and {dice*table}. */
static void expand(const char *t, char *res, size_t rn, int depth)
{
	size_t n = 0;

	res[0] = '\0';
	while (*t && n + 1 < rn) {
		const char *end;

		if (*t == '{' && (end = strchr(t, '}'))) {
			char inner[64], det[128], sub[2048], *star;
			long total;

			snprintf(inner, sizeof inner, "%.*s", (int)(end - t - 1), t + 1);
			star = strchr(inner, '*');
			if (star && depth < 4) {
				*star = '\0';
				if (roll_many(inner, star + 1, sub, sizeof sub, depth + 1))
					n = append(res, rn, n, "%s", sub);
				else
					n = append(res, rn, n, "{%s*%s}", inner, star + 1);
			} else if (roll_expr(inner, &total, det, sizeof det)) {
				n = append(res, rn, n, "%ld", total);
			} else if (depth < 4 && table_roll(inner, sub, sizeof sub, depth + 1)) {
				n = append(res, rn, n, "%s", sub);
			} else {
				n = append(res, rn, n, "{%s}", inner);
			}
			t = end + 1;
		} else {
			res[n++] = *t++;
			res[n] = '\0';
		}
	}
}

static int table_roll(const char *name, char *res, size_t rn, int depth)
{
	char path[400], *buf, *l, *next, *pick = NULL;
	long total = 0;

	snprintf(path, sizeof path, "%s/tables/%s.txt", data_dir, name);
	if (!(buf = slurp(path, NULL)))
		return 0;
	for (l = buf; *l; l = next) {
		const char *text;
		int w;

		next = l + strcspn(l, "\n");
		if (*next)
			*next++ = '\0';
		l[strcspn(l, "\r")] = '\0';
		while (*l == ' ' || *l == '\t')
			l++;
		if (!*l || *l == '#')
			continue;
		w = line_weight(l, &text);
		total += w;
		if (rnd(total) < w)             /* weighted reservoir: one pass */
			pick = (char *)text;
	}
	if (pick)
		expand(pick, res, rn, depth);
	free(buf);
	return pick != NULL;
}

static int cmp_str(const void *a, const void *b)
{
	return strcasecmp(*(char *const *)a, *(char *const *)b);
}

static void table_screen(const char *name, const char *title)
{
	char res[4096], line[4200];
	int k, roll = 1, rolled = 0;

	free_lines();
	for (;;) {
		int i, n = nwrapped;

		if (roll && (rolled = table_roll(name, res, sizeof res, 0))) {
			/* Newest roll on top: wrap it, then move it before the older ones. */
			snprintf(line, sizeof line, "\001%s\002", res);
			wrap(line, cols - 4);
			add_line("", 0, 0);
			char **fresh = malloc((nwrapped - n) * sizeof *fresh);
			memcpy(fresh, wrapped + n, (nwrapped - n) * sizeof *fresh);
			memmove(wrapped + (nwrapped - n), wrapped, n * sizeof *wrapped);
			memcpy(wrapped, fresh, (nwrapped - n) * sizeof *fresh);
			free(fresh);
			for (i = nwrapped - n; i < nwrapped; i++)     /* older: plain */
				if (wrapped[i][0] == 1)        /* plain: drop the marker */
					memmove(wrapped[i], wrapped[i] + 1, strlen(wrapped[i]));
			while (nwrapped > 200)
				free(wrapped[--nwrapped]);
		}
		roll = 0;
		frame(title, "");
		for (i = 0; i < rows - 2; i++) {
			at(2 + i);
			out("  ");
			if (i < nwrapped)
				style_out(wrapped[i]);
			eol();
		}
		hints(*session_path ? "Enter: roll again   a: add this roll to session   Back: return"
				    : "Enter: roll again   Back: return");
		flush();
		k = getkey();
		if (k == K_ESC || k == K_LEFT)
			break;
		if (k == K_ENTER || k == ' ' || k == 'r')
			roll = 1;
		else if (k == 'a' && rolled) {
			snprintf(line, sizeof line, "%s: %s", title, res);
			session_add(line);
		}
	}
	free_lines();
}

/*
 * Tables are grouped by the word before the first "-": gems-10, gems-50...
 * under "Gems". A group of one is listed by itself ("Tavern rumor").
 */
static const char *const group_names[][2] = {
	{ "art", "Art objects" }, { "dungeon", "Dungeon" }, { "gems", "Gems" },
	{ "hoard", "Hoard" }, { "individual", "Individual treasure" },
	{ "magic", "Magic items" }, { "npc", "NPCs" },
};
static const char *const rarities[] = { "common", "uncommon", "rare", "very-rare", "legendary" };

/* "weather-pattern" -> "Weather pattern" */
static void pretty(const char *s, char *buf, size_t n)
{
	size_t i;

	for (i = 0; s[i] && i + 1 < n; i++)
		buf[i] = s[i] == '-' ? ' ' : i == 0 ? toupper((unsigned char)s[i]) : s[i];
	buf[i] = '\0';
}

static size_t group_len(const char *name)
{
	return strcspn(name, "-");
}

static int rarity(const char *name)
{
	const char *p = strstr(name, "item-");
	size_t i;

	for (i = 0; p && i < sizeof rarities / sizeof *rarities; i++)
		if (strcmp(p + 5, rarities[i]) == 0)
			return i;
	return -1;
}

/* By group, then magic items by rarity before Tables A-I, then naturally. */
static int table_cmp(const void *pa, const void *pb)
{
	const char *a = *(char *const *)pa, *b = *(char *const *)pb;
	size_t la = group_len(a), lb = group_len(b);
	int c = strncasecmp(a, b, la < lb ? la : lb), ra, rb;

	if (c || la != lb)
		return c ? c : la < lb ? -1 : 1;
	ra = rarity(a);
	rb = rarity(b);
	if (ra != rb)
		return ra < 0 ? 1 : rb < 0 ? -1 : ra - rb;
	return natcmp(a, b);
}

/* A table's name inside its group: hoard-cr5-10 "CR 5-10", gems-100 "100 gp",
 * magic-item-table-a "Table A", npc "Complete"... */
static void member_name(const char *name, char *buf, size_t n)
{
	const char *s = name + group_len(name);
	char tmp[128];

	s += *s == '-';
	if (strncmp(s, "item-", 5) == 0)
		s += 5;
	if (!*s)
		snprintf(buf, n, "Complete");
	else if (strspn(s, "0123456789") == strlen(s))
		snprintf(buf, n, "%s gp", s);
	else if (s[0] == 'c' && s[1] == 'r' && isdigit((unsigned char)s[2]))
		snprintf(buf, n, "CR %s%s", s + 2, strchr(s, '-') ? "" : "+");
	else if (strncmp(s, "table-", 6) == 0 && s[6] && !s[7])
		snprintf(buf, n, "Table %c", toupper((unsigned char)s[6]));
	else {
		pretty(s, tmp, sizeof tmp);
		snprintf(buf, n, "%s", tmp);
	}
}

static void group_title(const char *name, size_t len, char *buf, size_t n)
{
	size_t i;
	char key[64];

	snprintf(key, sizeof key, "%.*s", (int)len, name);
	for (i = 0; i < sizeof group_names / sizeof *group_names; i++)
		if (strcmp(key, group_names[i][0]) == 0) {
			snprintf(buf, n, "%s", group_names[i][1]);
			return;
		}
	pretty(key, buf, n);
}

/* The tables of one group: names[first..first+count). */
static void table_group(char **names, int first, int count, const char *gtitle)
{
	char **labels = malloc(count * sizeof *labels), buf[128], title[200];
	int sel = 0, top = 0, i;

	for (i = 0; i < count; i++) {
		member_name(names[first + i], buf, sizeof buf);
		labels[i] = strdup(buf);
	}
	while (choose(gtitle, "", labels, count, &sel, &top, "Enter: roll   Back: return") != K_ESC)
		if (count) {
			snprintf(title, sizeof title, "%s - %s", gtitle, labels[sel]);
			table_screen(names[first + sel], title);
		}
	for (i = 0; i < count; i++)
		free(labels[i]);
	free(labels);
}

static void tables(void)
{
	char path[300], **names = NULL, **labels = NULL, buf[128];
	int n = 0, ng = 0, *gfirst = NULL, *gcount = NULL, sel = 0, top = 0, k, i;
	struct dirent *de;
	DIR *d;

	snprintf(path, sizeof path, "%s/tables", data_dir);
	if ((d = opendir(path))) {
		while ((de = readdir(d))) {
			size_t len = strlen(de->d_name);

			/* "_name": a part other tables roll on, not listed. */
			if (len > 4 && strcmp(de->d_name + len - 4, ".txt") == 0 && de->d_name[0] != '_') {
				names = realloc(names, (n + 1) * sizeof *names);
				names[n++] = strndup(de->d_name, len - 4);
			}
		}
		closedir(d);
	}
	if (!n) {
		message("Tables", "No tables yet: put <name>.txt files, one entry per line, in the tables folder.");
		return;
	}
	qsort(names, n, sizeof *names, table_cmp);
	for (i = 0; i < n; i++) {
		size_t len = group_len(names[i]);

		if (ng && group_len(names[gfirst[ng - 1]]) == len &&
		    strncmp(names[gfirst[ng - 1]], names[i], len) == 0) {
			gcount[ng - 1]++;
			continue;
		}
		gfirst = realloc(gfirst, (ng + 1) * sizeof *gfirst);
		gcount = realloc(gcount, (ng + 1) * sizeof *gcount);
		gfirst[ng] = i;
		gcount[ng++] = 1;
	}
	labels = malloc(ng * sizeof *labels);
	for (i = 0; i < ng; i++) {
		if (gcount[i] > 1)
			group_title(names[gfirst[i]], group_len(names[gfirst[i]]), buf, sizeof buf);
		else
			pretty(names[gfirst[i]], buf, sizeof buf);
		labels[i] = malloc(strlen(buf) + 8);
		sprintf(labels[i], gcount[i] > 1 ? "%s  ..." : "%s", buf);
	}
	while ((k = choose("Tables", "", labels, ng, &sel, &top, "Enter: open   Back: return")) != K_ESC) {
		if (k != K_ENTER)
			continue;
		group_title(names[gfirst[sel]], group_len(names[gfirst[sel]]), buf, sizeof buf);
		if (gcount[sel] > 1)
			table_group(names, gfirst[sel], gcount[sel], buf);
		else {
			pretty(names[gfirst[sel]], buf, sizeof buf);
			table_screen(names[gfirst[sel]], buf);
		}
	}
	for (i = 0; i < n; i++)
		free(names[i]);
	for (i = 0; i < ng; i++)
		free(labels[i]);
	free(names);
	free(labels);
	free(gfirst);
	free(gcount);
}

/* ---- encounters (DMG 2014 budget) -------------------------------------- */

static const int thresholds[20][4] = {       /* per character: easy..deadly */
	{ 25, 50, 75, 100 }, { 50, 100, 150, 200 }, { 75, 150, 225, 400 },
	{ 125, 250, 375, 500 }, { 250, 500, 750, 1100 }, { 300, 600, 900, 1400 },
	{ 350, 750, 1100, 1700 }, { 450, 900, 1400, 2100 }, { 550, 1100, 1600, 2400 },
	{ 600, 1200, 1900, 2800 }, { 800, 1600, 2400, 3600 }, { 1000, 2000, 3000, 4500 },
	{ 1100, 2200, 3400, 5100 }, { 1250, 2500, 3800, 5700 }, { 1400, 2800, 4300, 6400 },
	{ 1600, 3200, 4800, 7200 }, { 2000, 3900, 5900, 8800 }, { 2100, 4200, 6300, 9500 },
	{ 2400, 4900, 7300, 10900 }, { 2800, 5700, 8500, 12700 },
};
static const char *const difficulty[] = { "Easy", "Medium", "Hard", "Deadly" };

static long cr_xp(double cr)
{
	static const long xp[] = { 10, 200, 450, 700, 1100, 1800, 2300, 2900, 3900, 5000, 5900,
				   7200, 8400, 10000, 11500, 13000, 15000, 18000, 20000, 22000,
				   25000, 33000, 41000, 50000, 62000, 75000, 90000, 105000,
				   120000, 135000, 155000 };

	if (cr < 0)
		return 0;
	if (cr > 0 && cr < 1)
		return cr < 0.2 ? 25 : cr < 0.4 ? 50 : 100;
	return cr <= 30 ? xp[(int)cr] : 0;
}

static const char *cr_text(double cr, char *buf, size_t n)
{
	if (cr > 0 && cr < 1)
		snprintf(buf, n, "1/%d", (int)(1 / cr + 0.5));
	else
		snprintf(buf, n, "%g", cr);
	return buf;
}

/* The DMG's multiplier for a number of monsters, shifted for small/large parties. */
static double multiplier(int count, int party)
{
	static const double m[] = { 0.5, 1, 1.5, 2, 2.5, 3, 4, 5 };
	int i = count <= 1 ? 1 : count == 2 ? 2 : count <= 6 ? 3 : count <= 10 ? 4 : count <= 14 ? 5 : 6;

	if (party < 3)
		i++;
	else if (party >= 6)
		i--;
	return m[i];
}

static int env_match(const char *env, const char *want)
{
	size_t n = strlen(want);

	if (!*want)
		return 1;
	for (const char *p = env; *p; ) {
		size_t len = strcspn(p, ",");

		if (len == n && strncmp(p, want, n) == 0)
			return 1;
		p += len + (p[len] == ',');
	}
	return 0;
}

struct group { int monster, count; };

static void encounter(void)
{
	static int party = 4, level = 3, diff = 1, envi;
	static struct group g[2];
	static int ngroups;
	char *envs[64];
	static long total;
	static double adj;
	static char rolled_for[120];            /* the settings it was rolled with */
	int nenvs = 1, focus = 0, k, i, j;
	long lo, hi;

	if (!db_load(&monsters)) {
		message("Encounter", "No monster data: run `make ttrpg` on the computer.");
		return;
	}
	envs[0] = "any";
	for (i = 0; i < monsters.n; i++)
		for (const char *p = monsters.e[i].env; *p; ) {
			size_t len = strcspn(p, ",");

			for (j = 1; j < nenvs; j++)
				if (strlen(envs[j]) == len && strncmp(envs[j], p, len) == 0)
					break;
			if (j == nenvs && nenvs < 64)
				envs[nenvs++] = strndup(p, len);
			p += len + (p[len] == ',');
		}
	qsort(envs + 1, nenvs - 1, sizeof *envs, cmp_str);
	if (envi >= nenvs)
		envi = 0;

	for (;;) {
		char crb[8], line[160];
		const int nfields = 5;          /* 4 settings, then "Roll" */

		lo = (long)thresholds[level - 1][diff] * party;
		hi = diff < 3 ? (long)thresholds[level - 1][diff + 1] * party : lo * 3 / 2;
		frame("Encounter", "");
		for (i = 0; i < nfields; i++) {
			at(2 + i);
			out("%s", focus == i ? "\033[7m" : "");
			switch (i) {
			case 0: out(" Party size    < %d >", party); break;
			case 1: out(" Level         < %d >", level); break;
			case 2: out(" Difficulty    < %s >", difficulty[diff]); break;
			case 3: out(" Environment   < %s >", envs[envi]); break;
			case 4: out(" [ Roll an encounter ]"); break;
			}
			if (i == 2) {
				out("\033[0m\033[2m   %ld-%ld XP adjusted", lo, hi - 1);
			}
			eol();
		}
		at(2 + nfields);
		eol();
		for (i = 0; i < 2; i++) {
			at(3 + nfields + i);
			if (i < ngroups) {
				const struct entry *e = &monsters.e[g[i].monster];

				snprintf(line, sizeof line, " %2d x %-32.32s CR %-4s %6ld XP each",
					 g[i].count, e->name, cr_text(e->cr, crb, sizeof crb), cr_xp(e->cr));
				out("%s%.*s", focus == nfields + i ? "\033[7m" : "", cols - 1, line);
			}
			eol();
		}
		at(5 + nfields);
		if (ngroups)
			out("\033[2m %ld XP, adjusted %.0f   (Enter on a monster: its statblock)", total, adj);
		eol();
		clear_rows(6 + nfields);
		hints(*session_path && ngroups
		      ? "Up/Down: choose   Left/Right: change   Enter: roll   a: add to session   Back: return"
		      : "Up/Down: choose   Left/Right: change   Enter: roll   Back: return");
		flush();
		k = getkey();
		if (k == K_ESC)
			break;
		if (k == 'a' && ngroups) {
			char add[400];
			size_t n = append(add, sizeof add, 0, "Encounter: ");

			for (i = 0; i < ngroups; i++)
				n = append(add, sizeof add, n, "%s%d x %s", i ? "; " : "", g[i].count,
					   monsters.e[g[i].monster].name);
			append(add, sizeof add, n, " -- %s", rolled_for);
			session_add(add);
			continue;
		}
		if (k == K_UP && focus > 0)
			focus--;
		else if (k == K_DOWN && focus < nfields - 1 + ngroups)
			focus++;
		else if ((k == K_LEFT || k == K_RIGHT) && focus < 4) {
			int d = k == K_RIGHT ? 1 : -1;

			if (focus == 0)
				party = party + d < 1 ? 1 : party + d > 10 ? 10 : party + d;
			else if (focus == 1)
				level = level + d < 1 ? 1 : level + d > 20 ? 20 : level + d;
			else if (focus == 2)
				diff = (diff + d + 4) % 4;
			else
				envi = (envi + d + nenvs) % nenvs;
		} else if (k == K_LEFT) {
			break;
		} else if (k == K_ENTER && focus >= nfields) {
			view(&monsters, g[focus - nfields].monster);
		} else if (k == K_ENTER || k == 'r') {
			/* Candidates: from the monster books (not the adventures' named
			 * characters), one per name, in the environment, small enough alone. */
			int *c = malloc(monsters.n * sizeof *c), nc = 0, tries;
			const char *want = envi ? envs[envi] : "";

			for (i = 0; i < monsters.n; i++) {
				const struct entry *e = &monsters.e[i];

				if (i && strcmp(e->name, monsters.e[i - 1].name) == 0)
					continue;
				if (cr_xp(e->cr) && cr_xp(e->cr) * multiplier(1, party) < hi &&
				    env_match(e->env, want) && word_match(e, "bestiary"))
					c[nc++] = i;
			}
			ngroups = 0;
			for (tries = 0; nc && tries < 5000 && !ngroups; tries++) {
				struct group t[2] = { { c[rnd(nc)], 1 + (int)rnd(rnd(3) ? 4 : 8) }, { 0, 0 } };
				int n = 1, count;

				if (rnd(3) == 0) {      /* a second, weaker kind */
					t[1].monster = c[rnd(nc)];
					t[1].count = 1 + (int)rnd(4);
					if (monsters.e[t[1].monster].cr <= monsters.e[t[0].monster].cr &&
					    t[1].monster != t[0].monster)
						n = 2;
				}
				total = 0;
				count = 0;
				for (i = 0; i < n; i++) {
					total += cr_xp(monsters.e[t[i].monster].cr) * t[i].count;
					count += t[i].count;
				}
				adj = total * multiplier(count, party);
				if (adj >= lo && adj < hi) {
					memcpy(g, t, sizeof g);
					ngroups = n;
					snprintf(rolled_for, sizeof rolled_for,
						 "%s for %d x level %d%s%s: %ld XP, adjusted %.0f",
						 difficulty[diff], party, level, envi ? ", " : "",
						 envi ? envs[envi] : "", total, adj);
				}
			}
			free(c);
			if (!ngroups)
				message("Encounter", "Nothing fits: try another environment or difficulty.");
			focus = 4;
		}
	}
	for (i = 1; i < nenvs; i++)
		free(envs[i]);
}

/* ---- session prep ------------------------------------------------------ */

static int db_find(struct db *d, const char *name)
{
	int i;

	if (!db_load(d))
		return -1;
	for (i = 0; i < d->n; i++)
		if (strcasecmp(d->e[i].name, name) == 0)
			return i;
	return -1;
}

/* Hand the terminal to nano for the file, then take it back. */
static void run_nano(const char *path)
{
	pid_t pid;

	out("\033[0m\033[2J\033[H\033[?25h");
	flush();
	tcsetattr(0, TCSANOW, &saved_tty);
	if ((pid = fork()) == 0) {
		execlp("nano", "nano", path, (char *)NULL);
		_exit(127);
	}
	if (pid > 0)
		waitpid(pid, NULL, 0);
	raw_mode();
	out("\033[2J");
}

/* "Encounter: 4 x Goblin; 1 x Bugbear -- ...": pick a monster, read it. */
static void open_encounter(const char *text)
{
	char buf[400], *labels[8], *p, *end;
	int n = 0, sel = 0, top = 0;

	snprintf(buf, sizeof buf, "%s", text);
	if ((end = strstr(buf, " -- ")))
		*end = '\0';
	for (p = strtok(buf, ";"); p && n < 8; p = strtok(NULL, ";"))
		labels[n++] = p + strspn(p, " ");
	while (n && choose("Encounter", "", labels, n, &sel, &top, "Enter: statblock   Back: return") == K_ENTER) {
		const char *name = strstr(labels[sel], " x ");
		int m = db_find(&monsters, name ? name + 3 : labels[sel]);

		if (m >= 0)
			view(&monsters, m);
		else
			message("Encounter", "Not in the monster data.");
	}
}

/* A session line's label ("Monster: ", "Hook: "): its ": ", or NULL when
 * the line has none in its first 40 columns (then a colon is just text). */
static const char *label_end(const char *l)
{
	const char *colon = strstr(l, ": ");

	return colon && colon - l <= 40 ? colon : NULL;
}

/* Enter on a session line: what it refers to, or the whole line. */
static void open_line(const char *l)
{
	static struct db *const dbs[] = { &monsters, &spells, &items };
	const char *colon = l[0] == '#' ? NULL : label_end(l);
	char buf[4200];
	size_t i;

	if (colon) {
		for (i = 0; i < 3; i++)
			if (strncmp(l, dbs[i]->kind, colon - l) == 0 && !dbs[i]->kind[colon - l]) {
				int e = db_find(dbs[i], colon + 2);

				if (e >= 0)
					view(dbs[i], e);
				else
					message(session_name, "Not in the data.");
				return;
			}
		if (strncmp(l, "Encounter: ", 11) == 0) {
			open_encounter(l + 11);
			return;
		}
		snprintf(buf, sizeof buf, "\003%.*s\002", (int)(colon - l), l);
		free_lines();
		wrap(buf, cols - 2);
		add_line("", 0, 0);
		snprintf(buf, sizeof buf, "%s", colon + 2);
	} else {
		free_lines();
		snprintf(buf, sizeof buf, "%s", l + (l[0] == '#' ? strspn(l, "# ") : 0));
	}
	wrap(buf, cols - 2);
	pager(session_name, NULL);
}

/* A session line as listed: "# Scene" a heading, "Label: text" the label bold. */
static char *session_label(const char *l)
{
	const char *colon = label_end(l);
	char *r = malloc(strlen(l) + 4);

	if (l[0] == '#')
		sprintf(r, "\003%s\002", l + strspn(l, "# "));
	else if (colon)
		sprintf(r, "\001%.*s\002%s", (int)(colon - l + 1), l, colon + 1);
	else
		sprintf(r, "%s", l);
	return r;
}

static void session_screen(void)
{
	int sel = 0, top = 0;

	for (;;) {
		char *buf = slurp(session_path, NULL), *l, *next, **raw = NULL, **labels = NULL;
		char text[512] = "", title[100];
		int nraw = 0, n = 0, *at_raw = NULL, k, i;

		for (l = buf; l && *l; l = next) {      /* raw: every line, to write back */
			next = l + strcspn(l, "\n");
			if (*next)
				*next++ = '\0';
			raw = realloc(raw, (nraw + 1) * sizeof *raw);
			raw[nraw] = l;
			if (*l) {
				labels = realloc(labels, (n + 1) * sizeof *labels);
				at_raw = realloc(at_raw, (n + 1) * sizeof *at_raw);
				labels[n] = session_label(l);
				at_raw[n++] = nraw;
			}
			nraw++;
		}
		snprintf(title, sizeof title, "Session prep - %s", session_name);
		k = choose(title, "", labels, n, &sel, &top,
			   "Enter open  n note  h heading  e encounter  t table  m s i search  x delete  o nano  Back");
		if (k == K_ENTER && n)
			open_line(raw[at_raw[sel]]);
		else if (k == 'n' && line_input(title, "A note:", text, sizeof text) && *text)
			session_add(text);
		else if (k == 'h' && line_input(title, "A heading (a scene, a place):", text, sizeof text - 2) && *text) {
			memmove(text + 2, text, strlen(text) + 1);
			memcpy(text, "# ", 2);
			session_add(text);
		} else if (k == 'e')
			encounter();
		else if (k == 't')
			tables();
		else if (k == 'm')
			search(&monsters);
		else if (k == 's')
			search(&spells);
		else if (k == 'i')
			search(&items);
		else if (k == 'o')
			run_nano(session_path);
		else if ((k == 'x' || k == K_BKSP) && n) {
			snprintf(text, sizeof text, "Delete \"%.60s\"?", raw[at_raw[sel]]);
			if (confirm(title, text)) {
				FILE *f = fopen(session_path, "w");

				for (i = 0; f && i < nraw; i++)
					if (i != at_raw[sel] && (*raw[i] || i + 1 < nraw))
						fprintf(f, "%s\n", raw[i]);
				if (f)
					fclose(f);
			}
		}
		if (k == 'n' || k == 'h' || k == 'e' || k == 't' || k == 'm' || k == 's' || k == 'i')
			sel = 1 << 30;          /* to the end, where additions go */
		for (i = 0; i < n; i++)
			free(labels[i]);
		free(labels);
		free(at_raw);
		free(raw);
		free(buf);
		if (k == K_ESC)
			break;
	}
}

static void sessions(void)
{
	char dir[300];
	int sel = 0, top = 0;

	snprintf(dir, sizeof dir, "%s/sessions", data_dir);
	mkdir(dir, 0755);
	for (;;) {
		char **names = NULL, name[64] = "";
		struct dirent *de;
		int n = 1, k, i;
		DIR *d = opendir(dir);

		names = malloc(sizeof *names);
		names[0] = strdup("\001+ New session\002");
		while (d && (de = readdir(d))) {
			size_t len = strlen(de->d_name);

			if (len > 4 && de->d_name[0] != '.' && strcmp(de->d_name + len - 4, ".txt") == 0) {
				names = realloc(names, (n + 1) * sizeof *names);
				names[n++] = strndup(de->d_name, len - 4);
			}
		}
		if (d)
			closedir(d);
		qsort(names + 1, n - 1, sizeof *names, cmp_str);
		k = choose("Session prep", "", names, n, &sel, &top,
			   "Enter: open   x: delete   Back: return   (files in /data/ttrpg/sessions)");
		if (k == K_ENTER && sel == 0) {
			if (line_input("Session prep", "Name of the new session:", name, sizeof name) && *name) {
				FILE *f;

				for (i = 0; name[i]; i++)       /* a file name: no "/" or leading "." */
					if (!isalnum((unsigned char)name[i]) && !strchr(" -_", name[i]))
						name[i] = '-';
				snprintf(session_path, sizeof session_path, "%s/%s.txt", dir, name);
				if (access(session_path, F_OK) != 0 && (f = fopen(session_path, "w"))) {
					fprintf(f, "# %s\n", name);
					fclose(f);
				}
			}
		} else if (k == K_ENTER) {
			snprintf(name, sizeof name, "%s", names[sel]);
			snprintf(session_path, sizeof session_path, "%s/%s.txt", dir, name);
		} else if (k == 'x' && sel > 0) {
			char q[120], path[400];

			snprintf(q, sizeof q, "Delete the session \"%s\"?", names[sel]);
			snprintf(path, sizeof path, "%s/%s.txt", dir, names[sel]);
			if (confirm("Session prep", q))
				unlink(path);
		}
		if (*session_path) {
			snprintf(session_name, sizeof session_name, "%s", name);
			session_screen();
			session_path[0] = session_name[0] = '\0';
		}
		for (i = 0; i < n; i++)
			free(names[i]);
		free(names);
		if (k == K_ESC)
			break;
	}
}

/* ---- main menu --------------------------------------------------------- */

int main(void)
{
	/* Each with its key, shown bold in the name. */
	static const struct { const char *name; char key; } menu[] = {
		{ "Monsters", 'm' }, { "Spells", 's' }, { "Items", 'i' }, { "Dice", 'd' },
		{ "Tables", 't' }, { "Encounter", 'e' }, { "Session prep", 'p' },
	};
	enum { N = sizeof menu / sizeof *menu };
	char *labels[N];
	const char *env = getenv("DECK_DM_DATA");
	int sel = 0, top = 0, k, i;

	if (env && *env)
		snprintf(data_dir, sizeof data_dir, "%s", env);
	for (i = 0; i < N; i++) {
		const char *p = strchr(menu[i].name, menu[i].key);

		if (!p)
			p = strchr(menu[i].name, toupper((unsigned char)menu[i].key));
		labels[i] = malloc(strlen(menu[i].name) + 4);
		sprintf(labels[i], "%.*s\001%c\002%s", (int)(p - menu[i].name), menu[i].name, *p, p + 1);
	}
	srandom(time(NULL) ^ getpid());
	term_init();
	out("\033[2J");
	while ((k = choose("Dungeon master's tools (5E)", "", labels, N, &sel, &top,
			   "Up/Down, Enter (or the bold letter)   Back: quit")) != K_ESC && k != 'q') {
		for (i = 0; i < N; i++)
			if (tolower(k) == menu[i].key)
				sel = i, k = K_ENTER;
		if (k != K_ENTER)
			continue;
		switch (sel) {
		case 0: search(&monsters); break;
		case 1: search(&spells); break;
		case 2: search(&items); break;
		case 3: dice(); break;
		case 4: tables(); break;
		case 5: encounter(); break;
		case 6: sessions(); break;
		}
		out("\033[2J");
	}
	return 0;
}

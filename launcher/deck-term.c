/*
 * deck-term: terminal for the Probe menu (replaces socat there).
 *
 *   deck-term HOST:PORT        TCP (OpenOCD's RTT server)
 *   deck-term /dev/ttyACMx BAUD serial port (Black Magic Probe UART)
 *
 * Keys go to the target unchanged; Ctrl+Q leaves. The target's output is
 * shown in the theme's accent color (3, amber) and the line you are typing in
 * white: from your first key until the target ends that line (its newline),
 * whatever it prints is its echo or redraw of your input, cursor moves
 * included. Our color codes are never put inside the target's escape
 * sequences; if it sets colors itself (SGR), they are left alone until the
 * end of that line.
 *
 * Up/Down recall earlier commands (most target CLIs have no history): the
 * line typed so far is erased on the target with backspaces and the
 * remembered one typed in. History is kept in $DECK_TERM_HISTORY, if set.
 *
 * deck-term -l EOL ...: line mode, for boards that print all the time and
 * don't echo (device monitor). You edit a line of your own on the bottom
 * row (white); Enter sends it with EOL (lf, crlf or cr) and leaves it in the
 * scrollback as "> line". The target's output scrolls above it; a partial
 * output line is held back until its newline (or a short pause), so it never
 * mixes with the line being typed.
 */
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>

#define KEY_QUIT  0x11                 /* Ctrl+Q */
#define HIST_MAX  100
#define CMD_MAX   200
#define C_OUTPUT  "\033[0;33m"
#define C_INPUT   "\033[0;1;37m"
#define C_RESET   "\033[0m"

static struct termios saved;
static int saved_ok;

static void restore(void)
{
	if (saved_ok)
		tcsetattr(0, TCSANOW, &saved);
	fputs(C_RESET "\r\n", stdout);
	fflush(stdout);
}

static int open_tcp(const char *spec)
{
	char host[64];
	const char *colon = strrchr(spec, ':');
	struct addrinfo hints = { .ai_socktype = SOCK_STREAM }, *ai, *p;
	int fd = -1;

	if (!colon || (size_t)(colon - spec) >= sizeof host)
		return -1;
	memcpy(host, spec, colon - spec);
	host[colon - spec] = 0;
	if (getaddrinfo(host, colon + 1, &hints, &ai) != 0)
		return -1;
	for (p = ai; p; p = p->ai_next) {
		fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
		if (fd >= 0 && connect(fd, p->ai_addr, p->ai_addrlen) == 0)
			break;
		if (fd >= 0)
			close(fd);
		fd = -1;
	}
	freeaddrinfo(ai);
	return fd;
}

static speed_t baud(long b)
{
	static const struct { long b; speed_t s; } t[] = {
		{ 9600, B9600 }, { 19200, B19200 }, { 38400, B38400 },
		{ 57600, B57600 }, { 115200, B115200 }, { 230400, B230400 },
		{ 460800, B460800 }, { 921600, B921600 },
	};
	for (size_t i = 0; i < sizeof t / sizeof t[0]; i++)
		if (t[i].b == b)
			return t[i].s;
	return 0;
}

static int open_serial(const char *dev, long b)
{
	struct termios tio;
	speed_t s = baud(b);
	int fd;

	if (!s) {
		fprintf(stderr, "deck-term: unsupported baud rate %ld\n", b);
		return -1;
	}
	if ((fd = open(dev, O_RDWR | O_NOCTTY)) < 0)
		return -1;
	if (tcgetattr(fd, &tio) == 0) {
		cfmakeraw(&tio);
		cfsetispeed(&tio, s);
		cfsetospeed(&tio, s);
		tio.c_cflag |= CLOCAL | CREAD;
		tcsetattr(fd, TCSANOW, &tio);
	}
	return fd;
}

/* Print target output, colored (see the top of the file). */
static int typing;                       /* a key was sent, line not ended yet */
static enum { NONE, OUT, IN } color = NONE;  /* last color we set */

static void show(const unsigned char *b, int n)
{
	static enum { TEXT, ESC, CSI } esc = TEXT;
	static int target_colors;            /* it sent SGR: hands off till EOL */
	char buf[4096 * 8];
	size_t len = 0;

	for (int i = 0; i < n; i++) {
		unsigned char c = b[i];

		if (esc == ESC) {
			esc = c == '[' ? CSI : TEXT;
		} else if (esc == CSI) {
			if (c >= 0x40 && c <= 0x7e) {   /* final byte */
				esc = TEXT;
				if (c == 'm')
					target_colors = 1, color = NONE;
			}
		} else if (c == 033) {
			esc = ESC;
		} else if (c >= ' ' && !target_colors) {
			const char *seq = NULL;

			if (typing && color != IN)
				seq = C_INPUT, color = IN;
			else if (!typing && color != OUT)
				seq = C_OUTPUT, color = OUT;
			if (seq) {
				memcpy(buf + len, seq, strlen(seq));
				len += strlen(seq);
			}
		} else if (c == '\n') {
			typing = 0;
			target_colors = 0;
		}
		buf[len++] = c;
		if (len > sizeof buf - 16) {
			fwrite(buf, 1, len, stdout);
			len = 0;
		}
	}
	fwrite(buf, 1, len, stdout);
	fflush(stdout);
}

/* ---- command history ---- */
static char hist[HIST_MAX][CMD_MAX + 1];
static int hist_n, browse;               /* browse == hist_n: not browsing */
static char line[CMD_MAX + 1];           /* what the target has on its line */
static int line_len;
static unsigned char bs = 0x7f;          /* the backspace byte the user's key sends */
static const char *hist_file;

static void hist_add(const char *s)
{
	if (!*s || (hist_n && strcmp(hist[hist_n - 1], s) == 0))
		return;
	if (hist_n == HIST_MAX)
		memmove(hist[0], hist[1], sizeof hist[0] * (HIST_MAX - 1)), hist_n--;
	snprintf(hist[hist_n++], CMD_MAX + 1, "%s", s);
}

static void hist_load(void)
{
	char s[CMD_MAX + 2];
	FILE *f;

	if (!hist_file || !(f = fopen(hist_file, "r")))
		return;
	while (fgets(s, sizeof s, f)) {
		s[strcspn(s, "\n")] = 0;
		hist_add(s);
	}
	fclose(f);
}

static void hist_save(void)
{
	char tmp[256];
	FILE *f;

	if (!hist_file)
		return;
	snprintf(tmp, sizeof tmp, "%s.tmp", hist_file);
	if (!(f = fopen(tmp, "w")))
		return;
	for (int i = 0; i < hist_n; i++)
		fprintf(f, "%s\n", hist[i]);
	if (fclose(f) == 0)
		rename(tmp, hist_file);
}

/* Bytes to send to the target, collected per keyboard read. */
static unsigned char out[8192];
static size_t out_len;

static void put(const void *p, size_t n)
{
	if (n > sizeof out - out_len)
		n = sizeof out - out_len;
	memcpy(out + out_len, p, n);
	out_len += n;
}

/* Replace the target's current line with s. */
static void recall(const char *s)
{
	for (int i = 0; i < line_len; i++)
		put(&bs, 1);
	line_len = snprintf(line, sizeof line, "%s", s);
	put(line, line_len);
}

static unsigned char seq[16];            /* keyboard escape sequence so far */
static size_t seq_len;

/* One key byte from the keyboard. */
static void key(unsigned char c)
{
	if (seq_len) {                       /* inside ESC [ ... or ESC O ... */
		if (seq_len < sizeof seq)
			seq[seq_len++] = c;
		if (seq_len == 2 && c != '[' && c != 'O') {
			put(seq, seq_len), seq_len = 0;   /* Alt+key etc. */
		} else if (seq_len > 2 && c >= 0x40 && c <= 0x7e) {
			if ((c == 'A' || c == 'B') && seq_len == 3) {
				if (c == 'A' && browse > 0)
					recall(hist[--browse]);
				else if (c == 'B' && browse < hist_n)
					recall(++browse < hist_n ? hist[browse] : "");
			} else {
				put(seq, seq_len);       /* other keys: pass on */
			}
			seq_len = 0;
		}
		return;
	}
	if (c == 033) {
		seq[0] = c, seq_len = 1;
		return;
	}
	if (c == '\r' || c == '\n') {
		line[line_len] = 0;
		hist_add(line);
		hist_save();
		line_len = 0, browse = hist_n;
	} else if (c == 0x7f || c == 0x08) {
		bs = c;
		if (line_len)
			line_len--;
	} else if (c >= ' ') {
		if (line_len < CMD_MAX)
			line[line_len++] = c;
	} else {
		line_len = 0;                    /* Ctrl+C, Ctrl+U, ...: line gone */
	}
	put(&c, 1);
}

/*
 * Keys of one read. A key's escape sequence arrives in one read, so one
 * left unfinished (a lone Esc: the Back key) is sent as it is.
 */
static void keys(const unsigned char *b, int n)
{
	out_len = 0;
	for (int i = 0; i < n; i++)
		key(b[i]);
	if (seq_len)
		put(seq, seq_len), seq_len = 0;
}

/* ---- line mode (-l) ---- */
#define PART_MAX  4096
#define PART_MS   300                    /* show a partial output line after this pause */

static const char *eol;                  /* NULL: key-by-key mode */
static unsigned char part[PART_MAX];     /* target output after its last newline */
static size_t part_len;

static int term_cols(void)
{
	struct winsize ws;

	return ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 4 ? ws.ws_col : 80;
}

/* The input row: "> " and as much of the line's end as fits. */
static void draw_input(void)
{
	int room = term_cols() - 3;
	int from = line_len > room ? line_len - room : 0;

	printf("\r\033[K" C_INPUT "> %.*s" C_RESET, line_len - from, line + from);
	color = NONE;
	fflush(stdout);
}

/*
 * Output above the input row: erase it, print the held-back start of the
 * line (if any) and b, draw the input row again.
 */
static void above(const unsigned char *b, int n)
{
	fputs("\r\033[K", stdout);
	show(part, part_len);
	part_len = 0;
	show(b, n);
	draw_input();
}

static void line_output(const unsigned char *b, int n)
{
	int start = 0;

	for (int i = 0; i < n; i++) {
		if (b[i] != '\n')
			continue;
		above(b + start, i + 1 - start);
		start = i + 1;
	}
	for (; start < n; start++) {
		if (part_len == PART_MAX)        /* very long line: show it as it is */
			above(NULL, 0);
		part[part_len++] = b[start];
	}
}

/* A partial line waited long enough (a prompt, say): show it on its own row. */
static void line_flush(void)
{
	static const unsigned char nl[] = "\r\n";

	if (part_len)
		above(nl, 2);
}

static void line_send(void)
{
	line[line_len] = 0;
	fputs("\r\033[K" C_INPUT "> ", stdout);
	fputs(line, stdout);
	fputs(C_RESET "\r\n", stdout);
	color = NONE;
	put(line, line_len);
	put(eol, strlen(eol));
	hist_add(line);
	hist_save();
	line_len = 0, browse = hist_n;
	draw_input();
}

/* One key byte in line mode: edit the local line; other controls go out as is. */
static void line_key(unsigned char c)
{
	if (seq_len) {
		if (seq_len < sizeof seq)
			seq[seq_len++] = c;
		if (seq_len == 2 && c != '[' && c != 'O') {
			seq_len = 0;
		} else if (seq_len > 2 && c >= 0x40 && c <= 0x7e) {
			if (c == 'A' && seq_len == 3 && browse > 0)
				line_len = snprintf(line, sizeof line, "%s", hist[--browse]);
			else if (c == 'B' && seq_len == 3 && browse < hist_n)
				line_len = snprintf(line, sizeof line, "%s",
						    ++browse < hist_n ? hist[browse] : "");
			seq_len = 0;                 /* other keys (Left, PgDn, ...): ignored */
		}
		return;
	}
	if (c == 033)
		seq[0] = c, seq_len = 1;
	else if (c == '\r' || c == '\n')
		line_send();
	else if (c == 0x7f || c == 0x08) {
		if (line_len)
			line_len--;
	} else if (c == 0x15)                /* Ctrl+U: clear the line */
		line_len = 0;
	else if (c >= ' ') {
		if (line_len < CMD_MAX)
			line[line_len++] = c;
	} else
		put(&c, 1);                      /* Ctrl+C etc. straight to the target */
}

static void line_keys(const unsigned char *b, int n)
{
	out_len = 0;
	for (int i = 0; i < n; i++)
		line_key(b[i]);
	seq_len = 0;                         /* a lone Esc: nothing to do */
	draw_input();
}

int main(int argc, char **argv)
{
	struct termios raw;
	unsigned char b[4096];
	int fd, n;

	if (argc > 2 && strcmp(argv[1], "-l") == 0) {
		eol = !strcmp(argv[2], "crlf") ? "\r\n" : !strcmp(argv[2], "cr") ? "\r" : "\n";
		argc -= 2, argv += 2;
	}
	if (argc == 2)
		fd = open_tcp(argv[1]);
	else if (argc == 3)
		fd = open_serial(argv[1], atol(argv[2]));
	else {
		fprintf(stderr, "usage: deck-term [-l lf|crlf|cr] HOST:PORT | DEVICE BAUD\n");
		return 2;
	}
	if (fd < 0) {
		fprintf(stderr, "deck-term: %s: %s\n", argv[1], strerror(errno));
		return 1;
	}
	if (tcgetattr(0, &saved) == 0) {
		saved_ok = 1;
		raw = saved;
		cfmakeraw(&raw);
		tcsetattr(0, TCSANOW, &raw);
	}
	atexit(restore);
	hist_file = getenv("DECK_TERM_HISTORY");
	hist_load();
	browse = hist_n;
	if (eol)
		draw_input();

	for (;;) {
		struct pollfd p[2] = { { 0, POLLIN, 0 }, { fd, POLLIN, 0 } };
		int r = poll(p, 2, eol && part_len ? PART_MS : -1);

		if (r < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (r == 0) {
			line_flush();
			continue;
		}
		if (p[1].revents) {
			if ((n = read(fd, b, sizeof b)) <= 0) {
				fputs(C_RESET "\r\n[connection closed]", stdout);
				break;
			}
			if (eol)
				line_output(b, n);
			else
				show(b, n);
		}
		if (p[0].revents) {
			if ((n = read(0, b, sizeof b)) <= 0)
				break;
			unsigned char *q = memchr(b, KEY_QUIT, n);
			if (q)
				n = q - b;
			if (eol) {
				line_keys(b, n);
			} else {
				if (n > 0)
					typing = 1;
				keys(b, n);
			}
			if (out_len && write(fd, out, out_len) != (ssize_t)out_len)
				break;
			if (q)
				break;
		}
	}
	close(fd);
	return 0;
}

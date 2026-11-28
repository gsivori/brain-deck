/*
 * deck-voice: voice notes for brain-deck (Notes > Voice notes) and the test
 * beep of Settings > Sound.
 *
 *   deck-voice record FILE   record from the microphone until a key: a timer,
 *                            a level meter and a rolling level graph
 *   deck-voice play FILE     play a WAV file: progress bar, Space pauses,
 *                            Left/Right skip 5 s, any other key stops
 *   deck-voice beep          a short tone at the current volume
 *
 * Audio goes through arecord/aplay on ALSA's default device: /etc/asound.conf
 * turns the BU26154's 44.1 kHz stereo slots into 16 kHz mono. Files are WAV,
 * 16 kHz mono S16_LE (~1.9 MB a minute).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define RATE   16000
#define BLOCK  (RATE / 10)              /* samples per 100 ms step */
/*
 * The microphone is quiet even at the codec's maximum 27 dB: speech peaked
 * near -29 dBFS (2026-11-12). x8 (+18 dB) in software brings normal speech
 * to a comfortable level; louder peaks are clipped rather than wrapped.
 */
#define MIC_GAIN 8
#define SKIP_S 5

static struct termios saved;
static int rows = 24, cols = 80;

/* ---- terminal -------------------------------------------------------- */

static void term_raw(void)
{
	struct termios t;
	struct winsize ws;

	tcgetattr(0, &saved);
	t = saved;
	t.c_lflag &= ~(ICANON | ECHO | ISIG);
	t.c_cc[VMIN] = 0;
	t.c_cc[VTIME] = 0;
	tcsetattr(0, TCSANOW, &t);
	if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0) {
		rows = ws.ws_row;
		cols = ws.ws_col;
	}
	fputs("\033[?25l\033[0m\033[2J", stdout);
}

static void term_restore(void)
{
	tcsetattr(0, TCSANOW, &saved);
	fputs("\033[0m\033[?25h\n", stdout);
	fflush(stdout);
}

enum { K_NONE, K_LEFT, K_RIGHT, K_SPACE, K_STOP };

static int read_key(void)
{
	unsigned char c[8];
	struct pollfd p = { .fd = 0, .events = POLLIN };
	ssize_t n;

	if (poll(&p, 1, 0) <= 0 || !(p.revents & POLLIN))
		return K_NONE;                  /* never block, even if stdin is a pipe */
	n = read(0, c, sizeof c);
	if (n <= 0)
		return K_NONE;
	if (n >= 3 && c[0] == 0x1b && c[1] == '[')
		return c[2] == 'C' ? K_RIGHT : c[2] == 'D' ? K_LEFT : K_NONE;
	return c[0] == ' ' ? K_SPACE : K_STOP;     /* Enter, Back (Esc), q, ... */
}

/* ---- drawing --------------------------------------------------------- */

#define HIST 512
static unsigned char hist[HIST];        /* level per 100 ms step, 0..2*height */
static int nhist;

static int graph_height(void)
{
	int h = rows - 9;
	return h > 12 ? 12 : h < 3 ? 3 : h;
}

/* RMS of a block in dBFS mapped onto 0..max (-54 dB .. 0 dB). */
static int level_of(const int16_t *s, int n, int max)
{
	double sum = 0, db;
	int i, v;

	for (i = 0; i < n; i++)
		sum += (double)s[i] * s[i];
	if (n == 0 || sum == 0)
		return 0;
	db = 10 * log10(sum / n / (32768.0 * 32768.0));
	v = (int)((db + 54) / 54 * max + 0.5);
	return v < 0 ? 0 : v > max ? max : v;
}

static void push_level(int v)
{
	if (nhist == HIST) {
		memmove(hist, hist + 1, HIST - 1);
		nhist--;
	}
	hist[nhist++] = v;
}

/* The last steps as a filled area of half blocks, newest at the right. */
static void draw_graph(int top)
{
	int h = graph_height(), w = cols - 4, r, c, i;

	for (r = h - 1; r >= 0; r--) {
		printf("\033[%d;1H\033[K  \033[33m", top + (h - 1 - r));
		for (c = 0; c < w; c++) {
			i = nhist - w + c;
			int v = i >= 0 ? hist[i] : 0;
			fputs(v >= 2 * r + 2 ? "█" : v == 2 * r + 1 ? "▄" : " ", stdout);
		}
		fputs("\033[0m", stdout);
	}
	printf("\033[%d;1H\033[K  \033[2m", top + h);
	for (c = 0; c < w; c++)
		fputs("─", stdout);
	fputs("\033[0m", stdout);
}

/* A horizontal bar of `w` cells, `frac` (0..1) of it filled. */
static void draw_bar(double frac, int w)
{
	int i, fill = (int)(frac * w + 0.5);

	for (i = 0; i < w; i++)
		fputs(i < fill ? "█" : "░", stdout);
}

static void mmss(char *buf, size_t len, double s)
{
	int t = (int)s;
	snprintf(buf, len, "%d:%02d", t / 60, t % 60);
}

/* ---- WAV ------------------------------------------------------------- */

static void put32(unsigned char *p, uint32_t v)
{
	p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

static void put16(unsigned char *p, uint16_t v)
{
	p[0] = v; p[1] = v >> 8;
}

static int wav_header(int fd, uint32_t data_bytes)
{
	unsigned char h[44];

	memcpy(h, "RIFF", 4); put32(h + 4, 36 + data_bytes);
	memcpy(h + 8, "WAVEfmt ", 8); put32(h + 16, 16);
	put16(h + 20, 1); put16(h + 22, 1);                 /* PCM, mono */
	put32(h + 24, RATE); put32(h + 28, RATE * 2);
	put16(h + 32, 2); put16(h + 34, 16);
	memcpy(h + 36, "data", 4); put32(h + 40, data_bytes);
	return pwrite(fd, h, sizeof h, 0) == sizeof h ? 0 : -1;
}

static uint32_t get32(const unsigned char *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Find the format and the data chunk of a PCM WAV file. */
static int wav_open(const char *path, int *rate, int *ch, off_t *data, uint32_t *size)
{
	unsigned char h[12], c[8], f[16];
	int fd = open(path, O_RDONLY);
	off_t pos = 12;

	*rate = *ch = 0;
	if (fd < 0 || read(fd, h, 12) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
		goto bad;
	while (pread(fd, c, 8, pos) == 8) {
		uint32_t len = get32(c + 4);

		if (!memcmp(c, "fmt ", 4) && len >= 16 && pread(fd, f, 16, pos + 8) == 16) {
			if (f[0] != 1 || f[14] != 16)          /* PCM, 16 bits */
				goto bad;
			*ch = f[2] | f[3] << 8;
			*rate = get32(f + 4);
		} else if (!memcmp(c, "data", 4) && *rate) {
			struct stat st;

			*data = pos + 8;
			*size = len;
			if (fstat(fd, &st) == 0 && *data + (off_t)*size > st.st_size)
				*size = st.st_size - *data;     /* cut short (unplugged?) */
			return fd;
		}
		pos += 8 + len + (len & 1);
	}
bad:
	if (fd >= 0)
		close(fd);
	return -1;
}

/* ---- arecord / aplay ------------------------------------------------- */

static pid_t child;

/* Start arecord (dir 0, we read its stdout) or aplay (dir 1, we write). */
static int spawn(int dir, int rate, int ch)
{
	int p[2], null;
	char r[16], c[8];

	snprintf(r, sizeof r, "%d", rate);
	snprintf(c, sizeof c, "%d", ch);
	if (pipe(p) != 0)
		return -1;
	/*
	 * Playback: keep little audio queued between us and the speaker, so the
	 * graph and the timer (drawn as data is handed over) stay in step with
	 * what is heard. A default pipe (64 KB) plus aplay's buffer held ~2 s.
	 * Now: one page in the pipe (0.13 s at 16 kHz mono) + 0.2 s in ALSA.
	 */
	if (dir)
		fcntl(p[1], F_SETPIPE_SZ, 4096);
	child = fork();
	if (child < 0)
		return -1;
	if (child == 0) {
		null = open("/dev/null", O_RDWR);
		dup2(dir ? p[0] : p[1], dir ? 0 : 1);
		dup2(null, dir ? 1 : 0);
		dup2(null, 2);                  /* "overrun!!!" etc. would garble the screen */
		close(p[0]);
		close(p[1]);
		if (dir)
			execlp("aplay", "aplay", "-q", "-B", "200000",
			       "-t", "raw", "-f", "S16_LE", "-r", r, "-c", c, NULL);
		else
			execlp("arecord", "arecord", "-q",
			       "-t", "raw", "-f", "S16_LE", "-r", r, "-c", c, NULL);
		_exit(127);
	}
	close(dir ? p[0] : p[1]);
	return dir ? p[1] : p[0];
}

static void reap(void)
{
	int st;

	if (child > 0)
		while (waitpid(child, &st, 0) < 0 && errno == EINTR)
			;
	child = 0;
}

/* ---- record ---------------------------------------------------------- */

static int record(const char *path)
{
	int16_t buf[BLOCK];
	int in, out, fill = 0, h = graph_height(), stop = 0, peak = 0;
	uint32_t bytes = 0;
	char t[16];

	out = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (out < 0 || wav_header(out, 0) != 0) {
		fprintf(stderr, "deck-voice: cannot write %s: %s\n", path, strerror(errno));
		return 1;
	}
	in = spawn(0, RATE, 1);
	if (in < 0) {
		close(out);
		unlink(path);
		return 1;
	}
	term_raw();
	printf("\033[1;1H\033[30;43m %-*s\033[0m", cols - 2, "Voice note");
	printf("\033[%d;1H\033[K Any key: stop and save", rows);
	for (int idle = 0; !stop; ) {
		struct pollfd p[2] = { { .fd = in, .events = POLLIN }, { .fd = 0, .events = POLLIN } };
		ssize_t n;

		if (poll(p, 2, 200) < 0 && errno != EINTR)
			break;
		/* No audio at all after 2 s: the capture side is stuck. */
		if (bytes == 0 && fill == 0 && !(p[0].revents & (POLLIN | POLLHUP)) && ++idle >= 10)
			break;
		if (p[1].revents & POLLIN && read_key() != K_NONE)
			stop = 1;
		if (!(p[0].revents & (POLLIN | POLLHUP)))
			continue;
		n = read(in, (char *)buf + fill, sizeof buf - fill);
		if (n <= 0)
			break;                  /* arecord gave up (no sound card?) */
		fill += n;
		if (fill < (int)sizeof buf)
			continue;
		fill = 0;
		for (int i = 0; i < BLOCK; i++) {
			int v = buf[i] * MIC_GAIN;

			buf[i] = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
			if (abs(buf[i]) > peak)
				peak = abs(buf[i]);
		}
		if (write(out, buf, sizeof buf) != sizeof buf)
			break;
		bytes += sizeof buf;
		push_level(level_of(buf, BLOCK, 2 * h));

		/* Every 100 ms: blinking dot, time, level, graph. */
		mmss(t, sizeof t, bytes / 2.0 / RATE);
		printf("\033[3;1H\033[K  \033[1;31m%s\033[0m \033[1mREC  %s\033[0m   \033[2m%.1f MB\033[0m",
		       (bytes / (2 * BLOCK)) % 10 < 6 ? "●" : " ", t, bytes / 1048576.0);
		printf("\033[5;1H\033[K  level ");
		draw_bar((double)hist[nhist - 1] / (2 * h), cols - 18);
		printf(" %s", peak >= 32767 ? "\033[1;31mclip\033[0m" : "    ");
		peak = 0;
		draw_graph(7);
		fflush(stdout);
	}
	kill(child, SIGTERM);
	close(in);
	reap();
	wav_header(out, bytes);
	fsync(out);
	close(out);
	term_restore();
	if (bytes == 0) {
		unlink(path);
		fprintf(stderr, "deck-voice: nothing recorded (no sound card, or no audio from it)\n");
		return 1;
	}
	return 0;
}

/* ---- play ------------------------------------------------------------ */

static int play(const char *path)
{
	int rate, ch, fd, pipefd, h, paused = 0, key;
	off_t data, pos = 0;
	uint32_t size;
	int16_t buf[BLOCK * 2];
	char t[16], total[16], name[256];
	const char *base = strrchr(path, '/');

	fd = wav_open(path, &rate, &ch, &data, &size);
	if (fd < 0 || ch < 1 || ch > 2) {
		fprintf(stderr, "deck-voice: %s: not a 16-bit PCM WAV file\n", path);
		return 1;
	}
	pipefd = spawn(1, rate, ch);
	if (pipefd < 0)
		return 1;
	signal(SIGPIPE, SIG_IGN);
	term_raw();
	h = graph_height();
	snprintf(name, sizeof name, "Voice note: %s", base ? base + 1 : path);
	printf("\033[1;1H\033[30;43m %-*.*s\033[0m", cols - 2, cols - 2, name);
	printf("\033[%d;1H\033[K Space pause   Left/Right %d s   other keys: stop", rows, SKIP_S);
	mmss(total, sizeof total, size / 2.0 / ch / rate);
	for (;;) {
		size_t want = (size_t)rate / 10 * ch * 2;
		ssize_t n = 0;

		while ((key = read_key()) != K_NONE) {
			off_t step = (off_t)SKIP_S * rate * ch * 2;

			if (key == K_STOP)
				goto done;
			if (key == K_SPACE)
				paused = !paused;
			if (key == K_LEFT)
				pos = pos > step ? pos - step : 0;
			if (key == K_RIGHT)
				pos = pos + step < (off_t)size ? pos + step : (off_t)size;
		}
		if (!paused) {
			if (pos >= (off_t)size)
				break;
			if (want > size - pos)
				want = size - pos;
			n = pread(fd, buf, want & ~(size_t)(2 * ch - 1), data + pos);
			if (n <= 0 || write(pipefd, buf, n) != n)
				break;          /* aplay blocks: this paces the loop */
			pos += n;
			push_level(level_of(buf, n / 2, 2 * h));
		} else {
			usleep(100000);
		}
		mmss(t, sizeof t, pos / 2.0 / ch / rate);
		printf("\033[3;1H\033[K  \033[1m%s  %s / %s\033[0m", paused ? "||" : "> ", t, total);
		printf("\033[5;1H\033[K  ");
		draw_bar(size ? (double)pos / size : 1, cols - 4);
		draw_graph(7);
		fflush(stdout);
	}
	close(pipefd);                          /* let aplay finish the buffer */
	pipefd = -1;
done:
	if (pipefd >= 0) {
		kill(child, SIGTERM);
		close(pipefd);
	}
	reap();
	close(fd);
	term_restore();
	return 0;
}

/* ---- beep ------------------------------------------------------------ */

static int beep(void)
{
	int16_t s[RATE / 6];                    /* 1/6 s, 880 Hz, faded ends */
	int i, n = sizeof s / sizeof s[0], fd;

	for (i = 0; i < n; i++) {
		double env = i < 400 ? i / 400.0 : n - i < 400 ? (n - i) / 400.0 : 1;
		s[i] = (int16_t)(9000 * env * sin(2 * M_PI * 880 * i / RATE));
	}
	signal(SIGPIPE, SIG_IGN);
	fd = spawn(1, RATE, 1);
	if (fd < 0)
		return 1;
	ssize_t w = write(fd, s, sizeof s);     /* nothing to do if aplay failed */
	(void)w;
	close(fd);
	reap();
	return 0;
}

int main(int argc, char **argv)
{
	if (argc == 3 && !strcmp(argv[1], "record"))
		return record(argv[2]);
	if (argc == 3 && !strcmp(argv[1], "play"))
		return play(argv[2]);
	if (argc == 2 && !strcmp(argv[1], "beep"))
		return beep();
	fprintf(stderr, "usage: deck-voice record FILE | play FILE | beep\n");
	return 2;
}

/*
 * font2psf: turn a bitmap font (BDF, PCF or OTB, read by FreeType) into a
 * Linux console font (PSF2 with a Unicode table), its pixels optionally
 * doubled (scale 2: each pixel a 2x2 block, as sharp as the original).
 *
 *   font2psf FONT SCALE OUT.psf
 *
 * The cell is the font's own (the advance of "M" by ascent + descent),
 * times the scale. Box drawing (U+2500-257F) and block elements
 * (U+2580-259F) are drawn here instead, to fill the cell exactly so tmux
 * and mc borders join from cell to cell (not every font's own do).
 * 512 glyphs at most (the console's limit, as Spleen and Terminus use):
 * characters are taken in the order of `wanted` until the font is full;
 * ones the font lacks are skipped.
 *
 * Built and run on the build host by the bitmap-fonts package.
 */
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXGLYPHS 512
#define MAXW 32
#define MAXH 32		/* the console's limits (Linux 6.1) */

/* Code point ranges, most important first. */
static const struct { unsigned lo, hi; } wanted[] = {
	{ 0x0020, 0x007e },     /* ASCII */
	{ 0x00a0, 0x00ff },     /* Latin-1: accents, ñ, ¿ ¡, € comes below */
	{ 0x2500, 0x259f },     /* box drawing, blocks (drawn here) */
	{ 0x2010, 0x2027 },     /* dashes, quotes, bullet, ellipsis */
	{ 0x2030, 0x203a },
	{ 0x20ac, 0x20ac },     /* € */
	{ 0x2122, 0x2122 },
	{ 0x2190, 0x2195 },     /* arrows */
	{ 0x21b5, 0x21b5 },
	{ 0x2212, 0x2212 }, { 0x2219, 0x221a }, { 0x221e, 0x221e },
	{ 0x2248, 0x2248 }, { 0x2260, 0x2265 },
	{ 0x2302, 0x2302 }, { 0x2310, 0x2310 }, { 0x2320, 0x2321 },
	{ 0x25a0, 0x25ff },     /* geometric shapes */
	{ 0x2713, 0x2714 }, { 0x2717, 0x2718 },
	{ 0x0100, 0x017f },     /* Latin Extended-A */
	{ 0x0192, 0x0192 }, { 0x02c6, 0x02c7 }, { 0x02d8, 0x02dd },
	{ 0x0391, 0x03c9 },     /* Greek */
	{ 0x0401, 0x045f },     /* Cyrillic */
};

/* U+2500-257F: arm weights, 2 bits each: up, right<<2, down<<4, left<<6;
 * 1 light, 2 heavy, 3 double, 0 none (dashes and arcs drawn solid and
 * square; diagonals not drawn). Generated from the Unicode names. */
static const uint8_t box[128] = {
	0x44, 0x88, 0x11, 0x22, 0x44, 0x88, 0x11, 0x22, 0x44, 0x88, 0x11, 0x22, 0x14, 0x18, 0x24, 0x28,
	0x50, 0x90, 0x60, 0xa0, 0x05, 0x09, 0x06, 0x0a, 0x41, 0x81, 0x42, 0x82, 0x15, 0x19, 0x16, 0x25,
	0x26, 0x1a, 0x29, 0x2a, 0x51, 0x91, 0x52, 0x61, 0x62, 0x92, 0xa1, 0xa2, 0x54, 0x94, 0x58, 0x98,
	0x64, 0xa4, 0x68, 0xa8, 0x45, 0x85, 0x49, 0x89, 0x46, 0x86, 0x4a, 0x8a, 0x55, 0x95, 0x59, 0x99,
	0x56, 0x65, 0x66, 0x96, 0x5a, 0xa5, 0x69, 0x9a, 0xa9, 0xa6, 0x6a, 0xaa, 0x44, 0x88, 0x11, 0x22,
	0xcc, 0x33, 0x1c, 0x34, 0x3c, 0xd0, 0x70, 0xf0, 0x0d, 0x07, 0x0f, 0xc1, 0x43, 0xc3, 0x1d, 0x37,
	0x3f, 0xd1, 0x73, 0xf3, 0xdc, 0x74, 0xfc, 0xcd, 0x47, 0xcf, 0xdd, 0x77, 0xff, 0x14, 0x50, 0x41,
	0x05, 0x00, 0x00, 0x00, 0x40, 0x01, 0x04, 0x10, 0x80, 0x02, 0x08, 0x20, 0x48, 0x21, 0x84, 0x12,
};

static int W, H;
static uint8_t cell[MAXH][MAXW];

static void fill(int x0, int y0, int x1, int y1)
{
	for (int y = y0 < 0 ? 0 : y0; y < y1 && y < H; y++)
		for (int x = x0 < 0 ? 0 : x0; x < x1 && x < W; x++)
			cell[y][x] = 1;
}

/* Box drawing: each arm from the cell edge to the middle. Double arms are
 * two thin lines that stop at the inner line of a crossing double arm. */
static void draw_box(unsigned cp)
{
	unsigned v = box[cp - 0x2500];
	int a[4] = { v & 3, v >> 2 & 3, v >> 4 & 3, v >> 6 & 3 };   /* U R D L */
	enum { U, R, D, L };
	int cx = W / 2, cy = H / 2;
	int t1 = H >= 24 ? 2 : 1, g = W >= 12 ? 2 : 1;

	for (int i = 0; i < 4; i++) {
		int horiz = i == R || i == L;
		int c = horiz ? cy : cx;                /* the arm's axis */
		int m = horiz ? cx : cy;                /* where it meets the middle */
		int size = horiz ? W : H;
		int toward = i == R || i == D;          /* arm runs to the far edge */
		int side0 = horiz ? a[U] : a[L], side1 = horiz ? a[D] : a[R];
		int across = (horiz ? (a[U] == 3 || a[D] == 3) : (a[L] == 3 || a[R] == 3));

		if (!a[i])
			continue;
		if (a[i] == 3) {
			int off[2] = { -g, g }, s[2] = { side0, side1 };
			for (int k = 0; k < 2; k++) {
				/* stop at the inner line if a double arm leaves on this side */
				int e = s[k] == 3 ? g : -g;
				int lo = toward ? m + e : 0, hi = toward ? size : m - e + 1;
				int p = c + off[k] - t1 / 2;
				if (horiz)
					fill(lo, p, hi, p + t1);
				else
					fill(p, lo, p + t1, hi);
			}
		} else {
			int t = a[i] == 2 ? 2 * t1 : t1;
			int e = across ? g : 0;                 /* meet a double line */
			int lo = toward ? m + e : 0, hi = toward ? size : m - e + 1;
			int p = c - t / 2;
			if (!e) {       /* cover the crossing line's width, no more */
				int w0 = side0 ? (side0 == 2 ? 2 * t1 : t1) : 0;
				int w1 = side1 ? (side1 == 2 ? 2 * t1 : t1) : 0;
				int tt = w0 > w1 ? w0 : w1;
				lo = toward ? m - tt / 2 : 0;
				hi = toward ? size : m - tt / 2 + tt;
			}
			if (horiz)
				fill(lo, p, hi, p + t);
			else
				fill(p, lo, p + t, hi);
		}
	}
}

static void draw_block(unsigned cp)
{
	int n = cp - 0x2580, hw = W / 2, hh = H / 2;

	if (n == 0)
		fill(0, 0, W, hh);                              /* ▀ */
	else if (n <= 8)
		fill(0, H - H * n / 8, W, H);                   /* ▁..█ */
	else if (n <= 15)
		fill(0, 0, W * (16 - n) / 8, H);                /* ▉..▏ */
	else if (n == 16)
		fill(hw, 0, W, H);                              /* ▐ */
	else if (n <= 19) {                                     /* ░ ▒ ▓ */
		for (int y = 0; y < H; y++)
			for (int x = 0; x < W; x++)
				cell[y][x] = n == 17 ? (x % 2 == 0 && y % 2 == 0) :
					     n == 18 ? (x + y) % 2 == 0 :
						       !(x % 2 == 1 && y % 2 == 1);
	} else if (n == 20)
		fill(0, 0, W, H / 8);                           /* ▔ */
	else if (n == 21)
		fill(W - W / 8, 0, W, H);                       /* ▕ */
	else {                  /* quadrants: bits UL UR LL LR */
		static const uint8_t q[] = { 4, 8, 1, 13, 9, 7, 11, 2, 6, 14 };
		int b = q[n - 22];
		if (b & 1) fill(0, 0, hw, hh);
		if (b & 2) fill(hw, 0, W, hh);
		if (b & 4) fill(0, hh, hw, H);
		if (b & 8) fill(hw, hh, W, H);
	}
}

static FT_Face face;
static int scale, ascent;

/* The font's glyph for cp, its pixels scaled, on the baseline. */
static int draw_glyph(unsigned cp)
{
	FT_GlyphSlot s = face->glyph;
	FT_UInt gi = FT_Get_Char_Index(face, cp);

	if (!gi || FT_Load_Glyph(face, gi, FT_LOAD_DEFAULT) ||
	    (s->format != FT_GLYPH_FORMAT_BITMAP && FT_Render_Glyph(s, FT_RENDER_MODE_MONO)) ||
	    s->bitmap.pixel_mode != FT_PIXEL_MODE_MONO)
		return 0;
	for (unsigned r = 0; r < s->bitmap.rows; r++)
		for (unsigned c = 0; c < s->bitmap.width; c++) {
			if (!(s->bitmap.buffer[r * s->bitmap.pitch + c / 8] & 0x80 >> c % 8))
				continue;
			int x = (s->bitmap_left + (int)c) * scale, y = (ascent - s->bitmap_top + (int)r) * scale;
			for (int dy = 0; dy < scale; dy++)
				for (int dx = 0; dx < scale; dx++)
					if (x + dx >= 0 && x + dx < W && y + dy >= 0 && y + dy < H)
						cell[y + dy][x + dx] = 1;
		}
	return 1;
}

int main(int argc, char **argv)
{
	FT_Library lib;
	static uint8_t glyphs[MAXGLYPHS][MAXH * MAXW / 8];
	static unsigned uni[MAXGLYPHS][2];      /* code point(s) per glyph */
	int n = 0x7f, rowbytes;
	FILE *out;

	if (argc != 4 || (scale = atoi(argv[2])) < 1 || scale > 4) {
		fprintf(stderr, "usage: font2psf FONT SCALE OUT.psf\n");
		return 2;
	}
	if (FT_Init_FreeType(&lib) || FT_New_Face(lib, argv[1], 0, &face) ||
	    !face->num_fixed_sizes || FT_Select_Size(face, 0) || FT_Load_Char(face, 'M', FT_LOAD_DEFAULT)) {
		fprintf(stderr, "font2psf: %s: not a bitmap font with an M\n", argv[1]);
		return 1;
	}
	ascent = face->size->metrics.ascender >> 6;
	W = (face->glyph->advance.x >> 6) * scale;
	H = (ascent - (face->size->metrics.descender >> 6)) * scale;
	if (W < 4 || W > MAXW || H < 8 || H > MAXH) {
		fprintf(stderr, "font2psf: %s: cell %dx%d out of range\n", argv[1], W, H);
		return 1;
	}
	rowbytes = (W + 7) / 8;
	fprintf(stderr, "font2psf: %s x%d: %dx%d\n", argv[1], scale, W, H);

	/* ASCII keeps its own slots (0x20-0x7e); everything else from 0x7f,
	 * then 0x00-0x1f. */
	memset(uni, 0xff, sizeof uni);
	for (size_t r = 0; r < sizeof wanted / sizeof wanted[0]; r++)
		for (unsigned cp = wanted[r].lo; cp <= wanted[r].hi; cp++) {
			int slot = cp < 0x7f ? (int)cp : n;
			if (cp >= 0x7f && slot == 0x20) /* back at ASCII: full */
				goto full;
			memset(cell, 0, sizeof cell);
			if (cp >= 0x2500 && cp <= 0x257f) {
				if (!box[cp - 0x2500])
					continue;
				draw_box(cp);
			} else if (cp >= 0x2580 && cp <= 0x259f)
				draw_block(cp);
			else if (!draw_glyph(cp))
				continue;
			for (int y = 0; y < H; y++)
				for (int x = 0; x < W; x++)
					if (cell[y][x])
						glyphs[slot][y * rowbytes + x / 8] |= 0x80 >> x % 8;
			uni[slot][0] = cp;
			if (cp == '?')
				uni[slot][1] = 0xfffd;  /* shown for anything missing */
			if (cp >= 0x7f && ++n == MAXGLYPHS)
				n = 0;
		}
full:
	out = fopen(argv[3], "wb");
	if (!out)
		return 1;
	uint32_t hdr[8] = { 0x864ab572, 0, 32, 1, MAXGLYPHS, H * rowbytes, H, W };
	fwrite(hdr, sizeof hdr, 1, out);        /* PSF2 is little-endian */
	for (int i = 0; i < MAXGLYPHS; i++)
		fwrite(glyphs[i], H * rowbytes, 1, out);
	for (int i = 0; i < MAXGLYPHS; i++) {
		for (int k = 0; k < 2; k++) {
			unsigned c = uni[i][k];
			if (c == 0xffffffff)
				continue;
			if (c < 0x80)
				fputc(c, out);
			else if (c < 0x800) {
				fputc(0xc0 | c >> 6, out); fputc(0x80 | (c & 0x3f), out);
			} else {
				fputc(0xe0 | c >> 12, out); fputc(0x80 | (c >> 6 & 0x3f), out);
				fputc(0x80 | (c & 0x3f), out);
			}
		}
		fputc(0xff, out);
	}
	return fclose(out) != 0;
}

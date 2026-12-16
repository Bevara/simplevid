/*
 *  Decoders for Cinepak, Microsoft Video 1, Microsoft RLE and QuickTime's
 *  Animation, Video and Graphics - see simplevid.h.
 *
 *  Deliberately dependency-free: the C library only, so the same source can be
 *  compiled natively and checked against an independent decoder before being
 *  built as a side module.
 *
 *  The input is never trusted. Reads go through a cursor that returns zeros
 *  past the end and remembers it, and writes through put() and block(), which
 *  clip to the picture: a damaged frame gives a damaged picture, nothing else.
 */

#include <stdlib.h>
#include <string.h>

#include "simplevid.h"

typedef unsigned char u8;

typedef struct
{
	u8 c[4][3];           /* two by two pixels, RGB */
} CinepakVector;

typedef struct
{
	CinepakVector v1[256], v4[256];
} CinepakStrip;

#define CINEPAK_MAX_STRIPS 32

struct SimpleVid
{
	SimpleVidCodec codec;
	unsigned int width, height, depth;
	u8 palette[256][3];
	u8 *picture;
	CinepakStrip *strips;
	/* Graphics remembers the last colours it was given */
	u8 pairs[256][2], quads[256][4], octets[256][8];
};

/* ------------------------------------------------------------- input ---- */

typedef struct
{
	const u8 *p, *end;
	int overrun;
} Cursor;

static unsigned int rd8(Cursor *c)
{
	if (c->p < c->end)
		return *c->p++;
	c->overrun = 1;
	return 0;
}

static unsigned int rd16be(Cursor *c)
{
	unsigned int v = rd8(c) << 8;
	return v | rd8(c);
}

static unsigned int rd16le(Cursor *c)
{
	unsigned int v = rd8(c);
	return v | (rd8(c) << 8);
}

static unsigned int rd24be(Cursor *c)
{
	unsigned int v = rd16be(c) << 8;
	return v | rd8(c);
}

static unsigned int rd32be(Cursor *c)
{
	unsigned int v = rd16be(c) << 16;
	return v | rd16be(c);
}

static void skip(Cursor *c, size_t n)
{
	if ((size_t) (c->end - c->p) < n)
	{
		c->p = c->end;
		c->overrun = 1;
	}
	else
		c->p += n;
}

static size_t left(const Cursor *c)
{
	return (size_t) (c->end - c->p);
}

/* ------------------------------------------------------------ output ---- */

static void put(SimpleVid *d, int x, int y, const u8 *rgb)
{
	if (x >= 0 && y >= 0 && (unsigned int) x < d->width && (unsigned int) y < d->height)
		memcpy(d->picture + 3 * ((size_t) y * d->width + x), rgb, 3);
}

static void get(const SimpleVid *d, int x, int y, u8 *rgb)
{
	if (x >= 0 && y >= 0 && (unsigned int) x < d->width && (unsigned int) y < d->height)
		memcpy(rgb, d->picture + 3 * ((size_t) y * d->width + x), 3);
	else
		memset(rgb, 0, 3);
}

/* 5 bits per component, red highest, to 8: the low bits repeat the high ones,
 * so that 31 gives 255 */
static void rgb555(unsigned int v, u8 *rgb)
{
	unsigned int r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31;
	rgb[0] = (u8) ((r << 3) | (r >> 2));
	rgb[1] = (u8) ((g << 3) | (g >> 2));
	rgb[2] = (u8) ((b << 3) | (b >> 2));
}

static u8 clip8(int v)
{
	return (u8) (v < 0 ? 0 : v > 255 ? 255 : v);
}

/* ---------------------------------------------------------- palettes ---- */

static void grey_palette(SimpleVid *d, unsigned int bits, int white_first)
{
	unsigned int i, n = 1u << bits;
	for (i = 0; i < 256; i++)
	{
		unsigned int v = (i < n) ? i * 255 / (n - 1) : 255;
		memset(d->palette[i], (int) (white_first ? 255 - v : v), 3);
	}
}

/* The Macintosh's standard colour tables, for QuickTime pictures that name
 * none. The one of 8 bits is a 6x6x6 cube from white down, without its last
 * colour, then ramps of red, green, blue and grey, then black. */
static void mac_palette(SimpleVid *d, unsigned int bits)
{
	static const u8 two[2][3] = {{255, 255, 255}, {0, 0, 0}};
	static const u8 four[4][3] = {{255, 255, 255}, {0xAC, 0xAC, 0xAC}, {0x55, 0x55, 0x55}, {0, 0, 0}};
	static const u8 sixteen[16][3] = {
		{0xFF, 0xFF, 0xFF}, {0xFC, 0xF3, 0x05}, {0xFF, 0x64, 0x02}, {0xDD, 0x08, 0x06},
		{0xF2, 0x08, 0x84}, {0x46, 0x00, 0xA5}, {0x00, 0x00, 0xD4}, {0x02, 0xAB, 0xEA},
		{0x1F, 0xB7, 0x14}, {0x00, 0x64, 0x11}, {0x56, 0x2C, 0x05}, {0x90, 0x71, 0x3A},
		{0xC0, 0xC0, 0xC0}, {0x80, 0x80, 0x80}, {0x40, 0x40, 0x40}, {0x00, 0x00, 0x00}};
	static const u8 ramp[10] = {0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11};
	int i, c;

	switch (bits)
	{
	case 1:
		memcpy(d->palette, two, sizeof(two));
		return;
	case 2:
		memcpy(d->palette, four, sizeof(four));
		return;
	case 4:
		memcpy(d->palette, sixteen, sizeof(sixteen));
		return;
	}
	for (i = 0; i < 215; i++)
	{
		d->palette[i][0] = (u8) ((5 - i / 36) * 0x33);
		d->palette[i][1] = (u8) ((5 - (i / 6) % 6) * 0x33);
		d->palette[i][2] = (u8) ((5 - i % 6) * 0x33);
	}
	memset(d->palette[215], 0, 41 * 3);
	for (i = 0; i < 10; i++)
	{
		for (c = 0; c < 3; c++)
		{
			d->palette[215 + 10 * c + i][c] = ramp[i];
			d->palette[245 + i][c] = ramp[i];
		}
	}
}

/* QuickTime: a seed, flags, the index of the last entry, then 16-bit values
 * (index, red, green, blue). What follows the description of a track may also
 * be an atom, whose type is four letters where the flags and the index are. */
static int quicktime_palette(SimpleVid *d, const u8 *p, size_t size)
{
	Cursor c;
	unsigned int flags, last, i, index;

	if (!p || size < 16)
		return 0;
	c.p = p + 4;
	c.end = p + size;
	c.overrun = 0;
	flags = rd16be(&c);
	last = rd16be(&c);
	if ((flags & 0x7FFF) || last > 255 || left(&c) < 8 * ((size_t) last + 1))
		return 0;
	for (i = 0; i <= last; i++)
	{
		index = rd16be(&c);
		/* 0x8000: the entries are in order, their indices mean nothing */
		if ((flags & 0x8000) || index > 255)
			index = i;
		d->palette[index][0] = (u8) rd8(&c), rd8(&c);
		d->palette[index][1] = (u8) rd8(&c), rd8(&c);
		d->palette[index][2] = (u8) rd8(&c), rd8(&c);
	}
	return 1;
}

/* AVI: blue, green, red and a zero for each entry */
static int avi_palette(SimpleVid *d, const u8 *p, size_t size)
{
	size_t i, n = size / 4;
	if (!p || !n)
		return 0;
	for (i = 0; i < n && i < 256; i++)
	{
		d->palette[i][0] = p[4 * i + 2];
		d->palette[i][1] = p[4 * i + 1];
		d->palette[i][2] = p[4 * i];
	}
	return 1;
}

/* ----------------------------------------------------------- Cinepak ---- */

/* A picture is cut in strips, each with two books of up to 256 vectors of 2x2
 * pixels. A block of 4x4 is one vector enlarged (V1) or four side by side
 * (V4). Books carry over from one frame to the next, strip by strip. */

static void cinepak_book(SimpleVid *d, Cursor *c, CinepakVector *book, unsigned int id)
{
	int i, k, colour = !(id & 4), selective = id & 1;
	unsigned int flags = 0, mask = 0;

	for (i = 0; i < 256; i++)
	{
		if (selective)
		{
			mask >>= 1;
			if (!mask)
			{
				if (left(c) < 4)
					return;
				flags = rd32be(c);
				mask = 0x80000000u;
			}
			if (!(flags & mask))
				continue;
		}
		if (left(c) < (colour ? 6u : 4u))
			return;
		for (k = 0; k < 4; k++)
		{
			/* 8-bit Cinepak: the values are colours of the palette */
			u8 y = (u8) rd8(c);
			if (!colour && d->depth == 8)
				memcpy(book[i].c[k], d->palette[y], 3);
			else
				memset(book[i].c[k], y, 3);
		}
		if (colour)
		{
			int u = (signed char) rd8(c), v = (signed char) rd8(c);
			for (k = 0; k < 4; k++)
			{
				int y = book[i].c[k][0];
				book[i].c[k][0] = clip8(y + 2 * v);
				book[i].c[k][1] = clip8(y - u / 2 - v);
				book[i].c[k][2] = clip8(y + 2 * u);
			}
		}
	}
}

static void cinepak_put(SimpleVid *d, int x, int y, const CinepakVector *v)
{
	put(d, x, y, v->c[0]);
	put(d, x + 1, y, v->c[1]);
	put(d, x, y + 1, v->c[2]);
	put(d, x + 1, y + 1, v->c[3]);
}

static void cinepak_vectors(SimpleVid *d, Cursor *c, const CinepakStrip *s, unsigned int id,
                            int x1, int y1, int x2, int y2)
{
	unsigned int flags = 0, mask = 0;
	int x, y, i, j;

#define NEXT_FLAG() \
	do { \
		mask >>= 1; \
		if (!mask) \
		{ \
			if (left(c) < 4) \
				return; \
			flags = rd32be(c); \
			mask = 0x80000000u; \
		} \
	} while (0)

	for (y = y1; y < y2; y += 4)
	{
		for (x = x1; x < x2; x += 4)
		{
			int four = 0;
			if (id & 1) /* only some of the blocks are there */
			{
				NEXT_FLAG();
				if (!(flags & mask))
					continue;
			}
			if (!(id & 2))
			{
				NEXT_FLAG();
				four = (flags & mask) != 0;
			}
			if (left(c) < (four ? 4u : 1u))
				return;
			if (four)
			{
				cinepak_put(d, x, y, &s->v4[rd8(c)]);
				cinepak_put(d, x + 2, y, &s->v4[rd8(c)]);
				cinepak_put(d, x, y + 2, &s->v4[rd8(c)]);
				cinepak_put(d, x + 2, y + 2, &s->v4[rd8(c)]);
			}
			else
			{
				const CinepakVector *v = &s->v1[rd8(c)];
				for (j = 0; j < 4; j++)
				{
					for (i = 0; i < 4; i++)
						put(d, x + i, y + j, v->c[(j & 2) + (i >> 1)]);
				}
			}
		}
	}
#undef NEXT_FLAG
}

static int cinepak_decode(SimpleVid *d, const u8 *data, size_t size)
{
	Cursor c = {data, data + size, 0};
	unsigned int flags, length, strips, i;
	int y = 0;

	flags = rd8(&c);
	length = rd24be(&c);
	skip(&c, 4); /* the picture size: the container's is the one used */
	strips = rd16be(&c);
	if (c.overrun)
		return SIMPLEVID_ERR_BITSTREAM;
	/* Sega's FILM files put 2 or 6 more bytes here, and give a length that is
	 * not the one of the frame */
	if (length && length != size && (size % length) && left(&c) >= 6)
		skip(&c, (c.p[0] == 0xFE && !c.p[1] && !c.p[2] && c.p[3] == 6) ? 6 : 2);
	if (strips > CINEPAK_MAX_STRIPS)
		strips = CINEPAK_MAX_STRIPS;

	for (i = 0; i < strips; i++)
	{
		CinepakStrip *s = &d->strips[i];
		int x1, y1, x2, y2;
		unsigned int strip_size;
		Cursor sc;

		if (left(&c) < 12)
			return SIMPLEVID_ERR_BITSTREAM;
		skip(&c, 1);
		strip_size = rd24be(&c);
		y1 = (int) rd16be(&c);
		x1 = (int) rd16be(&c);
		y2 = (int) rd16be(&c);
		x2 = (int) rd16be(&c);
		/* a strip that starts at 0 follows the one before */
		if (!y1)
		{
			y1 = y;
			y2 += y;
		}
		y = y2;
		if (strip_size < 12)
			return SIMPLEVID_ERR_BITSTREAM;
		strip_size -= 12;
		if (strip_size > left(&c))
			strip_size = (unsigned int) left(&c);
		if (i && !(flags & 1))
			*s = d->strips[i - 1];

		sc.p = c.p;
		sc.end = c.p + strip_size;
		sc.overrun = 0;
		while (left(&sc) >= 4)
		{
			unsigned int id = rd8(&sc), n = rd24be(&sc);
			Cursor cc;
			if (n < 4)
				break;
			n -= 4;
			if (n > left(&sc))
				n = (unsigned int) left(&sc);
			cc.p = sc.p;
			cc.end = sc.p + n;
			cc.overrun = 0;
			switch (id)
			{
			case 0x20: case 0x21: case 0x24: case 0x25:
				cinepak_book(d, &cc, s->v4, id);
				break;
			case 0x22: case 0x23: case 0x26: case 0x27:
				cinepak_book(d, &cc, s->v1, id);
				break;
			case 0x30: case 0x31: case 0x32:
				cinepak_vectors(d, &cc, s, id, x1, y1, x2, y2);
				break;
			}
			skip(&sc, n);
		}
		skip(&c, strip_size);
	}
	return SIMPLEVID_OK;
}

/* ------------------------------------------------- Microsoft Video 1 ---- */

/* Blocks of 4x4 from the bottom of the picture up, of one, two or eight
 * colours, in 8-bit palette indices or in RGB 5-5-5. */

static void msvideo1_colour(SimpleVid *d, Cursor *c, u8 *rgb)
{
	if (d->depth == 8)
		memcpy(rgb, d->palette[rd8(c)], 3);
	else
		rgb555(rd16le(c), rgb);
}

static int msvideo1_decode(SimpleVid *d, const u8 *data, size_t size)
{
	Cursor c = {data, data + size, 0};
	unsigned int wide = d->width / 4, high = d->height / 4;
	unsigned int bx, by, skipped = 0;

	for (by = 0; by < high; by++)
	{
		for (bx = 0; bx < wide; bx++)
		{
			u8 colours[8][3];
			unsigned int a, b, flags, eight;
			int i, x = (int) bx * 4, y = (int) d->height - 1 - (int) by * 4, n;

			if (skipped)
			{
				skipped--;
				continue;
			}
			if (left(&c) < 2)
				return SIMPLEVID_ERR_BITSTREAM;
			a = rd8(&c);
			b = rd8(&c);
			if ((b & 0xFC) == 0x84)
			{
				/* this many blocks, this one included, do not change */
				skipped = ((b - 0x84) << 8) + a;
				if (skipped)
					skipped--;
				continue;
			}
			if (d->depth == 8 ? (b >= 0x80 && b < 0x90) : (b >= 0x80))
			{
				/* a single colour, given by the opcode itself */
				if (d->depth == 8)
					memcpy(colours[0], d->palette[a], 3);
				else
					rgb555((b << 8) | a, colours[0]);
				for (i = 0; i < 16; i++)
					put(d, x + (i & 3), y - (i >> 2), colours[0]);
				continue;
			}
			flags = (b << 8) | a;
			if (d->depth == 8)
				eight = b >= 0x90;
			else /* the first colour's unused bit tells */
				eight = (left(&c) >= 2) && (c.p[1] & 0x80);
			n = eight ? 8 : 2;
			for (i = 0; i < n; i++)
				msvideo1_colour(d, &c, colours[i]);
			if (c.overrun)
				return SIMPLEVID_ERR_BITSTREAM;
			for (i = 0; i < 16; i++, flags >>= 1)
			{
				int px = i & 3, py = i >> 2;
				int k = (flags & 1) ^ 1;
				if (eight) /* a pair of colours for each quarter */
					k += ((py & 2) << 1) + (px & 2);
				put(d, x + px, y - py, colours[k]);
			}
		}
	}
	return SIMPLEVID_OK;
}

/* ----------------------------------------------------- Microsoft RLE ---- */

static void msrle_pixel(SimpleVid *d, Cursor *c, u8 *rgb)
{
	switch (d->depth)
	{
	case 8:
		memcpy(rgb, d->palette[rd8(c)], 3);
		break;
	case 16:
		rgb555(rd16le(c), rgb);
		break;
	default: /* 24, 32 */
		rgb[2] = (u8) rd8(c);
		rgb[1] = (u8) rd8(c);
		rgb[0] = (u8) rd8(c);
		if (d->depth == 32)
			rd8(c);
	}
}

static int msrle_decode(SimpleVid *d, const u8 *data, size_t size)
{
	Cursor c = {data, data + size, 0};
	int x = 0, y = (int) d->height - 1, i;
	size_t row = (((size_t) d->width * d->depth + 31) / 32) * 4;
	u8 rgb[3];

	/* some encoders leave a frame as it is when coding it would not help */
	if (size == row * d->height)
	{
		for (y = 0; y < (int) d->height; y++)
		{
			c.p = data + row * (d->height - 1 - y);
			for (x = 0; x < (int) d->width; x++)
			{
				if (d->depth == 4)
					put(d, x, y, d->palette[(c.p[x >> 1] >> ((x & 1) ? 0 : 4)) & 15]);
				else
				{
					msrle_pixel(d, &c, rgb);
					put(d, x, y, rgb);
				}
			}
		}
		return SIMPLEVID_OK;
	}

	while (left(&c) >= 2)
	{
		unsigned int count = rd8(&c), code;
		if (count)
		{
			if (d->depth == 4)
			{
				code = rd8(&c);
				for (i = 0; i < (int) count; i++)
					put(d, x++, y, d->palette[(i & 1) ? (code & 15) : (code >> 4)]);
			}
			else
			{
				msrle_pixel(d, &c, rgb);
				for (i = 0; i < (int) count; i++)
					put(d, x++, y, rgb);
			}
			continue;
		}
		code = rd8(&c);
		if (code == 0) /* end of the line */
		{
			x = 0;
			y--;
		}
		else if (code == 1) /* end of the picture */
			return SIMPLEVID_OK;
		else if (code == 2) /* a move */
		{
			x += (int) rd8(&c);
			y -= (int) rd8(&c);
		}
		else if (d->depth == 4)
		{
			unsigned int bytes = (code + 1) / 2;
			for (i = 0; i < (int) code; i++)
			{
				u8 v = ((size_t) (i >> 1) < left(&c)) ? c.p[i >> 1] : 0;
				put(d, x++, y, d->palette[(i & 1) ? (v & 15) : (v >> 4)]);
			}
			skip(&c, bytes + (bytes & 1));
		}
		else
		{
			for (i = 0; i < (int) code; i++)
			{
				msrle_pixel(d, &c, rgb);
				put(d, x++, y, rgb);
			}
			if ((d->depth == 8) && (code & 1) && left(&c))
				skip(&c, 1);
		}
	}
	/* not every encoder writes the end of the picture */
	return c.overrun ? SIMPLEVID_ERR_BITSTREAM : SIMPLEVID_OK;
}

/* ----------------------------------------------- QuickTime Animation ---- */

/* Lines coded one by one, in units of one pixel from 16 bits up, and of 32
 * bits of pixels below; 16 pixels with one bit, which also has its own way of
 * moving from line to line. */

/* reads a unit, and returns the number of its pixels */
static int qtrle_unit(SimpleVid *d, Cursor *c, unsigned int bits, u8 unit[16][3])
{
	unsigned int v;
	int i, n;

	switch (bits)
	{
	case 16:
		rgb555(rd16be(c), unit[0]);
		return 1;
	case 32:
		rd8(c); /* alpha */
		/* fallthrough */
	case 24:
		unit[0][0] = (u8) rd8(c);
		unit[0][1] = (u8) rd8(c);
		unit[0][2] = (u8) rd8(c);
		return 1;
	case 1:
		v = rd16be(c) << 16;
		n = 16;
		break;
	default:
		v = rd32be(c);
		n = 32 / (int) bits;
		break;
	}
	for (i = 0; i < n; i++, v <<= bits)
		memcpy(unit[i], d->palette[v >> (32 - bits)], 3);
	return n;
}

static int qtrle_decode(SimpleVid *d, const u8 *data, size_t size)
{
	Cursor c = {data, data + size, 0};
	unsigned int bits = d->depth > 32 ? d->depth - 32 : d->depth, header;
	int per_unit = bits >= 16 ? 1 : bits == 1 ? 16 : 32 / (int) bits;
	int y = 0, lines = (int) d->height, x, i, n, code;
	u8 unit[16][3];

	/* shorter than its header: nothing changed */
	if (size < 8)
		return SIMPLEVID_OK;
	skip(&c, 4);
	header = rd16be(&c);
	if (header & 8)
	{
		y = (int) rd16be(&c);
		skip(&c, 2);
		lines = (int) rd16be(&c);
		skip(&c, 2);
	}

	if (bits == 1)
	{
		/* the high bit of a skip starts a line, the first one included */
		x = 0;
		y--;
		while (left(&c) >= 2)
		{
			unsigned int s = rd8(&c);
			code = (signed char) rd8(&c);
			if (!code)
				return SIMPLEVID_OK;
			if (s & 0x80)
			{
				y++;
				if (lines-- <= 0)
					return SIMPLEVID_OK;
				x = 0;
			}
			x += 16 * (int) (s & 0x7F);
			if (code == -1)
				continue;
			n = code < 0 ? 1 : code;
			while (n--)
			{
				int repeat = code < 0 ? -code : 1;
				qtrle_unit(d, &c, 1, unit);
				while (repeat--)
				{
					for (i = 0; i < 16; i++)
						put(d, x++, y, unit[i]);
				}
			}
		}
		return c.overrun ? SIMPLEVID_ERR_BITSTREAM : SIMPLEVID_OK;
	}

	for (; lines > 0 && y < (int) d->height; lines--, y++)
	{
		x = ((int) rd8(&c) - 1) * per_unit;
		while ((code = (signed char) rd8(&c)) != -1)
		{
			if (c.overrun)
				return SIMPLEVID_ERR_BITSTREAM;
			if (!code)
				x += ((int) rd8(&c) - 1) * per_unit;
			else if (code < 0)
			{
				n = qtrle_unit(d, &c, bits, unit);
				for (code = -code; code; code--)
				{
					for (i = 0; i < n; i++)
						put(d, x++, y, unit[i]);
				}
			}
			else
			{
				for (; code; code--)
				{
					n = qtrle_unit(d, &c, bits, unit);
					for (i = 0; i < n; i++)
						put(d, x++, y, unit[i]);
				}
			}
		}
	}
	return SIMPLEVID_OK;
}

/* ------------------------------------- QuickTime Video and Graphics ---- */

/* Both fill the picture with blocks of 4x4, from the top left corner */

typedef struct
{
	int x, y, count;
} Blocks;

static Blocks blocks_start(const SimpleVid *d)
{
	Blocks b = {0, 0, 0};
	b.count = (int) ((d->width + 3) / 4) * (int) ((d->height + 3) / 4);
	return b;
}

static void blocks_next(const SimpleVid *d, Blocks *b)
{
	b->count--;
	b->x += 4;
	if (b->x >= (int) d->width)
	{
		b->x = 0;
		b->y += 4;
	}
}

static int rpza_decode(SimpleVid *d, const u8 *data, size_t size)
{
	Cursor c = {data, data + size, 0};
	Blocks b = blocks_start(d);

	skip(&c, 4); /* 0xE1 and the size of the frame */
	while (b.count > 0 && left(&c))
	{
		unsigned int op = rd8(&c), a = 0, z = 0, idx;
		int n = (int) (op & 0x1F) + 1, i, k;
		u8 colours[4][3];

		if (!(op & 0x80))
		{
			/* the opcode is the first half of a colour */
			a = (op << 8) | rd8(&c);
			op = 0;
			n = 1;
			if (left(&c) && (*c.p & 0x80))
				op = 0x20;
		}
		switch (op & 0xE0)
		{
		case 0x80: /* not changed */
			while (n-- && b.count > 0)
				blocks_next(d, &b);
			break;
		case 0xA0: /* one colour */
			rgb555(rd16be(&c), colours[0]);
			for (; n && b.count > 0; n--, blocks_next(d, &b))
			{
				for (i = 0; i < 16; i++)
					put(d, b.x + (i & 3), b.y + (i >> 2), colours[0]);
			}
			break;
		case 0xC0: /* four colours: two given, two between them */
			a = rd16be(&c);
			/* fallthrough */
		case 0x20:
			z = rd16be(&c);
			idx = 0;
			for (k = 10; k >= 0; k -= 5)
			{
				unsigned int ca = (a >> k) & 31, cz = (z >> k) & 31;
				unsigned int lo = (11 * ca + 21 * cz) >> 5, hi = (21 * ca + 11 * cz) >> 5;
				colours[0][idx] = (u8) ((cz << 3) | (cz >> 2));
				colours[1][idx] = (u8) ((lo << 3) | (lo >> 2));
				colours[2][idx] = (u8) ((hi << 3) | (hi >> 2));
				colours[3][idx] = (u8) ((ca << 3) | (ca >> 2));
				idx++;
			}
			for (; n && b.count > 0; n--, blocks_next(d, &b))
			{
				if (left(&c) < 4)
					return SIMPLEVID_ERR_BITSTREAM;
				idx = rd32be(&c);
				for (i = 0; i < 16; i++)
					put(d, b.x + (i & 3), b.y + (i >> 2), colours[(idx >> (30 - 2 * i)) & 3]);
			}
			break;
		case 0x00: /* sixteen colours */
			if (left(&c) < 30)
				return SIMPLEVID_ERR_BITSTREAM;
			for (i = 0; i < 16; i++)
			{
				rgb555(i ? rd16be(&c) : a, colours[0]);
				put(d, b.x + (i & 3), b.y + (i >> 2), colours[0]);
			}
			blocks_next(d, &b);
			break;
		default:
			return SIMPLEVID_ERR_BITSTREAM;
		}
	}
	return (b.count > 0 || c.overrun) ? SIMPLEVID_ERR_BITSTREAM : SIMPLEVID_OK;
}

/* copies the block that comes `back` before this one */
static void smc_repeat(SimpleVid *d, const Blocks *b, int back)
{
	int i, wide = (int) ((d->width + 3) / 4);
	int at = (b->y / 4) * wide + b->x / 4 - back;
	u8 rgb[3];
	if (at < 0)
		return;
	for (i = 0; i < 16; i++)
	{
		get(d, (at % wide) * 4 + (i & 3), (at / wide) * 4 + (i >> 2), rgb);
		put(d, b->x + (i & 3), b->y + (i >> 2), rgb);
	}
}

static int smc_decode(SimpleVid *d, const u8 *data, size_t size)
{
	Cursor c = {data, data + size, 0};
	Blocks b = blocks_start(d);
	/* where the next colours go: each frame fills the tables anew */
	u8 pair = 0, quad = 0, octet = 0;

	skip(&c, 4);
	while (b.count > 0 && left(&c))
	{
		unsigned int op = rd8(&c), kind = op >> 4, f, g, h;
		int n, i;
		const u8 *colours;

		if (kind < 8) /* a long count takes a byte of its own */
			n = 1 + (int) ((kind & 1) ? rd8(&c) : (op & 15));
		else
			n = 1 + (int) (op & 15);

		switch (kind)
		{
		case 0: case 1: /* not changed */
			while (n-- && b.count > 0)
				blocks_next(d, &b);
			break;
		case 2: case 3: /* the block before, again */
			for (; n && b.count > 0; n--, blocks_next(d, &b))
				smc_repeat(d, &b, 1);
			break;
		case 4: case 5: /* the two blocks before, again */
			for (n *= 2; n && b.count > 0; n--, blocks_next(d, &b))
				smc_repeat(d, &b, 2);
			break;
		case 6: case 7: /* one colour */
			f = rd8(&c);
			for (; n && b.count > 0; n--, blocks_next(d, &b))
			{
				for (i = 0; i < 16; i++)
					put(d, b.x + (i & 3), b.y + (i >> 2), d->palette[f]);
			}
			break;
		case 8: case 9: /* two colours, new or from the table */
			if (kind == 8)
			{
				colours = d->pairs[pair];
				for (i = 0; i < 2; i++)
					d->pairs[pair][i] = (u8) rd8(&c);
				pair++;
			}
			else
				colours = d->pairs[rd8(&c)];
			for (; n && b.count > 0; n--, blocks_next(d, &b))
			{
				f = rd16be(&c);
				for (i = 0; i < 16; i++)
					put(d, b.x + (i & 3), b.y + (i >> 2), d->palette[colours[(f >> (15 - i)) & 1]]);
			}
			break;
		case 10: case 11: /* four */
			if (kind == 10)
			{
				colours = d->quads[quad];
				for (i = 0; i < 4; i++)
					d->quads[quad][i] = (u8) rd8(&c);
				quad++;
			}
			else
				colours = d->quads[rd8(&c)];
			for (; n && b.count > 0; n--, blocks_next(d, &b))
			{
				f = rd32be(&c);
				for (i = 0; i < 16; i++)
					put(d, b.x + (i & 3), b.y + (i >> 2), d->palette[colours[(f >> (30 - 2 * i)) & 3]]);
			}
			break;
		case 12: case 13: /* eight */
			if (kind == 12)
			{
				colours = d->octets[octet];
				for (i = 0; i < 8; i++)
					d->octets[octet][i] = (u8) rd8(&c);
				octet++;
			}
			else
				colours = d->octets[rd8(&c)];
			for (; n && b.count > 0; n--, blocks_next(d, &b))
			{
				/* 48 bits, three per pixel. The first half is 12 bits of each
				 * of the first two words, the second 12 of the third one and
				 * the 4 left in each. */
				f = rd16be(&c);
				g = rd16be(&c);
				h = rd16be(&c);
				{
					unsigned int top = ((f & 0xFFF0) << 8) | (g >> 4);
					unsigned int low = ((h & 0xFFF0) << 8) | ((f & 15) << 8) | ((g & 15) << 4) | (h & 15);
					for (i = 0; i < 16; i++)
						put(d, b.x + (i & 3), b.y + (i >> 2),
						    d->palette[colours[((i < 8 ? top : low) >> (21 - 3 * (i & 7))) & 7]]);
				}
			}
			break;
		case 14: /* every pixel */
			for (; n && b.count > 0; n--, blocks_next(d, &b))
			{
				if (left(&c) < 16)
					return SIMPLEVID_ERR_BITSTREAM;
				for (i = 0; i < 16; i++)
					put(d, b.x + (i & 3), b.y + (i >> 2), d->palette[rd8(&c)]);
			}
			break;
		default:
			return SIMPLEVID_ERR_BITSTREAM;
		}
		if (c.overrun)
			return SIMPLEVID_ERR_BITSTREAM;
	}
	return b.count > 0 ? SIMPLEVID_ERR_BITSTREAM : SIMPLEVID_OK;
}

/* --------------------------------------------------------------- API ---- */

SimpleVid *simplevid_open(SimpleVidCodec codec, unsigned int width, unsigned int height,
                          unsigned int depth, const unsigned char *extra, size_t extra_size, int *err)
{
	SimpleVid *d;
	int ok = 0, quicktime = 0;

	*err = SIMPLEVID_ERR_VARIANT;
	if (!width || !height || width > 16384 || height > 16384)
		return NULL;

	switch (codec)
	{
	case SIMPLEVID_CINEPAK:
		if (!depth || depth == 32)
			depth = 24;
		/* 40: grey, which is also what 24 gives without chroma */
		ok = (depth == 24 || depth == 8 || depth == 40);
		break;
	case SIMPLEVID_MSVIDEO1:
		if (!depth)
			depth = 16;
		ok = (depth == 8 || depth == 16);
		break;
	case SIMPLEVID_MSRLE:
		if (!depth)
			depth = 8;
		ok = (depth == 4 || depth == 8 || depth == 16 || depth == 24 || depth == 32);
		break;
	case SIMPLEVID_QTRLE:
		if (!depth)
			depth = 24;
		ok = (depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16 || depth == 24 || depth == 32
			|| depth == 33 || depth == 34 || depth == 36 || depth == 40);
		quicktime = 1;
		break;
	case SIMPLEVID_RPZA:
		ok = 1;
		break;
	case SIMPLEVID_SMC:
		if (!depth)
			depth = 8;
		ok = (depth == 8 || depth == 40);
		quicktime = 1;
		break;
	}
	if (!ok)
		return NULL;

	*err = SIMPLEVID_ERR_MEMORY;
	d = (SimpleVid *) calloc(1, sizeof(SimpleVid));
	if (!d)
		return NULL;
	d->codec = codec;
	d->width = width;
	d->height = height;
	d->depth = depth;
	d->picture = (u8 *) calloc((size_t) width * height, 3);
	if (codec == SIMPLEVID_CINEPAK)
		d->strips = (CinepakStrip *) calloc(CINEPAK_MAX_STRIPS, sizeof(CinepakStrip));
	if (!d->picture || (codec == SIMPLEVID_CINEPAK && !d->strips))
	{
		simplevid_close(d);
		return NULL;
	}

	if (depth > 32)
		grey_palette(d, depth - 32, 1); /* QuickTime's grey goes from white to black */
	else if (depth <= 8)
	{
		if (quicktime || codec == SIMPLEVID_CINEPAK)
		{
			mac_palette(d, depth);
			ok = quicktime_palette(d, extra, extra_size);
			if (!ok && !quicktime)
				avi_palette(d, extra, extra_size);
		}
		else
		{
			grey_palette(d, depth, 0);
			avi_palette(d, extra, extra_size);
		}
	}
	*err = SIMPLEVID_OK;
	return d;
}

int simplevid_decode(SimpleVid *d, const unsigned char *data, size_t size)
{
	if (!data || !size)
		return SIMPLEVID_OK;
	switch (d->codec)
	{
	case SIMPLEVID_CINEPAK:
		return cinepak_decode(d, data, size);
	case SIMPLEVID_MSVIDEO1:
		return msvideo1_decode(d, data, size);
	case SIMPLEVID_MSRLE:
		return msrle_decode(d, data, size);
	case SIMPLEVID_QTRLE:
		return qtrle_decode(d, data, size);
	case SIMPLEVID_RPZA:
		return rpza_decode(d, data, size);
	case SIMPLEVID_SMC:
		return smc_decode(d, data, size);
	}
	return SIMPLEVID_ERR_VARIANT;
}

const unsigned char *simplevid_picture(const SimpleVid *d)
{
	return d->picture;
}

void simplevid_close(SimpleVid *d)
{
	if (!d)
		return;
	free(d->picture);
	free(d->strips);
	free(d);
}

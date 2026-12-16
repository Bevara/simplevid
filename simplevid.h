/*
 *  Decoders for six video codecs of the 1990s: Cinepak, Microsoft Video 1 and
 *  Microsoft RLE, which AVI files carry, and Apple's Animation (RLE), Video
 *  (RPZA) and Graphics (SMC), which QuickTime files carry.
 *
 *  Each packs its picture into bytes, with no transform and no entropy coding:
 *  a run-length scheme, or blocks of 4x4 pixels built from a few colours. The
 *  implementations live in simplevid.c and are kept free of any GPAC or
 *  emscripten dependency so they can be compiled and tested natively.
 *
 *  A frame holds only what changed, so a decoder keeps the last picture. What
 *  comes out is always the same: tightly packed 24-bit RGB, top row first.
 *  The alpha channel of 32-bit Animation is dropped.
 */

#ifndef _SIMPLEVID_H_
#define _SIMPLEVID_H_

#include <stddef.h>

typedef enum
{
	SIMPLEVID_CINEPAK = 0,
	SIMPLEVID_MSVIDEO1,
	SIMPLEVID_MSRLE,
	SIMPLEVID_QTRLE,
	SIMPLEVID_RPZA,
	SIMPLEVID_SMC
} SimpleVidCodec;

typedef struct SimpleVid SimpleVid;

#define SIMPLEVID_OK              0
#define SIMPLEVID_ERR_MEMORY     -1
#define SIMPLEVID_ERR_BITSTREAM  -2   /* truncated or damaged: what could be read is in the picture */
#define SIMPLEVID_ERR_VARIANT    -3   /* a variant of the codec not handled here */

/* depth is the one the container gives: bits per pixel, and in QuickTime 33 to
 * 40 for 1 to 8 bits of grey. extra is what follows the description of the
 * track: the colour table of 1 to 8-bit pictures, in the form AVI or QuickTime
 * gives it. Without a table, QuickTime pictures take the Macintosh's standard
 * colours, as QuickTime does, and the others are shown in grey.
 * Returns NULL on failure, with the reason in *err. */
SimpleVid *simplevid_open(SimpleVidCodec codec, unsigned int width, unsigned int height,
                          unsigned int depth, const unsigned char *extra, size_t extra_size, int *err);

/* Applies a frame to the picture. An empty frame changes nothing. */
int simplevid_decode(SimpleVid *dec, const unsigned char *data, size_t size);

/* The picture: width * height * 3 bytes, valid until the next call. */
const unsigned char *simplevid_picture(const SimpleVid *dec);

void simplevid_close(SimpleVid *dec);

#endif

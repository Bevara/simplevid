/*
 *			GPAC - Multimedia Framework C SDK
 *
 *  This file is part of GPAC / decoder filter for the video codecs of the 1990s.
 *
 *  Cinepak, Microsoft Video 1 and Microsoft RLE come from AVI files (avidmx),
 *  QuickTime's Animation, Video and Graphics, and Cinepak again, from QuickTime
 *  files (isobmff). The decoders are in simplevid.c; this file connects them
 *  to the pids:
 *   - the size, the depth and the colour table are the container's: none of
 *     these codecs repeats them all in its frames;
 *   - the output is 24-bit RGB, with a column or a row added when a dimension
 *     is odd, as the 4:2:0 conversion that comes before a video encoder needs
 *     even ones.
 */

#include <emscripten/emscripten.h>
#include <gpac/filters.h>
#include <gpac/constants.h>
#include <string.h>

#include "simplevid.h"

typedef struct
{
	GF_FilterPid *ipid, *opid;
	SimpleVid *dec;
	u32 width, height, out_width, out_height;
	Bool has_picture;
	u32 nb_bad;
} GF_SimpleVidCtx;

static const struct
{
	u32 fourcc;
	SimpleVidCodec codec;
} CODECS[] = {
	{GF_4CC('c', 'v', 'i', 'd'), SIMPLEVID_CINEPAK},
	{GF_4CC('C', 'V', 'I', 'D'), SIMPLEVID_CINEPAK},
	{GF_4CC('C', 'R', 'A', 'M'), SIMPLEVID_MSVIDEO1},
	{GF_4CC('c', 'r', 'a', 'm'), SIMPLEVID_MSVIDEO1},
	{GF_4CC('M', 'S', 'V', 'C'), SIMPLEVID_MSVIDEO1},
	{GF_4CC('m', 's', 'v', 'c'), SIMPLEVID_MSVIDEO1},
	{GF_4CC('W', 'H', 'A', 'M'), SIMPLEVID_MSVIDEO1},
	{GF_4CC('w', 'h', 'a', 'm'), SIMPLEVID_MSVIDEO1},
	/* AVI has a number there, 1 or 2: avidmx names it */
	{GF_4CC('m', 'r', 'l', 'e'), SIMPLEVID_MSRLE},
	{GF_4CC('r', 'l', 'e', ' '), SIMPLEVID_QTRLE},
	{GF_4CC('r', 'p', 'z', 'a'), SIMPLEVID_RPZA},
	{GF_4CC('a', 'z', 'p', 'r'), SIMPLEVID_RPZA},
	{GF_4CC('s', 'm', 'c', ' '), SIMPLEVID_SMC},
};

static u32 simplevid_prop(GF_FilterPid *pid, u32 code)
{
	const GF_PropertyValue *p = gf_filter_pid_get_property(pid, code);
	return p ? p->value.uint : 0;
}

static GF_Err simplevid_configure_pid(GF_Filter *filter, GF_FilterPid *pid, Bool is_remove)
{
	const GF_PropertyValue *p;
	GF_SimpleVidCtx *ctx = gf_filter_get_udta(filter);
	u32 i, fourcc, depth, nb_codecs = sizeof(CODECS) / sizeof(CODECS[0]);
	int err;

	if (is_remove)
	{
		if (ctx->opid)
			gf_filter_pid_remove(ctx->opid);
		ctx->opid = ctx->ipid = NULL;
		return GF_OK;
	}
	if (!gf_filter_pid_check_caps(pid))
		return GF_NOT_SUPPORTED;
	ctx->ipid = pid;

	fourcc = simplevid_prop(pid, GF_PROP_PID_CODECID);
	for (i = 0; (i < nb_codecs) && (CODECS[i].fourcc != fourcc); i++)
		;
	if (i == nb_codecs)
		return GF_NOT_SUPPORTED;

	ctx->width = simplevid_prop(pid, GF_PROP_PID_WIDTH);
	ctx->height = simplevid_prop(pid, GF_PROP_PID_HEIGHT);
	depth = simplevid_prop(pid, GF_PROP_PID_BIT_DEPTH_Y);
	p = gf_filter_pid_get_property(pid, GF_PROP_PID_DECODER_CONFIG);

	simplevid_close(ctx->dec);
	ctx->has_picture = GF_FALSE;
	ctx->dec = simplevid_open(CODECS[i].codec, ctx->width, ctx->height, depth,
		p ? p->value.data.ptr : NULL, p ? p->value.data.size : 0, &err);
	if (!ctx->dec)
	{
		if (err == SIMPLEVID_ERR_MEMORY)
			return GF_OUT_OF_MEM;
		GF_LOG(GF_LOG_ERROR, GF_LOG_CODEC, ("[SimpleVid] %s at %ux%u, depth %u, is not supported\n", gf_4cc_to_str(fourcc), ctx->width, ctx->height, depth));
		return GF_NOT_SUPPORTED;
	}
	ctx->out_width = ctx->width + (ctx->width & 1);
	ctx->out_height = ctx->height + (ctx->height & 1);

	if (!ctx->opid)
		ctx->opid = gf_filter_pid_new(filter);
	gf_filter_pid_copy_properties(ctx->opid, pid);
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_STREAM_TYPE, &PROP_UINT(GF_STREAM_VISUAL));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_CODECID, &PROP_UINT(GF_CODECID_RAW));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_PIXFMT, &PROP_UINT(GF_PIXEL_RGB));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_WIDTH, &PROP_UINT(ctx->out_width));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_HEIGHT, &PROP_UINT(ctx->out_height));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_STRIDE, &PROP_UINT(ctx->out_width * 3));
	/* the depth and the colour table were the input's */
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_BIT_DEPTH_Y, NULL);
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_DECODER_CONFIG, NULL);
	return GF_OK;
}

static void simplevid_copy(const GF_SimpleVidCtx *ctx, u8 *output)
{
	const u8 *picture = simplevid_picture(ctx->dec);
	u32 y, in_line = ctx->width * 3, out_line = ctx->out_width * 3;

	for (y = 0; y < ctx->out_height; y++)
	{
		const u8 *line = picture + (size_t) ((y < ctx->height) ? y : ctx->height - 1) * in_line;
		memcpy(output, line, in_line);
		if (out_line > in_line)
			memcpy(output + in_line, line + in_line - 3, 3);
		output += out_line;
	}
}

static GF_Err simplevid_process(GF_Filter *filter)
{
	GF_FilterPacket *pck, *dst_pck;
	const u8 *data;
	u8 *output;
	u32 size;
	int err;
	GF_SimpleVidCtx *ctx = gf_filter_get_udta(filter);

	if (!ctx->ipid)
		return GF_OK;
	pck = gf_filter_pid_get_packet(ctx->ipid);
	if (!pck)
	{
		if (gf_filter_pid_is_eos(ctx->ipid))
		{
			gf_filter_pid_set_eos(ctx->opid);
			return GF_EOS;
		}
		return GF_OK;
	}

	data = gf_filter_pck_get_data(pck, &size);
	err = simplevid_decode(ctx->dec, data, size);
	if (err != SIMPLEVID_OK)
	{
		/* what could be read is in the picture: show it rather than stop */
		if (!ctx->nb_bad)
			GF_LOG(GF_LOG_WARNING, GF_LOG_CODEC, ("[SimpleVid] Damaged frame (%u bytes), decoded in part\n", size));
		ctx->nb_bad++;
	}

	dst_pck = gf_filter_pck_new_alloc(ctx->opid, ctx->out_width * ctx->out_height * 3, &output);
	if (!dst_pck)
	{
		gf_filter_pid_drop_packet(ctx->ipid);
		return GF_OUT_OF_MEM;
	}
	simplevid_copy(ctx, output);
	gf_filter_pck_merge_properties(pck, dst_pck);
	gf_filter_pck_set_sap(dst_pck, GF_FILTER_SAP_1); /* a whole picture, whatever the input frame held */
	gf_filter_pck_set_dependency_flags(dst_pck, 0);
	gf_filter_pck_send(dst_pck);
	gf_filter_pid_drop_packet(ctx->ipid);
	return GF_OK;
}

static void simplevid_finalize(GF_Filter *filter)
{
	GF_SimpleVidCtx *ctx = gf_filter_get_udta(filter);
	simplevid_close(ctx->dec);
	ctx->dec = NULL;
}

static const GF_FilterCapability SimpleVidCaps[] = {
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_VISUAL),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('c', 'v', 'i', 'd')),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('C', 'V', 'I', 'D')),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('C', 'R', 'A', 'M')),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('c', 'r', 'a', 'm')),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('M', 'S', 'V', 'C')),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('m', 's', 'v', 'c')),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('W', 'H', 'A', 'M')),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('w', 'h', 'a', 'm')),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('m', 'r', 'l', 'e')),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('r', 'l', 'e', ' ')),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('r', 'p', 'z', 'a')),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('a', 'z', 'p', 'r')),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('s', 'm', 'c', ' ')),
	CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_VISUAL),
	CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_CODECID, GF_CODECID_RAW),
};

GF_FilterRegister SimpleVidRegister = {
	.name = "simplevid",
	GF_FS_SET_DESCRIPTION("Decoder for the video codecs of the 1990s")
	GF_FS_SET_HELP("This filter decodes Cinepak, Microsoft Video 1, Microsoft RLE and QuickTime Animation (RLE), Video (RPZA) and Graphics (SMC) to RGB.")
	.private_size = sizeof(GF_SimpleVidCtx),
	SETCAPS(SimpleVidCaps),
	.configure_pid = simplevid_configure_pid,
	.process = simplevid_process,
	.finalize = simplevid_finalize,
};

const GF_FilterRegister *EMSCRIPTEN_KEEPALIVE simplevid_register(GF_FilterSession *session)
{
	return &SimpleVidRegister;
}

#include "filter_register.h"
__attribute__((constructor))
void register_simplevid(void) {
	gf_filter_auto_register("simplevid", simplevid_register);
}

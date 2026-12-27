/*
 * nb_fontrt_rt.c -- 可选字体的 nbapp 侧：nbfont.nbl 模块 + 字体文件。
 * 只接受「等宽 + 中英文 2:1」的字体（编辑器布局是 8 px 一格的 frame）。
 */
#include "nb_common.h"
#include "nb_port.h"
#include "nb_fontrt.h"

#undef NB_BLACK
#undef NB_WHITE
#include <nbapp.h>

typedef struct nbfont_host {
	unsigned abi;
	void *(*alloc)(unsigned);
	void (*free)(void *);
	void *(*open)(const char *path, const char *mode);
	int (*read)(void *f, void *dst, int bytes);
	int (*seek)(void *f, int off, int whence);
	void (*close)(void *f);
	int (*lib_open)(const char *name, unsigned required, const char *file,
			void **out);
	void *(*lib_entry)(void *lib, int idx);
	void (*lib_close)(void *lib);
} nbfont_host;

typedef struct nbfont_fb {
	unsigned *px;
	int w, h, stride;
} nbfont_fb;

static nb_lib g_lib;
static int g_lib_ok;
static void *g_face;
static char g_err[64];

/* --- 「这个字体有没有这个字形」：SCF1 的码点表 / TTF 的 cmap ------------
 * 没有的字形回落到内置 Unifont（16 px 的中文）—— 这样 PrimeSans-Mono 这种
 * 只有拉丁的等宽 TTF 也能用：拉丁 8 px、中文还是 16 px，2:1 不变。 */
static const unsigned char *g_bytes;
static unsigned g_bytes_len;
static int g_has_kind;			/* 0 = SCF1 码点表，1 = TTF cmap */
static const unsigned char *g_cps;
static unsigned g_cps_n;
static const unsigned char *g_cmap;
static unsigned g_cmap_fmt;

static unsigned rd16(const unsigned char *p)
{
	return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static unsigned rd32(const unsigned char *p)
{
	return (unsigned)p[0] | ((unsigned)p[1] << 8) |
	       ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

/* SFNT (TTF) 的表结构是 **大端**（SCF1 是小端）：读 cmap 必须分开用。 */
static unsigned rd16be(const unsigned char *p)
{
	return ((unsigned)p[0] << 8) | (unsigned)p[1];
}

static unsigned rd32be(const unsigned char *p)
{
	return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) |
	       ((unsigned)p[2] << 8) | (unsigned)p[3];
}

static int scf_has(unsigned cp)
{
	unsigned lo = 0, hi = g_cps_n;

	while (lo < hi) {
		unsigned mid = (lo + hi) / 2;
		unsigned v = rd16(g_cps + mid * 2);

		if (v == cp)
			return 1;
		if (v < cp)
			lo = mid + 1;
		else
			hi = mid;
	}
	return 0;
}

static int cmap4_has(unsigned cp)
{
	const unsigned char *s = g_cmap;
	unsigned segx2 = rd16be(s + 6), seg = segx2 / 2, i;
	const unsigned char *endc = s + 14;
	const unsigned char *startc = endc + segx2 + 2;
	const unsigned char *delta = startc + segx2;
	const unsigned char *range = delta + segx2;

	for (i = 0; i < seg; i++) {
		unsigned e = rd16be(endc + i * 2);

		if (cp > e)
			continue;
		{
			unsigned st = rd16be(startc + i * 2);

			if (cp < st)
				return 0;
			if (rd16be(range + i * 2) == 0) {
				unsigned d = rd16be(delta + i * 2);

				return ((cp + d) & 0xFFFF) != 0;
			}
			{
				unsigned off = (unsigned)((range + i * 2) - s) +
					       rd16be(range + i * 2) +
					       (cp - st) * 2;
				unsigned g = rd16be(s + off);
				unsigned d = rd16be(delta + i * 2);

				return ((g + d) & 0xFFFF) != 0;
			}
		}
	}
	return 0;
}

static int cmap12_has(unsigned cp)
{
	const unsigned char *s = g_cmap;
	unsigned n = rd32be(s + 12), i;

	for (i = 0; i < n; i++) {
		const unsigned char *g = s + 16 + i * 12;
		unsigned st = rd32be(g), en = rd32be(g + 4), gi = rd32be(g + 8);

		if (cp >= st && cp <= en)
			return (gi + (cp - st)) != 0;
		if (cp < st)
			return 0;
	}
	return 0;
}

static int find_cmap(const unsigned char *b, unsigned n)
{
	unsigned ntab, i, off = 0, best4 = 0, best12 = 0;

	if (n < 12)
		return 0;
	ntab = rd16be(b + 4);
	for (i = 0; i < ntab; i++) {
		unsigned rec = 12 + i * 16;

		if (rec + 16 > n)
			break;
		if (b[rec] == 'c' && b[rec + 1] == 'm' && b[rec + 2] == 'a' &&
		    b[rec + 3] == 'p') {
			off = rd32be(b + rec + 8);
			break;
		}
	}
	if (!off || off + 4 > n)
		return 0;
	{
		unsigned nsub = rd16be(b + off + 2), j;

		for (j = 0; j < nsub; j++) {
			unsigned rec = off + 4 + j * 8;
			unsigned plat, enc, sub, fmt;

			if (rec + 8 > n)
				break;
			plat = rd16be(b + rec);
			enc = rd16be(b + rec + 2);
			sub = off + rd32be(b + rec + 4);
			if (sub + 4 > n)
				continue;
			fmt = rd16be(b + sub);
			if (fmt == 12) {
				if (plat == 3 && enc == 10) {
					g_cmap = b + sub;
					g_cmap_fmt = 12;
					return 1;
				}
				if (!best12)
					best12 = sub;
			} else if (fmt == 4) {
				if (plat == 3 && enc == 1)
					best4 = sub;
				else if (!best4)
					best4 = sub;
			}
		}
		if (best12) {
			g_cmap = b + best12;
			g_cmap_fmt = 12;
			return 1;
		}
		if (best4) {
			g_cmap = b + best4;
			g_cmap_fmt = 4;
			return 1;
		}
	}
	return 0;
}

int nb_fontrt_has(unsigned cp)
{
	if (!g_face)
		return 0;
	if (g_has_kind == 0)
		return scf_has(cp);
	if (g_cmap_fmt == 4)
		return cmap4_has(cp);
	if (g_cmap_fmt == 12)
		return cmap12_has(cp);
	return 0;
}

static int (*p_bind)(const nbfont_host *);
static void *(*p_open)(const char *, unsigned, unsigned, int, int *);
static int (*p_close)(void *);
static int (*p_measure)(void *, const char *);
static int (*p_draw)(void *, int, int, const char *, unsigned,
		     const nbfont_fb *, int);

static void *h_alloc(unsigned n) { return nb_alloc(n); }
static void *h_open(const char *p, const char *m) { return nb_open(p, m); }
static int h_read(void *f, void *d, int n) { return nb_read(f, d, n); }
static int h_seek(void *f, int o, int w) { return nb_seek(f, o, w); }
static void h_close(void *f) { nb_close(f); }

static int h_lib_open(const char *name, unsigned req, const char *file,
		      void **out)
{
	nb_lib *l;

	(void)file;
	l = (nb_lib *)nb_alloc((uint32_t)sizeof(nb_lib));
	if (!l)
		return -1;
	if (nb_lib_open_req(l, name, req) != NB_LIB_OK) {
		nb_free(l);
		return -1;
	}
	*out = l;
	return 0;
}

static void *h_lib_entry(void *lib, int idx) { return nb_lib_entry((nb_lib *)lib, idx); }
static void h_lib_close(void *lib) { nb_lib_close((nb_lib *)lib); nb_free(lib); }

static nbfont_host g_host = {
	1u, h_alloc, nb_free, h_open, h_read, h_seek, h_close,
	h_lib_open, h_lib_entry, h_lib_close
};

const char *nb_fontrt_error(void) { return g_err; }

static int fontrt_bind(void)
{
	if (g_lib_ok)
		return 0;
	if (nb_lib_open_req(&g_lib, "nbfont.nbl", NBL_VER(1, 0)) != NB_LIB_OK) {
		nb_str_copy(g_err, sizeof g_err, "nbfont.nbl 打不开", -1);
		return -1;
	}
	p_bind = (int (*)(const nbfont_host *))nb_lib_entry(&g_lib, 1);
	p_open = (void *(*)(const char *, unsigned, unsigned, int, int *))
		 nb_lib_entry(&g_lib, 2);
	p_close = (int (*)(void *))nb_lib_entry(&g_lib, 3);
	p_measure = (int (*)(void *, const char *))nb_lib_entry(&g_lib, 5);
	p_draw = (int (*)(void *, int, int, const char *, unsigned,
			  const nbfont_fb *, int))nb_lib_entry(&g_lib, 6);
	if (!p_bind || !p_open || !p_close || !p_measure || !p_draw) {
		nb_str_copy(g_err, sizeof g_err, "nbfont 入口表不全", -1);
		return -1;
	}
	if (p_bind(&g_host) != 0) {
		nb_str_copy(g_err, sizeof g_err, "nbfont bind 失败", -1);
		return -1;
	}
	g_lib_ok = 1;
	return 0;
}

int nb_fontrt_open(const char *spec)
{
	static const int pxs[] = { 16, 13, 14, 12, 15, 11, 10, 17, 18, 20, 9, 8 };
	char path[128];
	unsigned char hdr[4];
	void *fh;
	int sz, err = 0, i, blen = 0;

	if (!spec || !spec[0])
		return -1;
	if (g_face)
		nb_fontrt_close();
	if (fontrt_bind() != 0)
		return -1;
	if (nb_strcmp(spec, "sc-font") == 0) {
		if (!nb_res_path("sc-font", NBL_VER(1, 0), "scfont.bin", path,
				 (unsigned)sizeof path)) {
			nb_str_copy(g_err, sizeof g_err, "sc-font 资源没有", -1);
			return -1;
		}
	} else if (nb_strcmp(spec, "prime-sans-mono") == 0 ||
		   nb_strcmp(spec, "primesans-mono") == 0 ||
		   nb_strcmp(spec, "mono") == 0) {
		if (!nb_res_path("prime-sans", NBL_VER(1, 0),
				 "PrimeSans-Mono.ttf", path,
				 (unsigned)sizeof path)) {
			nb_str_copy(g_err, sizeof g_err, "prime-sans 资源没有", -1);
			return -1;
		}
	} else {
		nb_str_copy(path, sizeof path, spec, -1);
	}
	fh = nb_open(path, "rb");
	if (!fh) {
		nb_str_copy(g_err, sizeof g_err, "字体文件打不开", -1);
		return -1;
	}
	sz = nb_size(fh);
	if (sz <= 0) {
		nb_close(fh);
		nb_str_copy(g_err, sizeof g_err, "字体文件为空", -1);
		return -1;
	}
	{
		int got = nb_read(fh, hdr, 4);

		nb_close(fh);
		if (got < 4)
			return -1;
	}
	if (g_bytes) {
		nb_free((void *)g_bytes);
		g_bytes = 0;
	}
	g_bytes = (const unsigned char *)nb_file_slurp(path, &blen, 0);
	g_bytes_len = (unsigned)blen;

	if (hdr[0] == 'S' && hdr[1] == 'C' && hdr[2] == 'F' &&
	    hdr[3] == '1') {
		g_has_kind = 0;
		g_cps = g_bytes ? g_bytes + 12 : 0;
		g_cps_n = g_bytes ? rd32(g_bytes + 4) : 0;
		g_face = p_open(path, 0, (unsigned)sz, 16, &err);
	} else {
		g_has_kind = 1;
		g_cmap = 0;
		g_cmap_fmt = 0;
		if (g_bytes)
			find_cmap(g_bytes, g_bytes_len);
		for (i = 0; i < (int)(sizeof pxs / sizeof pxs[0]); i++) {
			g_face = p_open(path, 0, (unsigned)sz, pxs[i], &err);
			if (!g_face)
				continue;
			if (p_measure(g_face, "i") == 8 &&
			    p_measure(g_face, "W") == 8 &&
			    p_measure(g_face, "iW") == 16)
				break;
			p_close(g_face);
			g_face = 0;
		}
	}
	if (!g_face) {
		nb_str_copy(g_err, sizeof g_err, "nbfont_open 失败", -1);
		return -1;
	}
	/* 等宽 8 px + 2:1：拉丁必须 8/16；中文字形有的话必须 16（没有就回落内置） */
	if (p_measure(g_face, "i") != 8 || p_measure(g_face, "W") != 8 ||
	    p_measure(g_face, "iW") != 16 ||
	    (nb_fontrt_has(0x4E2D) && p_measure(g_face, "中") != 16)) {
		p_close(g_face);
		g_face = 0;
		nb_str_copy(g_err, sizeof g_err,
			    "只支持等宽且中英文 2:1 的字体", -1);
		return -2;
	}
	g_err[0] = 0;
	return 0;
}

void nb_fontrt_close(void)
{
	if (g_face) {
		p_close(g_face);
		g_face = 0;
	}
	if (g_bytes) {
		nb_free((void *)g_bytes);
		g_bytes = 0;
	}
	g_bytes_len = 0;
	g_cps = 0;
	g_cps_n = 0;
	g_cmap = 0;
	g_cmap_fmt = 0;
}

int nb_fontrt_active(void) { return g_face != 0; }

static int cp_utf8(unsigned cp, char *b)
{
	if (cp < 0x80) {
		b[0] = (char)cp;
		return 1;
	}
	if (cp < 0x800) {
		b[0] = (char)(0xC0 | (cp >> 6));
		b[1] = (char)(0x80 | (cp & 0x3F));
		return 2;
	}
	if (cp < 0x10000) {
		b[0] = (char)(0xE0 | (cp >> 12));
		b[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
		b[2] = (char)(0x80 | (cp & 0x3F));
		return 3;
	}
	b[0] = (char)(0xF0 | (cp >> 18));
	b[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
	b[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
	b[3] = (char)(0x80 | (cp & 0x3F));
	return 4;
}

int nb_fontrt_width(unsigned cp)
{
	char b[5];
	int n;

	if (!g_face)
		return 8;
	n = cp_utf8(cp, b);
	b[n] = 0;
	return p_measure(g_face, b) == 16 ? 16 : 8;
}

int nb_fontrt_is_half(unsigned cp)
{
	char b[5];
	int n;

	if (!g_face || cp < 0x80)
		return 1;
	n = cp_utf8(cp, b);
	b[n] = 0;
	return p_measure(g_face, b) == 16 ? 0 : 1;
}

void nb_fontrt_draw(int x, int y, unsigned cp, nb_u32 colour)
{
	nbfont_fb fb;
	char b[5];
	int n;

	if (!g_face)
		return;
	n = cp_utf8(cp, b);
	b[n] = 0;
	fb.px = (unsigned *)nb_screen_back();
	fb.w = nb_screen_width();
	fb.h = nb_screen_height();
	fb.stride = fb.w;
	/* scale=2：16 px 高，字顶 = baseline - 12 → baseline = y + 12 */
	p_draw(g_face, x, y + 12, b, colour, &fb, 2);
}

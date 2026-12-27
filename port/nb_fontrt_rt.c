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
	char path[128];
	void *fh;
	int sz, err = 0;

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
	} else {
		nb_str_copy(path, sizeof path, spec, -1);
	}
	fh = nb_open(path, "rb");
	if (!fh) {
		nb_str_copy(g_err, sizeof g_err, "字体文件打不开", -1);
		return -1;
	}
	sz = nb_size(fh);
	nb_close(fh);
	if (sz <= 0) {
		nb_str_copy(g_err, sizeof g_err, "字体文件为空", -1);
		return -1;
	}
	g_face = p_open(path, 0, (unsigned)sz, 16, &err);
	if (!g_face) {
		nb_str_copy(g_err, sizeof g_err, "nbfont_open 失败", -1);
		return -1;
	}
	/* 只接受等宽 + 中英文 2:1（编辑器是 8 px 一格的布局） */
	if (p_measure(g_face, "i") != 8 || p_measure(g_face, "W") != 8 ||
	    p_measure(g_face, "iW") != 16 || p_measure(g_face, "中") != 16) {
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

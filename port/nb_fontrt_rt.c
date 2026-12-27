/*
 * nb_fontrt_rt.c -- 可选字体的 nbapp 侧：nbfont.nbl 模块 + 字体文件。
 *
 * 编辑器是 8 px 一格的 frame 布局，所以字体必须是「等宽 + 中英文 2:1」。
 * 可以给**两个**字体（setting.json 的 "font"）：
 *
 *   "SourceCodePro-Semibold.ttf,prime-sans"
 *     ↑ 拉丁（要 i/W 都是 8 px）      ↑ 中文（要 中 = 16 px）
 *
 * 只有一个（没有逗号）就是原来那样：一个面管两边，没有的字形回落内置
 * Unifont。某个面缺字形时，那个字也回落内置 —— 所以「拉丁 TTF + 中文 TTF」
 * 和「只给拉丁」都成立，2:1 不变。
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
static char g_err[64];

/* 一个已打开的字体面 + 它的 cmap（「有没有这个字形」用） */
typedef struct face_rec {
	void *face;
	const unsigned char *bytes;	/* 整份字体文件（查 cmap 用） */
	unsigned len;
	int has_kind;			/* 0 = SCF1 码点表，1 = TTF cmap */
	const unsigned char *cps;
	unsigned cps_n;
	const unsigned char *cmap;
	unsigned cmap_fmt;
} face_rec;

static face_rec g_latin, g_cjk;

static int (*p_bind)(const nbfont_host *);
static void *(*p_open)(const char *, unsigned, unsigned, int, int *);
static int (*p_close)(void *);
static int (*p_measure)(void *, const char *);
static int (*p_draw)(void *, int, int, const char *, unsigned,
		     const nbfont_fb *, int);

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

static int scf_has(const face_rec *f, unsigned cp)
{
	unsigned lo = 0, hi = f->cps_n;

	while (lo < hi) {
		unsigned mid = (lo + hi) / 2;
		unsigned v = rd16(f->cps + mid * 2);

		if (v == cp)
			return 1;
		if (v < cp)
			lo = mid + 1;
		else
			hi = mid;
	}
	return 0;
}

static int cmap4_has(const face_rec *f, unsigned cp)
{
	const unsigned char *s = f->cmap;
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

static int cmap12_has(const face_rec *f, unsigned cp)
{
	const unsigned char *s = f->cmap;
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

static int find_cmap(face_rec *f)
{
	const unsigned char *b = f->bytes;
	unsigned n = f->len, ntab, i, off = 0, best4 = 0, best12 = 0;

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
					f->cmap = b + sub;
					f->cmap_fmt = 12;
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
			f->cmap = b + best12;
			f->cmap_fmt = 12;
			return 1;
		}
		if (best4) {
			f->cmap = b + best4;
			f->cmap_fmt = 4;
			return 1;
		}
	}
	return 0;
}

static int face_has(const face_rec *f, unsigned cp)
{
	if (!f->face)
		return 0;
	if (f->has_kind == 0)
		return scf_has(f, cp);
	if (f->cmap_fmt == 4)
		return cmap4_has(f, cp);
	if (f->cmap_fmt == 12)
		return cmap12_has(f, cp);
	return 0;
}

/* 这个码点用哪个面：中文区（>= U+2E80）走 cjk，其余走 latin；没装的那个
 * 用另一个顶上（单字体模式）。 */
static const face_rec *face_for(unsigned cp)
{
	const face_rec *want = (cp >= 0x2E80) ? &g_cjk : &g_latin;
	const face_rec *other = (cp >= 0x2E80) ? &g_latin : &g_cjk;

	if (want->face)
		return want;
	return other->face ? other : 0;
}

const char *nb_fontrt_error(void) { return g_err; }

int nb_fontrt_has(unsigned cp)
{
	const face_rec *f = face_for(cp);

	return f && face_has(f, cp);
}

/* ---- nbfont 的宿主表（内存/文件/模块都由 nbapp 提供） ---- */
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

/* 一个字体名 -> 设备上的路径；认几个内置别名，其余当应用目录里的文件名 */
static int font_path(const char *name, char *path, unsigned cap)
{
	if (nb_strcmp(name, "sc-font") == 0)
		return nb_res_path("sc-font", NBL_VER(1, 0), "scfont.bin", path, cap);
	if (nb_strcmp(name, "prime-sans") == 0 ||
	    nb_strcmp(name, "prime-sans-regular") == 0)
		return nb_res_path("prime-sans", NBL_VER(1, 0), "PrimeSans.ttf",
				   path, cap);
	if (nb_strcmp(name, "prime-sans-mono") == 0 ||
	    nb_strcmp(name, "primesans-mono") == 0 ||
	    nb_strcmp(name, "mono") == 0)
		return nb_res_path("prime-sans", NBL_VER(1, 0),
				   "PrimeSans-Mono.ttf", path, cap);
	nb_str_copy(path, (int)cap, name, -1);
	return 1;
}

/* 打开一个字体面。is_cjk: 只要「中 = 16 px」；否则要「i = W = 8 px」。 */
static int open_face(face_rec *f, const char *name, int is_cjk)
{
	static const int pxs[] = { 16, 13, 14, 12, 15, 11, 10, 17, 18, 20, 9, 8 };
	char path[128];
	unsigned char hdr[4];
	void *fh;
	int sz, err = 0, i, blen = 0;

	if (!font_path(name, path, (unsigned)sizeof path)) {
		nb_str_copy(g_err, sizeof g_err, "字体资源没有", -1);
		return -1;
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
	if (nb_read(fh, hdr, 4) < 4) {
		nb_close(fh);
		return -1;
	}
	nb_close(fh);
	f->bytes = (const unsigned char *)nb_file_slurp(path, &blen, 0);
	f->len = (unsigned)blen;
	f->has_kind = (hdr[0] == 'S' && hdr[1] == 'C' && hdr[2] == 'F' &&
		       hdr[3] == '1') ? 0 : 1;
	f->cmap = 0;
	f->cmap_fmt = 0;
	if (f->has_kind == 0) {
		f->cps = f->bytes ? f->bytes + 12 : 0;
		f->cps_n = f->bytes ? rd32(f->bytes + 4) : 0;
	} else if (f->bytes) {
		find_cmap(f);
	}
	for (i = 0; i < (int)(sizeof pxs / sizeof pxs[0]); i++) {
		f->face = p_open(path, 0, (unsigned)sz, pxs[i], &err);
		if (!f->face)
			continue;
		if (is_cjk) {
			if (p_measure(f->face, "中") == 16)
				break;
		} else if (p_measure(f->face, "i") == 8 &&
			   p_measure(f->face, "W") == 8 &&
			   p_measure(f->face, "iW") == 16) {
			break;
		}
		p_close(f->face);
		f->face = 0;
	}
	if (!f->face) {
		nb_str_copy(g_err, sizeof g_err,
			    is_cjk ? "中文面：没有 16 px 的字形" : "拉丁面：不是 8 px 等宽",
			    -1);
		return -1;
	}
	return 0;
}

static void close_face(face_rec *f)
{
	if (f->face) {
		p_close(f->face);
		f->face = 0;
	}
	if (f->bytes) {
		nb_free((void *)f->bytes);
		f->bytes = 0;
	}
	f->len = 0;
	f->cps = 0;
	f->cps_n = 0;
	f->cmap = 0;
	f->cmap_fmt = 0;
}

int nb_fontrt_open(const char *spec)
{
	char a[64], b[64];
	int i = 0, j = 0;

	if (!spec || !spec[0])
		return -1;
	if (g_latin.face || g_cjk.face)
		nb_fontrt_close();
	if (fontrt_bind() != 0)
		return -1;
	/* "latin,cjk" 两个面；没有逗号 = 一个面管两边 */
	while (spec[i] && spec[i] != ',' && i < 63)
		a[i] = spec[i], i++;
	a[i] = 0;
	if (spec[i] == ',') {
		i++;
		while (spec[i] && j < 63)
			b[j++] = spec[i++];
	}
	b[j] = 0;
	if (!a[0]) {
		nb_str_copy(g_err, sizeof g_err, "字体名为空", -1);
		return -1;
	}
	if (open_face(&g_latin, a, 0) != 0) {
		nb_fontrt_close();
		return -1;
	}
	if (b[0] && open_face(&g_cjk, b, 1) != 0) {
		nb_fontrt_close();
		return -1;
	}
	/* 单字体模式：它若带中文，也得是 16 px（2:1） */
	if (!g_cjk.face && face_has(&g_latin, 0x4E2D) &&
	    p_measure(g_latin.face, "中") != 16) {
		nb_fontrt_close();
		nb_str_copy(g_err, sizeof g_err,
			    "只支持等宽且中英文 2:1 的字体", -1);
		return -2;
	}
	g_err[0] = 0;
	return 0;
}

void nb_fontrt_close(void)
{
	close_face(&g_latin);
	close_face(&g_cjk);
}

int nb_fontrt_active(void)
{
	return g_latin.face != 0 || g_cjk.face != 0;
}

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
	const face_rec *f = face_for(cp);
	char b[5];
	int n;

	if (!f)
		return 8;
	n = cp_utf8(cp, b);
	b[n] = 0;
	return p_measure(f->face, b) == 16 ? 16 : 8;
}

int nb_fontrt_is_half(unsigned cp)
{
	const face_rec *f = face_for(cp);
	char b[5];
	int n;

	if (!f || cp < 0x80)
		return 1;
	n = cp_utf8(cp, b);
	b[n] = 0;
	return p_measure(f->face, b) == 16 ? 0 : 1;
}

void nb_fontrt_draw(int x, int y, unsigned cp, nb_u32 colour)
{
	const face_rec *f = face_for(cp);
	nbfont_fb fb;
	char b[5];
	int n;

	if (!f)
		return;
	n = cp_utf8(cp, b);
	b[n] = 0;
	fb.px = (unsigned *)nb_screen_back();
	fb.w = nb_screen_width();
	fb.h = nb_screen_height();
	fb.stride = fb.w;
	/* scale=2：16 px 高，字顶 = baseline - 12 → baseline = y + 12 */
	p_draw(f->face, x, y + 12, b, colour, &fb, 2);
}

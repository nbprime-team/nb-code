/*
 * nb_term_rt.c -- 终端的运行时（nbapp SDK 这一侧）：
 *   ls           —— nb_dir_*
 *   lua          —— nblua 模块（nblua_open/eval/run/last_error/set_output）
 *   tcc / run    —— nbtcc 模块 + elfrun（nb_elfrun.c）
 * nb_term.c 是纯屏幕；这里才 include <nbapp.h>。
 */
#include "nb_common.h"
#include "nb_port.h"
#include "nb_term.h"
#include "nb_elfrun.h"

#undef NB_BLACK
#undef NB_WHITE
#include <nbapp.h>
#include <nbapp_diag.h>

#include "nbterm.h"   /* nbterm 模块的 ABI（宿主表 + 入口序号） */

static nb_lib g_tlib;
static int g_tok;
static int (*p_t_version)(void);
static int (*p_t_bind)(const nbterm_host *);
static void (*p_t_reset)(void);
static void (*p_t_setdir)(const char *);
static void (*p_t_key)(int, int);
static void (*p_t_exec)(const char *);
static void (*p_t_draw)(int, int, int, int, unsigned, unsigned);
static const char *(*p_t_cwd)(void);
static const char *(*p_t_prompt)(void);
static int (*p_t_repl)(void);

static void rt_copy(char *dst, unsigned cap, const char *src)
{
	unsigned i = 0;

	if (!cap)
		return;
	while (src && src[i] && i + 1 < cap) {
		dst[i] = src[i];
		i++;
	}
	dst[i] = 0;
}

/* ---- ls ---------------------------------------------------------------- */

int nb_term_rt_ls(const char *path, char *out, unsigned cap)
{
	nb_dir d;
	char name[128];
	unsigned size;
	int isdir;
	unsigned n = 0;

	if (!out || cap < 8)
		return -1;
	out[0] = 0;
	if (!path || !nb_dir_open(&d, path))
		return -1;
	while (nb_dir_next(&d, name, (unsigned)sizeof name, &size, &isdir)) {
		unsigned k = 0;

		if (n + 24 >= cap)
			break;
		out[n++] = isdir ? 'd' : '-';
		out[n++] = ' ';
		while (name[k] && n + 12 < cap)
			out[n++] = name[k++];
		if (!isdir) {
			char b[16];
			int j = 0, v = (int)size;

			nb_fmt_int(b, sizeof b, v);
			out[n++] = ' ';
			out[n++] = ' ';
			out[n++] = ' ';
			for (j = 0; b[j] && n + 2 < cap; ++j)
				out[n++] = b[j];
		}
		out[n++] = '\n';
	}
	nb_dir_close(&d);
	out[n] = 0;
	return (int)n;
}

/* ---- lua --------------------------------------------------------------- */

typedef struct lua_mem {
	void *(*alloc)(unsigned);
	void (*free)(void *);
	void *(*realloc)(void *, unsigned);
} lua_mem;

static nb_lib g_lualib;
static int g_lualib_ok;
static void *g_lua;			/* nblua * */
static char g_lua_out[1024];
static unsigned g_lua_n;
static lua_mem g_lua_mem;		/* nblua keeps the pointer: static, not stack */

static void *(*p_lua_open)(const lua_mem *, unsigned);
static void (*p_lua_close)(void *);
static int (*p_lua_run)(void *, const char *, const char *);
static const char *(*p_lua_err)(void *);
static void (*p_lua_setout)(void (*)(const char *, unsigned));
static int (*p_lua_eval)(void *, const char *);

static void *l_alloc(unsigned n) { return nb_alloc(n); }
static void l_free(void *p) { nb_free(p); }
static void *l_realloc(void *p, unsigned n) { return nb_realloc(p, n); }

static void lua_sink(const char *s, unsigned n)
{
	unsigned i;

	for (i = 0; i < n && g_lua_n + 1 < sizeof g_lua_out; i++)
		g_lua_out[g_lua_n++] = s[i];
	g_lua_out[g_lua_n] = 0;
}

static int lua_ensure(void)
{
	if (g_lua)
		return 0;
	if (!g_lualib_ok) {
		if (nb_lib_open_req(&g_lualib, "nblua.nbl", NBL_VER(1, 0)) != NB_LIB_OK)
			return -1;
		p_lua_open = (void *(*)(const lua_mem *, unsigned))nb_lib_entry(&g_lualib, 0);
		p_lua_close = (void (*)(void *))nb_lib_entry(&g_lualib, 1);
		p_lua_run = (int (*)(void *, const char *, const char *))nb_lib_entry(&g_lualib, 2);
		p_lua_err = (const char *(*)(void *))nb_lib_entry(&g_lualib, 3);
		p_lua_setout = (void (*)(void (*)(const char *, unsigned)))nb_lib_entry(&g_lualib, 5);
		p_lua_eval = (int (*)(void *, const char *))nb_lib_entry(&g_lualib, 6);
		if (!p_lua_open || !p_lua_close || !p_lua_run || !p_lua_err ||
		    !p_lua_setout || !p_lua_eval)
			return -1;
		g_lualib_ok = 1;
	}
	g_lua_mem.alloc = l_alloc;
	g_lua_mem.free = l_free;
	g_lua_mem.realloc = l_realloc;
	p_lua_setout(lua_sink);
	g_lua = p_lua_open(&g_lua_mem, 262144);
	return g_lua ? 0 : -1;
}

int nb_term_rt_lua(const char *line, int is_expr, char *out, unsigned cap)
{
	int rc;

	if (cap)
		out[0] = 0;
	if (lua_ensure() != 0) {
		rt_copy(out, cap, "无法装载 nblua 模块 (C:\\nblibs\\nblua\\...)");
		return -1;
	}
	g_lua_n = 0;
	g_lua_out[0] = 0;
	rc = is_expr ? p_lua_eval(g_lua, line)
		     : p_lua_run(g_lua, line, "=term");
	if (rc != 0) {
		const char *e = p_lua_err(g_lua);

		if (e && e[0]) {
			rt_copy(out, cap, e);
			return rc;
		}
	}
	rt_copy(out, cap, g_lua_out);
	return rc;
}

void nb_term_rt_lua_close(void)
{
	if (g_lua) {
		p_lua_close(g_lua);
		g_lua = 0;
	}
}

/* ---- tcc --------------------------------------------------------------- */

typedef struct tcc_host {
	unsigned abi;
	void *(*alloc)(unsigned);
	void (*free)(void *);
	void *(*realloc)(void *, unsigned);
	unsigned (*alloc_size)(void *);
	void (*log)(const char *);
} tcc_host;

static nb_lib g_tcclib;
static int g_tcc_ok;
static int (*p_tcc_sethost)(const tcc_host *);
static int (*p_tcc_compile)(const char *, const char *, const char *,
			    const char *const *, int);
static const char *(*p_tcc_err)(void);
static void (*p_tcc_release)(void);

static unsigned h_alloc_size(void *p) { return (unsigned)nb_alloc_size(p); }

static tcc_host g_thost = { 1, l_alloc, l_free, l_realloc, h_alloc_size, 0 };

static int tcc_ensure(void)
{
	if (g_tcc_ok)
		return 0;
	if (nb_lib_open_req(&g_tcclib, "nbtcc.nbl", NBL_VER(1, 0)) != NB_LIB_OK)
		return -1;
	p_tcc_sethost = (int (*)(const tcc_host *))nb_lib_entry(&g_tcclib, 1);
	p_tcc_compile = (int (*)(const char *, const char *, const char *,
				 const char *const *, int))nb_lib_entry(&g_tcclib, 2);
	p_tcc_err = (const char *(*)(void))nb_lib_entry(&g_tcclib, 3);
	p_tcc_release = (void (*)(void))nb_lib_entry(&g_tcclib, 4);
	if (!p_tcc_sethost || !p_tcc_compile || !p_tcc_err)
		return -1;
	if (p_tcc_sethost(&g_thost) != 0)
		return -1;
	g_tcc_ok = 1;
	return 0;
}

int nb_term_rt_tcc(const char *src_path, const char *out_path,
		   const char *entry, char *msg, unsigned cap)
{
	static const char *const rtn[4] = { "rt_core.o", "rt_svc.o",
					    "rt_aeabi.o", "rt_math.o" };
	char rtp[4][128];
	const char *files[4];
	char opts[160];
	char *src;
	int len = 0, i, nf = 0, rc, k = 0;

	if (cap)
		msg[0] = 0;
	src = nb_file_slurp(src_path, &len, 0);
	if (!src) {
		rt_copy(msg, cap, "读不到源文件");
		return -2;
	}
	if (tcc_ensure() != 0) {
		nb_free(src);
		rt_copy(msg, cap, "无法装载 nbtcc 模块 (C:\\nblibs\\nbtcc\\...)");
		return -3;
	}
	{
		const char *pre = "-nostdlib -shared -Wl,-e,";

		while (pre[k] && k < (int)sizeof opts - 2) {
			opts[k] = pre[k];
			k++;
		}
		for (i = 0; entry && entry[i] && k < (int)sizeof opts - 1; i++)
			opts[k++] = entry[i];
		/* 头文件和链接目标文件在同一个资源包 tcc-rt 里（PC 端 / 器端同一份）：
		 *   C:\nbres\tcc-rt\1.0\inc            -> -I
		 *   C:\nbres\tcc-rt\1.0\rt_*.o        -> 链接输入
		 * 找不到资源包时退回 <app>\include（老布局）。 */
		{
			char ip[160];
			int e, last = -1;

			/* nb_res_path 只拼路径、不检查文件在不在：设备上没装带 inc/ 的
			 * tcc-rt 时它会"成功"但目录不存在 → tcc 报找不到 stdio.h。
			 * 所以真去 open 一下，打不开就走 <app>\include 的回退。 */
			void *tf = NB_NULL;

			if (nb_res_path("tcc-rt", NBL_VER(1, 0), "inc\\stdio.h",
					ip, (unsigned)sizeof ip))
				tf = nb_open(ip, "rb");
			if (tf) {
				nb_close(tf);
				for (e = 0; ip[e]; e++)
					if (ip[e] == '\\') last = e;
				if (last > 0) ip[last] = 0;
				opts[k++] = ' '; opts[k++] = '-'; opts[k++] = 'I';
				for (e = 0; ip[e] && k < (int)sizeof opts - 1; e++)
					opts[k++] = ip[e];
			} else {
				const char *ad = nb_app_dir();
				const char *suf = " -I";
				const char *inc = "\\include";

				for (i = 0; suf[i] && k < (int)sizeof opts - 1; i++)
					opts[k++] = suf[i];
				for (i = 0; ad && ad[i] && k < (int)sizeof opts - 1; i++)
					opts[k++] = ad[i];
				for (i = 0; inc[i] && k < (int)sizeof opts - 1; i++)
					opts[k++] = inc[i];
			}
		}
		opts[k] = 0;
	}
	for (i = 0; i < 4; i++) {
		if (nb_res_path("tcc-rt", NBL_VER(1, 0), rtn[i], rtp[i],
				(unsigned)sizeof rtp[i]))
			files[nf++] = rtp[i];
	}
	rc = p_tcc_compile(src, out_path, opts, files, nf);
	if (rc != 0) {
		const char *e = p_tcc_err();

		rt_copy(msg, cap, e ? e : "compile failed");
	}
	nb_free(src);
	return rc;
}

/* ---- run --------------------------------------------------------------- */

int nb_term_rt_run(const char *elf_path, char *out, unsigned cap)
{
	unsigned char *img, *mem = 0;
	unsigned memsz = 0, entry = 0;
	int len = 0, lr, rc;

	if (cap)
		out[0] = 0;
	img = (unsigned char *)nb_file_slurp(elf_path, &len, 0);
	if (!img) {
		rt_copy(out, cap, "读不到 ELF");
		return -2;
	}
	lr = nb_elf_load(img, (unsigned)len, &mem, &memsz, &entry);
	nb_free(img);
	if (lr != 0) {
		rt_copy(out, cap, "ELF 装载失败");
		return -10 + lr;
	}
	{
		int (*fn)(unsigned, unsigned) = (int (*)(unsigned, unsigned))entry;

		rc = fn(0, 0);
	}
	{
		const unsigned char *data = 0;
		unsigned count = 0, ring = 0;

		if (nb_elf_find_log(mem, memsz, &data, &count, &ring))
			nb_elf_read_log(data, 32768, count, out, cap);
	}
	nb_free(mem);
	(void)rc;
	return 0;
}

/* 用完就把模块放掉：nbtcc 418 KB、nblua 138 KB，占着 arena 的很大一块。
 * （Shell 也是每条命令 release_tcc/release_lua；不还就会把 arena 顶满，
 *  顶满了 nb_alloc 回落固件堆 -> 退出时 nb_leak_bytes != 0 -> returned 199） */
void nb_term_rt_lua_release(void)
{
	if (g_lua) {
		p_lua_close(g_lua);
		g_lua = 0;
	}
	/* 无条件关：入口表不全等「开了一半」的失败路径上 g_lualib_ok 还是 0，
	 * 但模块块已经装进 arena 了。nb_lib_close 对零值结构也安全。 */
	nb_lib_close(&g_lualib);
	g_lualib_ok = 0;
	g_lualib.base = 0;
	p_lua_open = 0;
	p_lua_close = 0;
	p_lua_run = 0;
	p_lua_err = 0;
	p_lua_setout = 0;
	p_lua_eval = 0;
}

void nb_term_rt_tcc_release(void)
{
	if (g_tcc_ok && p_tcc_release)
		p_tcc_release();
	nb_lib_close(&g_tcclib);		/* 同上：失败半开也要还 */
	g_tcc_ok = 0;
	g_tcclib.base = 0;
	p_tcc_sethost = 0;
	p_tcc_compile = 0;
	p_tcc_err = 0;
	p_tcc_release = 0;
}

void nb_term_rt_close(void)
{
	nb_term_rt_lua_release();
	nb_term_rt_tcc_release();
}

/* ---- nbterm 模块的宿主回调 ---------------------------------------- */

static int cb_list(void *ctx, const char *path, char *out, unsigned cap)
{
	(void)ctx;
	return nb_term_rt_ls(path, out, cap);
}

static char *cb_slurp(void *ctx, const char *path, int *len)
{
	(void)ctx;
	return nb_file_slurp(path, len, 0);
}

static void cb_release(void *ctx, void *p)
{
	(void)ctx;
	nb_free(p);
}

static int cb_lua(void *ctx, const char *src, int is_expr, char *out, unsigned cap)
{
	(void)ctx;
	return nb_term_rt_lua(src, is_expr, out, cap);
}

static void cb_lua_close(void *ctx)
{
	(void)ctx;
	nb_term_rt_lua_release();
}

static int cb_tcc(void *ctx, const char *src, const char *out, const char *entry,
		  char *msg, unsigned cap)
{
	(void)ctx;
	return nb_term_rt_tcc(src, out, entry, msg, cap);
}

static void cb_tcc_close(void *ctx)
{
	(void)ctx;
	nb_term_rt_tcc_release();
}

static int cb_elf(void *ctx, const char *path, char *out, unsigned cap)
{
	(void)ctx;
	return nb_term_rt_run(path, out, cap);
}

static void cb_leave(void *ctx)
{
	(void)ctx;
	nb_term_leave();
}

static nbterm_host g_nbterm_host = {
	NBTERM_HOST_ABI, 0,
	nb_term_cb_fill, nb_term_cb_text, nb_term_cb_text_w,
	cb_list, cb_slurp, cb_release,
	cb_lua, cb_lua_close, cb_tcc, cb_tcc_close, cb_elf,
	cb_leave
};

/* ---- rt 入口（src/nb_term.c 调这些） ---- */

int nb_term_rt_open(void)
{
	if (g_tok)
		return 0;
	if (nb_lib_open_req(&g_tlib, "nbterm.nbl", NBL_VER(1, 0)) != NB_LIB_OK)
		return -1;
	p_t_version = (int (*)(void))nb_lib_entry(&g_tlib, 0);
	p_t_bind = (int (*)(const nbterm_host *))nb_lib_entry(&g_tlib, 1);
	p_t_reset = (void (*)(void))nb_lib_entry(&g_tlib, 2);
	p_t_setdir = (void (*)(const char *))nb_lib_entry(&g_tlib, 3);
	p_t_key = (void (*)(int, int))nb_lib_entry(&g_tlib, 4);
	p_t_exec = (void (*)(const char *))nb_lib_entry(&g_tlib, 5);
	p_t_draw = (void (*)(int, int, int, int, unsigned, unsigned))nb_lib_entry(&g_tlib, 6);
	p_t_cwd = (const char *(*)(void))nb_lib_entry(&g_tlib, 7);
	p_t_prompt = (const char *(*)(void))nb_lib_entry(&g_tlib, 8);
	p_t_repl = (int (*)(void))nb_lib_entry(&g_tlib, 9);
	if (!p_t_bind || !p_t_key || !p_t_exec || !p_t_draw || !p_t_cwd ||
	    !p_t_setdir) {
		nb_lib_close(&g_tlib);
		return -1;
	}
	if (p_t_bind(&g_nbterm_host) != 0) {
		nb_lib_close(&g_tlib);
		return -1;
	}
	if (p_t_reset)
		p_t_reset();
	g_tok = 1;
	return 0;
}

void nb_term_rt_key(int what, int ch) { if (g_tok) p_t_key(what, ch); }
void nb_term_rt_exec(const char *cmd) { if (g_tok && cmd) p_t_exec(cmd); }

void nb_term_rt_draw(int x, int y, int w, int h, unsigned fg, unsigned bg)
{
	if (g_tok)
		p_t_draw(x, y, w, h, fg, bg);
}

void nb_term_rt_set_dir(const char *path) { if (g_tok && path) p_t_setdir(path); }
const char *nb_term_rt_cwd(void) { return g_tok ? p_t_cwd() : ""; }
const char *nb_term_rt_prompt(void) { return g_tok ? p_t_prompt() : "> "; }
int nb_term_rt_repl(void) { return g_tok ? p_t_repl() : 0; }

void nb_term_rt_mod_close(void)
{
	if (!g_tok)
		return;
	nb_term_rt_close();		/* lua / tcc 模块先放掉 */
	nb_lib_close(&g_tlib);
	g_tok = 0;
}

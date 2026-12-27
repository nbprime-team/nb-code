/*
 * nb_ime_rt.c -- SuperChinese 1.1 的 nbapp 侧：superchinese.nbl + sc-dict。
 *
 * 词典整块读进 nb_alloc 的内存，sc_open 只记指针，之后查询是纯查表。
 * 学习表 / 联想表 / 用户词库是本文件里的静态数组（9 KB bss），退出时写
 * <app>\ime.dat，下次启动读回来 —— 持久化是宿主的活（模块自己零 IO）。
 */
#include "nb_common.h"
#include "nb_port.h"
#include "nb_ime.h"

#undef NB_BLACK
#undef NB_WHITE
#include <nbapp.h>

/* ---- 与 sc.h 1.1 逐字一致的布局（模块按指针收这些表） ---- */
#define SC_LEARN_MAX	128
#define SC_NEXT_MAX	64
#define SC_USER_MAX	64

typedef struct sc_hit {
	unsigned cp[NB_IME_MAXCP + 1];
	unsigned char len, consumed, bound, src;
	short score;
} sc_hit;

typedef struct sc_learn {
	unsigned int h;
	unsigned char keylen, bound, textlen, count;
	char text[20];
} sc_learn;

typedef struct sc_next {
	unsigned int h;
	unsigned char len, count;
	char text[20];
} sc_next;

typedef struct sc_userword {
	char key[32];
	unsigned char bound, weight;
	char text[24];
} sc_userword;

typedef struct sc_ctx {
	sc_learn *learn;   unsigned nlearn;
	sc_next *next;     unsigned nnext;
	sc_userword *user; unsigned nuser;
	const char *prev;
	unsigned flags;
} sc_ctx;

#define SC_F_ABBREV	1u
#define SC_F_LEARN	2u
#define SC_F_SENTENCE	8u

static nb_lib g_lib;
static int g_ok;
static int (*p_open)(const void *, unsigned);
static void (*p_close)(void);
static int (*p_query_ctx)(const char *, const sc_ctx *, sc_hit *, int);
static void (*p_commit)(sc_ctx *, const char *, int, unsigned, const char *);
static int (*p_predict)(const sc_ctx *, const char *, char (*)[NB_IME_PRED_LEN], int);
static int (*p_user_add)(sc_ctx *, const char *, const char *);

static void *g_dict;
static unsigned g_dict_size;

static sc_learn g_learn[SC_LEARN_MAX];
static sc_next g_next[SC_NEXT_MAX];
static sc_userword g_user[SC_USER_MAX];
static sc_ctx g_ctx;
static char g_prev[24];
static sc_hit g_hit[NB_IME_NCAND];

/* ---- ime.dat：magic + 版本 + 三张表（原样写，结构体布局就是格式） ---- */
typedef struct ime_hdr {
	char magic[4];
	unsigned ver;
	unsigned nlearn, nnext, nuser;
} ime_hdr;

static const char IME_MAGIC[4] = { 'N', 'B', 'I', 'M' };

static void ime_save(void)
{
	ime_hdr h;
	void *f;

	if (!g_ok)
		return;
	h.magic[0] = IME_MAGIC[0]; h.magic[1] = IME_MAGIC[1];
	h.magic[2] = IME_MAGIC[2]; h.magic[3] = IME_MAGIC[3];
	h.ver = 1;
	h.nlearn = SC_LEARN_MAX;
	h.nnext = SC_NEXT_MAX;
	h.nuser = SC_USER_MAX;
	f = nb_open("ime.dat", "wb+");
	if (!f)
		return;
	nb_write(f, &h, (int)sizeof h);
	nb_write(f, (const char *)g_learn, (int)sizeof g_learn);
	nb_write(f, (const char *)g_next, (int)sizeof g_next);
	nb_write(f, (const char *)g_user, (int)sizeof g_user);
	nb_close(f);
}

static void ime_load(void)
{
	ime_hdr h;
	void *f = nb_open("ime.dat", "rb");
	int want;

	if (!f)
		return;
	if (nb_read(f, &h, (int)sizeof h) != (int)sizeof h ||
	    h.magic[0] != IME_MAGIC[0] || h.magic[1] != IME_MAGIC[1] ||
	    h.magic[2] != IME_MAGIC[2] || h.magic[3] != IME_MAGIC[3] ||
	    h.ver != 1 || h.nlearn != SC_LEARN_MAX || h.nnext != SC_NEXT_MAX ||
	    h.nuser != SC_USER_MAX) {
		nb_close(f);
		return;
	}
	want = (int)(sizeof g_learn + sizeof g_next + sizeof g_user);
	if (nb_read(f, (char *)g_learn, want) != want)
		g_learn[0].h = 0;		/* 半截文件：当空的 */
	nb_close(f);
}

int nb_ime_rt_open(void)
{
	unsigned char *dict;
	void *f;
	int ds;

	if (g_ok)
		return 0;
	/* 1.1 才有的入口（全排列/学习/联想）—— 1.0 的模块也能开，只是没有它们 */
	if (nb_lib_open_req(&g_lib, "superchinese.nbl", NBL_VER(1, 1)) != NB_LIB_OK)
		return -1;
	p_open = (int (*)(const void *, unsigned))nb_lib_entry(&g_lib, 1);
	p_close = (void (*)(void))nb_lib_entry(&g_lib, 2);
	p_query_ctx = (int (*)(const char *, const sc_ctx *, sc_hit *, int))
		      nb_lib_entry(&g_lib, 5);
	p_commit = (void (*)(sc_ctx *, const char *, int, unsigned, const char *))
		   nb_lib_entry(&g_lib, 6);
	p_predict = (int (*)(const sc_ctx *, const char *, char (*)[NB_IME_PRED_LEN], int))
		    nb_lib_entry(&g_lib, 7);
	p_user_add = (int (*)(sc_ctx *, const char *, const char *))
		     nb_lib_entry(&g_lib, 8);
	if (!p_open || !p_close || !p_query_ctx || !p_commit || !p_predict ||
	    !p_user_add)
		return -1;
	f = nb_res_open("sc-dict", NBL_VER(1, 0), "dict.bin", "rb");
	if (!f)
		return -2;
	ds = nb_size(f);
	if (ds <= 0) {
		nb_close(f);
		return -3;
	}
	dict = (unsigned char *)nb_alloc((uint32_t)ds);
	if (!dict) {
		nb_close(f);
		return -4;
	}
	if (nb_read(f, dict, ds) != ds) {
		nb_close(f);
		nb_free(dict);
		return -5;
	}
	nb_close(f);
	if (p_open(dict, (unsigned)ds) != 0) {
		nb_free(dict);
		return -6;
	}
	g_dict = dict;
	g_dict_size = (unsigned)ds;

	g_ctx.learn = g_learn;
	g_ctx.nlearn = SC_LEARN_MAX;
	g_ctx.next = g_next;
	g_ctx.nnext = SC_NEXT_MAX;
	g_ctx.user = g_user;
	g_ctx.nuser = SC_USER_MAX;
	g_ctx.prev = 0;
	g_ctx.flags = SC_F_ABBREV | SC_F_LEARN | SC_F_SENTENCE;
	g_prev[0] = 0;
	ime_load();
	g_ok = 1;
	return 0;
}

int nb_ime_rt_query(const char *pinyin, nb_ime_cand *out, int max)
{
	int n, i, j;

	if (!g_ok && nb_ime_rt_open() != 0)
		return 0;
	if (!out || max <= 0)
		return 0;
	if (max > NB_IME_NCAND)
		max = NB_IME_NCAND;
	n = p_query_ctx(pinyin, &g_ctx, g_hit, max);
	if (n <= 0)
		return 0;
	for (i = 0; i < n; i++) {
		int l = g_hit[i].len;

		if (l > NB_IME_MAXCP)
			l = NB_IME_MAXCP;
		for (j = 0; j < l; j++)
			out[i].cp[j] = g_hit[i].cp[j];
		out[i].cp[l] = 0;
		out[i].len = (unsigned char)l;
		out[i].consumed = g_hit[i].consumed;
		out[i].bound = g_hit[i].bound;
		out[i].src = g_hit[i].src;
	}
	return n;
}

void nb_ime_rt_commit(const char *pinyin, int consumed, unsigned bound,
		      const char *text)
{
	int i;

	if (!g_ok && nb_ime_rt_open() != 0)
		return;
	g_ctx.prev = g_prev[0] ? g_prev : 0;
	p_commit(&g_ctx, pinyin, consumed, bound, text);
	for (i = 0; text && text[i] && i < 23; i++)
		g_prev[i] = text[i];
	g_prev[i] = 0;
}

int nb_ime_rt_predict(char out[][NB_IME_PRED_LEN], int max)
{
	if (!g_ok && nb_ime_rt_open() != 0)
		return 0;
	if (!g_prev[0] || max <= 0)
		return 0;
	if (max > NB_IME_PRED)
		max = NB_IME_PRED;
	return p_predict(&g_ctx, g_prev, out, max);
}

int nb_ime_rt_user_add(const char *key, const char *text)
{
	if (!g_ok && nb_ime_rt_open() != 0)
		return -1;
	return p_user_add(&g_ctx, key, text);
}

void nb_ime_rt_close(void)
{
	ime_save();
	if (g_ok && p_close)
		p_close();
	nb_lib_close(&g_lib);
	g_lib.base = 0;
	g_ok = 0;
	p_open = 0;
	p_close = 0;
	p_query_ctx = 0;
	p_commit = 0;
	p_predict = 0;
	p_user_add = 0;
	if (g_dict) {
		nb_free(g_dict);
		g_dict = 0;
	}
	g_dict_size = 0;
}

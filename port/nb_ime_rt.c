/*
 * nb_ime_rt.c -- SuperChinese 查询的 nbapp 侧：superchinese.nbl + sc-dict。
 * 词典整块读进 nb_alloc 的内存，sc_open 只记指针，之后查询是纯查表。
 */
#include "nb_common.h"
#include "nb_port.h"
#include "nb_ime.h"

#undef NB_BLACK
#undef NB_WHITE
#include <nbapp.h>

typedef struct sc_cand {
	unsigned cp[NB_IME_MAXCP];
	unsigned char len;
	unsigned char consumed;
} sc_cand;

static nb_lib g_lib;
static int g_ok;
static int (*p_open)(const void *, unsigned);
static int (*p_query)(const char *, sc_cand *, int);
static void (*p_close)(void);
static void *g_dict;
static unsigned g_dict_size;

int nb_ime_rt_open(void)
{
	unsigned char *dict;
	void *f;
	int ds;

	if (g_ok)
		return 0;
	if (nb_lib_open_req(&g_lib, "superchinese.nbl", NBL_VER(1, 0)) != NB_LIB_OK)
		return -1;
	p_open = (int (*)(const void *, unsigned))nb_lib_entry(&g_lib, 1);
	p_query = (int (*)(const char *, sc_cand *, int))nb_lib_entry(&g_lib, 3);
	p_close = (void (*)(void))nb_lib_entry(&g_lib, 2);
	if (!p_open || !p_query)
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
	g_ok = 1;
	return 0;
}

int nb_ime_rt_query(const char *pinyin, nb_ime_cand *out, int max)
{
	sc_cand tmp[NB_IME_MAXCP];
	int n, i, j;

	if (!g_ok && nb_ime_rt_open() != 0)
		return 0;
	if (!out || max <= 0)
		return 0;
	if (max > NB_IME_MAXCP)
		max = NB_IME_MAXCP;
	n = p_query(pinyin, tmp, max);
	if (n <= 0)
		return 0;
	for (i = 0; i < n; i++) {
		for (j = 0; j < NB_IME_MAXCP; j++)
			out[i].cp[j] = tmp[i].cp[j];
		out[i].len = tmp[i].len;
		out[i].consumed = tmp[i].consumed;
	}
	return n;
}

void nb_ime_rt_close(void)
{
	if (g_ok && p_close)
		p_close();
	if (g_ok)
		nb_lib_close(&g_lib);
	g_lib.base = 0;
	g_ok = 0;
	p_open = 0;
	p_query = 0;
	p_close = 0;
	if (g_dict) {
		nb_free(g_dict);
		g_dict = 0;
	}
	g_dict_size = 0;
}

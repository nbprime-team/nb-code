/*
 * nb_ime.c -- 输入法候选条（SuperChinese 拼音）。
 *
 * 编辑器里唤出（菜单「输入法」）：打拼音字母 -> 查 superchinese 的候选 ->
 * 数字或回车选一个 -> 把码点插进 buffer（nb_ui_editor_insert_cp，按文件编码
 * 写字节）。剩下的拼音（consumed 之后的）留在输入里继续选。
 */
#include "nb_ui.h"
#include "nb_port.h"
#include "nb_gfx.h"
#include "nb_ime.h"

#define IME_PY_MAX	24

static int active;
static char py[IME_PY_MAX];
static int pyn;
static nb_ime_cand cand[NB_IME_MAXCP];
static int ncand;
static int sel;

static void ime_refresh(void)
{
	ncand = nb_ime_rt_query(py, cand, NB_IME_MAXCP);
	sel = 0;
}

void nb_ime_open(void)
{
	active = 1;
	pyn = 0;
	py[0] = 0;
	ncand = 0;
	sel = 0;
	nb_ui_get()->dirty = 1;
}

void nb_ime_close(void)
{
	active = 0;
	nb_ui_get()->dirty = 1;
}

int nb_ime_active(void)
{
	return active;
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

static void ime_choose(int i)
{
	int k, c;

	if (i < 0 || i >= ncand)
		return;
	for (k = 0; k < cand[i].len; k++)
		nb_ui_editor_insert_cp(cand[i].cp[k]);
	c = cand[i].consumed;
	if (c <= 0 || c >= pyn) {
		pyn = 0;
		py[0] = 0;
	} else {
		for (k = 0; k < pyn - c; k++)
			py[k] = py[k + c];
		pyn -= c;
		py[pyn] = 0;
	}
	if (pyn)
		ime_refresh();
	else
		nb_ime_close();
}

void nb_ime_key(int what, int ch)
{
	nb_ui *u = nb_ui_get();

	if (what == NB_KEY_CHAR) {
		if (ch >= '1' && ch <= '9' && ncand > 0) {
			ime_choose(ch - '1');
			u->dirty = 1;
			return;
		}
		if (ch >= 'A' && ch <= 'Z')
			ch = ch - 'A' + 'a';
		if (ch >= 'a' && ch <= 'z') {
			if (pyn < IME_PY_MAX - 1) {
				py[pyn++] = (char)ch;
				py[pyn] = 0;
				ime_refresh();
			}
		}
		u->dirty = 1;
		return;
	}
	switch (what) {
	case NB_KEY_BACKSPACE:
		if (pyn > 0) {
			py[--pyn] = 0;
			ime_refresh();
		} else {
			nb_ime_close();
		}
		break;
	case NB_KEY_ENTER:
		if (ncand > 0)
			ime_choose(sel);
		else
			nb_ime_close();
		break;
	case NB_KEY_ESC:
	case NB_KEY_ON:
		nb_ime_close();
		break;
	case NB_KEY_LEFT:
		if (sel > 0)
			sel--;
		break;
	case NB_KEY_RIGHT:
		if (sel + 1 < ncand)
			sel++;
		break;
	default:
		break;
	}
	u->dirty = 1;
}

/* the bar's geometry (the same numbers nb_ime_draw uses) */
#define IME_H	40
#define IME_Y	(NB_SCREEN_H - NB_STATUS_H - IME_H)

void nb_ime_draw(void)
{
	nb_ui *u = nb_ui_get();
	const nb_theme *th = u->th;
	char buf[240];
	int i, n = 0, x = 4;

	nb_gfx_fill(0, IME_Y, NB_SCREEN_W, IME_H, th->foot_bg);
	nb_gfx_hline(0, IME_Y, NB_SCREEN_W, th->accent);
	/* 第一行：拼音 */
	nb_str_copy(buf, sizeof buf, "拼音: ", -1);
	nb_str_append(buf, sizeof buf, py);
	nb_ui_puts(4, IME_Y + 2, buf, th->text);
	/* 第二行：候选，选中的那个有底色 */
	for (i = 0; i < ncand && i < 5; i++) {
		char one[40];
		int k, m = 0;

		one[m++] = (char)('1' + i);
		one[m++] = '.';
		for (k = 0; k < cand[i].len; k++)
			m += cp_utf8(cand[i].cp[k], one + m);
		one[m] = 0;
		if (i == sel) {
			int w = nb_ui_puts_w(one);

			nb_gfx_fill(x - 1, IME_Y + 22, w + 2, 16, th->sel_bg);
			nb_ui_puts(x, IME_Y + 22, one, th->sel_fg);
			x += w + 6;
		} else {
			nb_ui_puts(x, IME_Y + 22, one, th->text);
			x += nb_ui_puts_w(one) + 6;
		}
	}
	(void)n;
}

int nb_ime_touch(int action, int x, int y)
{
	if (action == 1 && y >= IME_Y + 20 && y < IME_Y + IME_H &&
	    ncand > 0) {
		/* 从左往右量到哪一格算哪个候选 */
		int i, px = 4;

		for (i = 0; i < ncand && i < 5; i++) {
			char one[40];
			int k, m = 0, w;

			one[m++] = (char)('1' + i);
			one[m++] = '.';
			for (k = 0; k < cand[i].len; k++)
				m += cp_utf8(cand[i].cp[k], one + m);
			one[m] = 0;
			w = nb_ui_puts_w(one) + 6;
			if (x >= px && x < px + w) {
				ime_choose(i);
				return 1;
			}
			px += w;
		}
	}
	return 1;		/* 候选条开着的时候，触摸都归它 */
}

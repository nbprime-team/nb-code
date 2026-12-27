/*
 * nb_ime.c -- 输入法候选条（SuperChinese 拼音）。
 *
 * 编辑器里唤出（菜单「输入法」）：打拼音字母 -> 查候选 -> 数字/回车选一个 ->
 * 把码点交给 nb_ui_editor_insert_cp()（按文件编码写字节）。剩下的拼音留在
 * 输入里继续选；整串选完之后条上改显示「联想」（输完词后的提示）。
 * TAB = 把当前候选记进用户词库；每次选择都会学习（下次同样的拼音排前面）。
 */
#include "nb_ui.h"
#include "nb_port.h"
#include "nb_gfx.h"
#include "nb_ime.h"

#define IME_PY_MAX	24

static int active;
static char py[IME_PY_MAX];
static int pyn;
static nb_ime_cand cand[NB_IME_NCAND];
static int ncand;
static int sel;
static char pred[NB_IME_PRED][NB_IME_PRED_LEN];
static int npred;
static int psel;

static void ime_clear_pred(void)
{
	npred = 0;
	psel = 0;
}

static void ime_refresh(void)
{
	ime_clear_pred();
	ncand = nb_ime_rt_query(py, cand, NB_IME_NCAND);
	sel = 0;
}

void nb_ime_open(void)
{
	active = 1;
	pyn = 0;
	py[0] = 0;
	ncand = 0;
	sel = 0;
	ime_clear_pred();
	nb_ui_get()->dirty = 1;
}

void nb_ime_close(void)
{
	active = 0;
	ncand = 0;
	ime_clear_pred();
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

static int utf8_cp(const char *s, int i, unsigned *cp)
{
	unsigned char c = (unsigned char)s[i];

	if (c < 0x80) { *cp = c; return 1; }
	if (c < 0xE0) { *cp = ((unsigned)(c & 0x1F) << 6) | ((unsigned char)s[i + 1] & 0x3F); return 2; }
	if (c < 0xF0) {
		*cp = ((unsigned)(c & 0x0F) << 12) | (((unsigned char)s[i + 1] & 0x3F) << 6) |
		      ((unsigned char)s[i + 2] & 0x3F);
		return 3;
	}
	*cp = ((unsigned)(c & 0x07) << 18) | (((unsigned char)s[i + 1] & 0x3F) << 12) |
	      (((unsigned char)s[i + 2] & 0x3F) << 6) | ((unsigned char)s[i + 3] & 0x3F);
	return 4;
}

static void ime_insert_utf8(const char *s)
{
	int i = 0;

	while (s && s[i]) {
		unsigned cp = 0;
		i += utf8_cp(s, i, &cp);
		nb_ui_editor_insert_cp(cp);
	}
}

static void ime_choose(int i)
{
	char text[NB_IME_MAXCP * 4 + 1];
	int k, c, n = 0;

	if (i < 0 || i >= ncand)
		return;
	for (k = 0; k < cand[i].len; k++) {
		nb_ui_editor_insert_cp(cand[i].cp[k]);
		n += cp_utf8(cand[i].cp[k], text + n);
	}
	text[n] = 0;
	/* 学下来：这个拼音 + 这个切分 -> 这段文本（下次同样的输入它排前面） */
	nb_ime_rt_commit(py, cand[i].consumed, cand[i].bound, text);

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
	if (pyn) {
		ime_refresh();
	} else {
		ncand = 0;
		ime_clear_pred();
		npred = nb_ime_rt_predict(pred, NB_IME_PRED);	/* 输完词后的联想 */
	}
}

static void ime_choose_pred(int i)
{
	if (i < 0 || i >= npred)
		return;
	ime_insert_utf8(pred[i]);
	nb_ime_rt_commit("", 0, 0, pred[i]);	/* 只记联想链，不学拼音 */
	ime_clear_pred();
	npred = nb_ime_rt_predict(pred, NB_IME_PRED);
}

/* TAB：把当前候选连同当前拼音记进用户词库 */
static void ime_add_user(void)
{
	char text[NB_IME_MAXCP * 4 + 1];
	int k, n = 0;

	if (!pyn || ncand <= 0)
		return;
	for (k = 0; k < cand[sel].len; k++)
		n += cp_utf8(cand[sel].cp[k], text + n);
	text[n] = 0;
	if (nb_ime_rt_user_add(py, text) >= 0)
		nb_ui_message("已加入用户词库", 0);
	else
		nb_ui_message("用户词库已满", 1);
}

void nb_ime_key(int what, int ch)
{
	nb_ui *u = nb_ui_get();

	if (what == NB_KEY_CHAR) {
		if (ch >= '1' && ch <= '9') {
			if (ncand > 0) {
				ime_choose(ch - '1');
				u->dirty = 1;
				return;
			}
			if (!pyn && npred > 0) {
				ime_choose_pred(ch - '1');
				u->dirty = 1;
				return;
			}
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
		else if (npred > 0)
			ime_choose_pred(psel);
		else
			nb_ime_close();
		break;
	case NB_KEY_TAB:
		ime_add_user();
		break;
	case NB_KEY_ESC:
	case NB_KEY_ON:
		nb_ime_close();
		break;
	case NB_KEY_LEFT:
		if (ncand > 0 && sel > 0)
			sel--;
		else if (npred > 0 && psel > 0)
			psel--;
		break;
	case NB_KEY_RIGHT:
		if (ncand > 0 && sel + 1 < ncand)
			sel++;
		else if (npred > 0 && psel + 1 < npred)
			psel++;
		break;
	default:
		break;
	}
	u->dirty = 1;
}

/* the bar's geometry (the same numbers nb_ime_draw uses) */
#define IME_H	40
#define IME_Y	(NB_SCREEN_H - NB_STATUS_H - IME_H)
#define IME_VIS	5	/* 候选条一屏放得下几个 */

static int ime_row_item(int i, char *one, int cap)
{
	int k, m = 0;

	if (i >= cap)
		return 0;
	one[m++] = (char)('1' + i);
	one[m++] = '.';
	if (ncand > 0) {
		for (k = 0; k < cand[i].len && m < cap - 1; k++)
			m += cp_utf8(cand[i].cp[k], one + m);
	} else {
		const char *s = pred[i];
		for (k = 0; s[k] && m < cap - 1; k++)
			one[m++] = s[k];
	}
	one[m] = 0;
	return m;
}

void nb_ime_draw(void)
{
	nb_ui *u = nb_ui_get();
	const nb_theme *th = u->th;
	char buf[240];
	int i, x = 4, n = ncand > 0 ? ncand : npred;
	int cur = ncand > 0 ? sel : psel;

	nb_gfx_fill(0, IME_Y, NB_SCREEN_W, IME_H, th->foot_bg);
	nb_gfx_hline(0, IME_Y, NB_SCREEN_W, th->accent);
	/* 第一行：拼音 / 联想 */
	if (pyn) {
		nb_str_copy(buf, sizeof buf, "拼音: ", -1);
		nb_str_append(buf, sizeof buf, py);
	} else {
		nb_str_copy(buf, sizeof buf, "联想:", -1);
	}
	nb_ui_puts(4, IME_Y + 2, buf, th->text);
	/* 第二行：候选（或联想），一屏 5 个、跟着选中项滚，选中的那个有底色 */
	{
		int first = cur >= IME_VIS ? cur - IME_VIS + 1 : 0;

		for (i = first; i < n && i < first + IME_VIS; i++) {
			char one[64];
			int w;

			ime_row_item(i, one, (int)sizeof one);
			w = nb_ui_puts_w(one);
			if (i == cur) {
				nb_gfx_fill(x - 1, IME_Y + 22, w + 2, 16, th->sel_bg);
				nb_ui_puts(x, IME_Y + 22, one, th->sel_fg);
			} else {
				nb_ui_puts(x, IME_Y + 22, one, th->text);
			}
			x += w + 6;
		}
	}
}

int nb_ime_touch(int action, int x, int y)
{
	int n = ncand > 0 ? ncand : npred;

	if (action == 1 && y >= IME_Y + 20 && y < IME_Y + IME_H && n > 0) {
		/* 从左往右量到哪一格算哪个候选（和画的时候同一个窗口） */
		int cur = ncand > 0 ? sel : psel;
		int first = cur >= IME_VIS ? cur - IME_VIS + 1 : 0;
		int i, px = 4;

		for (i = first; i < n && i < first + IME_VIS; i++) {
			char one[64];
			int w;

			ime_row_item(i, one, (int)sizeof one);
			w = nb_ui_puts_w(one) + 6;
			if (x >= px && x < px + w) {
				if (ncand > 0)
					ime_choose(i);
				else
					ime_choose_pred(i);
				return 1;
			}
			px += w;
		}
	}
	return 1;		/* 候选条开着的时候，触摸都归它 */
}

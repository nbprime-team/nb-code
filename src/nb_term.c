/*
 * nb_term.c -- 内嵌终端页（类 bash）。
 *
 * 一个全屏的文本页：滚动缓冲 + 命令行。内置的文件命令（ls/cd/pwd/cat/echo/
 * clear/help）和两个语言命令：
 *   lua [file] | lua -e <code> | lua（无参数 = REPL）
 *   tcc <file.c> [out.elf] [entry]   —— 用 nbtcc 编译
 *   run <file.elf>                   —— 用 elfrun 跑
 * 语言命令的实现（nblua / nbtcc 模块、ELF 装载）在 port/nb_term_rt.c：
 * 那里能 include <nbapp.h>，这个文件在宿主测试里也要编译。
 */
#include "nb_ui.h"
#include "nb_port.h"
#include "nb_gfx.h"
#include "nb_term.h"

#define TERM_LINES	96
#define TERM_COLS	128
#define TERM_INPUT	96
#define TERM_FRAMES	40		/* 一行 = 320 px / 8 = 40 个半格 */
#define TERM_VIS	11		/* 正文字的行数（见 nb_term_draw） */

static char tl[TERM_LINES][TERM_COLS];
static int  tn;			/* 用到的行数 */
static int  tcol;		/* 当前行已用的 frame 数 */
static int  tscroll;		/* 往回滚了几行；0 = 贴底 */
static char in[TERM_INPUT];	/* 命令行 */
static int  inn;
static char cwd[NB_PATH_MAX];
static int  inited;
static int  lua_repl;
static int  prev_mode = NB_MODE_EDITOR;	/* 从哪里来，回哪里去 */		/* 在 Lua REPL 里：输入行前面写 lua> */

static void term_nl(void)
{
	if (tn >= TERM_LINES) {
		nb_memcpy(tl[0], tl[1], (unsigned)((TERM_LINES - 1) * TERM_COLS));
		tn = TERM_LINES - 1;
	}
	tl[tn][0] = 0;
	tn++;
	tcol = 0;
	tscroll = 0;
}

static void term_putc(const char *ch, int nb)
{
	int w = (nb == 1) ? 1 : 2;
	int len = (int)nb_strlen(tl[tn - 1]);

	if (tcol + w > TERM_FRAMES)
		term_nl();
	if (len + nb < TERM_COLS) {
		int i;

		for (i = 0; i < nb; i++)
			tl[tn - 1][len + i] = ch[i];
		tl[tn - 1][len + nb] = 0;
	}
	tcol += w;
}

static void term_puts(const char *s)
{
	if (!s)
		return;
	if (tn == 0)
		term_nl();
	while (*s) {
		unsigned char c = (unsigned char)*s;
		int nb = 1;

		if (c == '\n') {
			term_nl();
			s++;
			continue;
		}
		if (c == '\r') {
			s++;
			continue;
		}
		if (c == '\t') {
			term_putc(" ", 1);
			s++;
			continue;
		}
		if (c >= 0x80)
			nb = (c < 0xE0) ? 2 : ((c < 0xF0) ? 3 : 4);
		term_putc(s, nb);
		s += nb;
	}
}

static void term_num(int v)
{
	char b[16];

	nb_fmt_int(b, sizeof b, v);
	term_puts(b);
}

/* ---- the command line --------------------------------------------------- */

static int term_word(char **p, char *out, int cap)
{
	char *s = *p;
	int i = 0;

	while (*s == ' ' || *s == '\t')
		s++;
	if (!*s) {
		*p = s;
		return 0;
	}
	while (*s && *s != ' ' && *s != '\t') {
		if (i < cap - 1)
			out[i++] = *s;
		s++;
	}
	out[i] = 0;
	*p = s;
	return 1;
}

static void term_lower(char *s)
{
	for (; *s; s++) {
		if (*s >= 'A' && *s <= 'Z')
			*s = (char)(*s - 'A' + 'a');
	}
}

static int term_join(char *out, int cap, const char *a, const char *b)
{
	int n = 0;

	if (a && a[0]) {
		while (a[n] && n < cap - 1) {
			out[n] = a[n];
			n++;
		}
		if (n > 0 && out[n - 1] != '\\' && out[n - 1] != '/')
			out[n++] = '\\';
	}
	if (b) {
		int i = 0;

		while (b[i] && n < cap - 1)
			out[n++] = b[i++];
	}
	out[n] = 0;
	return n;
}

static void term_run(char *line);
static const char *term_prompt(void);

static void term_enter_lua_repl(void)
{
	lua_repl = 1;
	term_puts("Lua 5.4 REPL（空行或 exit 离开）\n");
}

static void term_run(char *line)
{
	char cmd[32], a1[NB_PATH_MAX], a2[NB_PATH_MAX], a3[64];
	char *p = line;
	char out[1024];
	int rc;

	if (lua_repl) {
		if (!line[0] || nb_strcmp(line, "exit") == 0 ||
		    nb_strcmp(line, "quit") == 0) {
			lua_repl = 0;
			nb_term_rt_lua_release();
			return;
		}
		rc = nb_term_rt_lua(line, 1, out, sizeof out);
		term_puts(out);
		term_puts("\n");
		return;
	}

	if (!term_word(&p, cmd, sizeof cmd))
		return;
	term_lower(cmd);

	if (nb_strcmp(cmd, "help") == 0) {
		term_puts("命令: help ls cd pwd cat echo clear lua tcc run exit\n");
		term_puts("  lua [file] | lua -e <code> | lua   (Lua 5.4)\n");
		term_puts("  tcc <file.c> [out.elf] [entry]     (nbtcc 编译)\n");
		term_puts("  run <file.elf>                     (跑 TCC 产物)\n");
		return;
	}
	if (nb_strcmp(cmd, "clear") == 0) {
		tn = 0;
		tcol = 0;
		tscroll = 0;
		return;
	}
	if (nb_strcmp(cmd, "exit") == 0 || nb_strcmp(cmd, "quit") == 0) {
		nb_term_leave();
		return;
	}
	if (nb_strcmp(cmd, "pwd") == 0) {
		term_puts(cwd);
		term_puts("\n");
		return;
	}
	if (nb_strcmp(cmd, "echo") == 0) {
		while (*p == ' ' || *p == '\t')
			p++;
		term_puts(p);
		term_puts("\n");
		return;
	}
	if (nb_strcmp(cmd, "ls") == 0 || nb_strcmp(cmd, "ll") == 0) {
		char path[NB_PATH_MAX];
		int n;

		if (term_word(&p, a1, sizeof a1))
			term_join(path, sizeof path, (a1[0] == '\\' || a1[0] == '/' ||
				  (a1[0] && a1[1] == ':')) ? "" : cwd, a1);
		else
			nb_str_copy(path, sizeof path, cwd, -1);
		n = nb_term_rt_ls(path, out, sizeof out);
		if (n < 0)
			term_puts("ls: 打不开目录\n");
		else
			term_puts(out);
		return;
	}
	if (nb_strcmp(cmd, "cd") == 0) {
		char path[NB_PATH_MAX];

		if (!term_word(&p, a1, sizeof a1)) {
			term_puts(cwd);
			term_puts("\n");
			return;
		}
		if (nb_strcmp(a1, "..") == 0) {
			int i, cut = -1;

			nb_str_copy(path, sizeof path, cwd, -1);
			for (i = 0; path[i]; i++)
				if (path[i] == '\\')
					cut = i;
			if (cut > 0)
				path[cut] = 0;
		} else if (a1[0] == '\\' || (a1[0] && a1[1] == ':')) {
			nb_str_copy(path, sizeof path, a1, -1);
		} else {
			term_join(path, sizeof path, cwd, a1);
		}
		if (nb_term_rt_ls(path, out, (unsigned)sizeof out) < 0) {
			term_puts("cd: 没有这个目录: ");
			term_puts(path);
			term_puts("\n");
			return;
		}
		nb_str_copy(cwd, sizeof cwd, path, -1);
		return;
	}
	if (nb_strcmp(cmd, "cat") == 0) {
		char path[NB_PATH_MAX];

		if (!term_word(&p, a1, sizeof a1)) {
			term_puts("用法: cat <file>\n");
			return;
		}
		term_join(path, sizeof path, (a1[0] == '\\' || (a1[0] && a1[1] == ':'))
			  ? "" : cwd, a1);
		{
			int len = 0;
			char *t = nb_file_slurp(path, &len, 0);

			if (!t) {
				term_puts("cat: 打不开 ");
				term_puts(path);
				term_puts("\n");
				return;
			}
			if (len > 1500)
				len = 1500;
			{
				char tmp[1501];

				nb_memcpy(tmp, t, (unsigned)len);
				tmp[len] = 0;
				term_puts(tmp);
			}
			nb_free(t);
		}
		return;
	}
	if (nb_strcmp(cmd, "lua") == 0) {
		if (!term_word(&p, a1, sizeof a1)) {
			term_enter_lua_repl();
			return;
		}
		if (nb_strcmp(a1, "-e") == 0) {
			while (*p == ' ' || *p == '\t')
				p++;
			rc = nb_term_rt_lua(p, 0, out, sizeof out);
			term_puts(out);
			term_puts("\n");
			nb_term_rt_lua_release();
			if (rc != 0) {
				term_puts("lua rc=");
				term_num(rc);
				term_puts("\n");
			}
			return;
		}
		{
			char path[NB_PATH_MAX];
			int len = 0;
			char *src;

			term_join(path, sizeof path, (a1[0] == '\\' ||
				  (a1[0] && a1[1] == ':')) ? "" : cwd, a1);
			src = nb_file_slurp(path, &len, 0);
			if (!src) {
				term_puts("lua: 打不开 ");
				term_puts(path);
				term_puts("\n");
				return;
			}
			rc = nb_term_rt_lua(src, 0, out, sizeof out);
			nb_free(src);
			nb_term_rt_lua_release();
			term_puts(out);
			term_puts("\n");
			if (rc != 0) {
				term_puts("lua rc=");
				term_num(rc);
				term_puts("\n");
			}
		}
		return;
	}
	if (nb_strcmp(cmd, "tcc") == 0) {
		char path[NB_PATH_MAX], opath[NB_PATH_MAX];
		const char *entry = "hp_entry";
		int n;

		if (!term_word(&p, a1, sizeof a1)) {
			term_puts("用法: tcc <file.c> [out.elf] [entry]\n");
			return;
		}
		term_join(path, sizeof path, (a1[0] == '\\' || (a1[0] && a1[1] == ':'))
			  ? "" : cwd, a1);
		if (term_word(&p, a2, sizeof a2)) {
			term_join(opath, sizeof opath,
				  (a2[0] == '\\' || (a2[0] && a2[1] == ':')) ? "" : cwd,
				  a2);
			if (term_word(&p, a3, sizeof a3))
				entry = a3;
		} else {
			nb_str_copy(opath, sizeof opath, path, -1);
			n = (int)nb_strlen(opath);
			while (n > 0 && opath[n - 1] != '.')
				n--;
			if (n > 0)
				nb_str_copy(opath + n - 1, 8, "elf", -1);
			else
				nb_str_append(opath, sizeof opath, ".elf");
		}
		rc = nb_term_rt_tcc(path, opath, entry, out, sizeof out);
		nb_term_rt_tcc_release();
		term_puts(out);
		if (rc == 0) {
			term_puts("ok: ");
			term_puts(opath);
			term_puts("\n");
		} else {
			term_puts("tcc rc=");
			term_num(rc);
			term_puts("\n");
		}
		return;
	}
	if (nb_strcmp(cmd, "run") == 0) {
		char path[NB_PATH_MAX];

		if (!term_word(&p, a1, sizeof a1)) {
			term_puts("用法: run <file.elf>\n");
			return;
		}
		term_join(path, sizeof path, (a1[0] == '\\' || (a1[0] && a1[1] == ':'))
			  ? "" : cwd, a1);
		rc = nb_term_rt_run(path, out, sizeof out);
		term_puts(out);
		term_puts("\n");
		if (rc != 0) {
			term_puts("run rc=");
			term_num(rc);
			term_puts("\n");
		}
		return;
	}
	term_puts("未知命令: ");
	term_puts(cmd);
	term_puts("  (help)\n");
}

/* ---- the page ----------------------------------------------------------- */

void nb_term_enter(void)
{
	nb_ui *u = nb_ui_get();

	if (!inited) {
		inited = 1;
		nb_str_copy(cwd, sizeof cwd, nb_file_current_dir(), -1);
		if (!cwd[0])
			nb_str_copy(cwd, sizeof cwd, nb_ws_dir(0), -1);
		term_puts("nbCode 终端  (help 看命令，esc 回去)\n");
	}
	if (u->mode != NB_MODE_TERM)
		prev_mode = u->mode;
	u->mode = NB_MODE_TERM;
	u->dirty = 1;
}

/* 把一行命令当作用户敲的那样跑掉（「运行」键用它） */
void nb_term_exec(const char *cmd)
{
	char line[TERM_INPUT];

	if (!cmd || !cmd[0])
		return;
	term_puts(term_prompt());
	term_puts(cmd);
	term_puts("\n");
	nb_str_copy(line, sizeof line, cmd, -1);
	term_run(line);
}

/* 运行一个文件：.c -> tcc 编译 + run；.lua -> lua；.elf -> run。
 * 进终端页、cwd 放到文件所在目录（命令里用相对名），命令像用户敲的一样执行。
 * 别的类型不动页面，只说一句。 */
void nb_term_run_file(const char *path)
{
	char dir[NB_PATH_MAX], base[NB_PATH_MAX], cmd[TERM_INPUT], elf[NB_PATH_MAX];
	const char *dot = NB_NULL;
	int i, last = -1, n, kind = 0;	/* 1 = .c, 2 = .lua, 3 = .elf */

	if (!path || !path[0])
		return;
	for (i = 0; path[i]; i++)
		if (path[i] == '\\' || path[i] == '/')
			last = i;
	nb_str_copy(base, sizeof base, last >= 0 ? path + last + 1 : path, -1);
	if (!base[0])
		return;
	for (i = 0; base[i]; i++)
		if (base[i] == '.')
			dot = base + i;
	if (dot && nb_strcmp(dot, ".c") == 0)
		kind = 1;
	else if (dot && nb_strcmp(dot, ".lua") == 0)
		kind = 2;
	else if (dot && nb_strcmp(dot, ".elf") == 0)
		kind = 3;
	if (!kind) {
		nb_ui_message("这个文件不能运行（.c / .lua / .elf）", 1);
		return;
	}
	if (last > 0) {
		nb_str_copy(dir, sizeof dir, path, last);
		nb_str_copy(cwd, sizeof cwd, dir, -1);
	}
	nb_term_enter();

	if (kind == 1) {
		nb_str_copy(elf, sizeof elf, base, -1);
		n = (int)nb_strlen(elf) - 2;
		elf[n] = 0;
		nb_str_append(elf, sizeof elf, ".elf");
		nb_str_copy(cmd, sizeof cmd, "tcc ", -1);
		nb_str_append(cmd, sizeof cmd, base);
		nb_term_exec(cmd);
		nb_str_copy(cmd, sizeof cmd, "run ", -1);
		nb_str_append(cmd, sizeof cmd, elf);
		nb_term_exec(cmd);
		return;
	}
	if (kind == 2) {
		nb_str_copy(cmd, sizeof cmd, "lua ", -1);
		nb_str_append(cmd, sizeof cmd, base);
		nb_term_exec(cmd);
		return;
	}
	nb_str_copy(cmd, sizeof cmd, "run ", -1);
	nb_str_append(cmd, sizeof cmd, base);
	nb_term_exec(cmd);
}

void nb_term_leave(void)
{
	nb_ui *u = nb_ui_get();

	lua_repl = 0;
	u->mode = prev_mode;
	u->dirty = 1;
}

int nb_term_active(void)
{
	return nb_ui_get()->mode == NB_MODE_TERM;
}

static const char *term_prompt(void)
{
	return lua_repl ? "lua> " : "> ";
}

void nb_term_draw(void)
{
	nb_ui *u = nb_ui_get();
	const nb_theme *th = u->th;
	int last = tn - tscroll;
	int first, i;
	char prompt[TERM_INPUT + 32];

	if (last > tn)
		last = tn;
	if (last < 0)
		last = 0;
	first = last - TERM_VIS;
	if (first < 0)
		first = 0;

	nb_gfx_fill(0, NB_BODY_TOP, NB_SCREEN_W, NB_BODY_BOT - NB_BODY_TOP,
		    th->bg);
	nb_ui_header("终端", cwd);
	for (i = 0; i < TERM_VIS; i++) {
		int li = first + i;

		if (li < last)
			nb_ui_puts(2, NB_BODY_TOP + i * 16, tl[li], th->text);
	}
	/* the command line: prompt + what has been typed */
	nb_str_copy(prompt, sizeof prompt, term_prompt(), -1);
	nb_str_append(prompt, sizeof prompt, in);
	nb_ui_puts(2, NB_BODY_BOT - 16, prompt, th->accent);
	{
		int w = nb_ui_puts_w(prompt);

		nb_gfx_fill(2 + w, NB_BODY_BOT - 16, 7, 15, th->accent);
	}
	nb_ui_status(lua_repl ? "lua REPL" : "", "esc 退出", th->foot_bg);
}

void nb_term_key(int what, int ch)
{
	nb_ui *u = nb_ui_get();
	char line[TERM_INPUT];

	switch (what) {
	case NB_KEY_CHAR:
		if (inn < TERM_INPUT - 1 && ch) {
			in[inn++] = (char)ch;
			in[inn] = 0;
		}
		break;
	case NB_KEY_BACKSPACE:
		if (inn > 0) {
			inn--;
			in[inn] = 0;
		}
		break;
	case NB_KEY_ENTER:
		nb_str_copy(line, sizeof line, in, -1);
		inn = 0;
		in[0] = 0;
		term_puts(term_prompt());
		term_puts(line);
		term_puts("\n");
		term_run(line);
		break;
	case NB_KEY_ESC:
		if (lua_repl) {
			lua_repl = 0;
			nb_term_rt_lua_release();
		} else {
			nb_term_leave();
		}
		break;
	case NB_KEY_PGUP:
		tscroll += TERM_VIS;
		if (tscroll > tn)
			tscroll = tn;
		break;
	case NB_KEY_PGDN:
		tscroll -= TERM_VIS;
		if (tscroll < 0)
			tscroll = 0;
		break;
	default:
		break;
	}
	u->dirty = 1;
}

void nb_term_touch(int action, int x, int y)
{
	if (action != 1)
		return;
	if (y < NB_BODY_TOP + (NB_BODY_BOT - NB_BODY_TOP) / 2) {
		tscroll += TERM_VIS;
		if (tscroll > tn)
			tscroll = tn;
	} else {
		tscroll -= TERM_VIS;
		if (tscroll < 0)
			tscroll = 0;
	}
	nb_ui_get()->dirty = 1;
}

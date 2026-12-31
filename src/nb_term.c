/*
 * nb_term.c -- 终端页的宿主侧。
 *
 * 屏幕缓冲、命令行、内置命令都在 nbterm 模块（nb-package-index/src/libs/
 * nbterm）；这里只做三件事：进/出 NB_MODE_TERM、把 nb_ui 的按键交给模块、
 * 把模块的宿主回调接到 nb_ui_puts / nb_dir_* / nblua / nbtcc / elfrun
 * （回调本体在 port/nb_term_rt.c，宿主测试里是空的）。
 */
#include "nb_ui.h"
#include "nb_port.h"
#include "nb_gfx.h"
#include "nb_term.h"

static int prev_mode = NB_MODE_EDITOR;	/* 从哪里来，回哪里去 */

static int term_ready(void)
{
	if (nb_term_rt_open() == 0)
		return 1;
	nb_ui_message("终端模块 nbterm.nbl 没装", 1);
	return 0;
}

void nb_term_enter(void)
{
	nb_ui *u = nb_ui_get();

	if (!term_ready())
		return;
	if (u->mode != NB_MODE_TERM)
		prev_mode = u->mode;
	u->mode = NB_MODE_TERM;
	if (!nb_term_rt_cwd()[0]) {
		/* 第一次进来：cwd 跟着文件列表走 */
		const char *d = nb_file_current_dir();

		nb_term_rt_set_dir(d && d[0] ? d : nb_ws_dir(0));
	}
	u->dirty = 1;
}

void nb_term_leave(void)
{
	nb_ui *u = nb_ui_get();

	u->mode = prev_mode;
	u->dirty = 1;
}

int nb_term_active(void)
{
	return nb_ui_get()->mode == NB_MODE_TERM;
}

void nb_term_key(int what, int ch)
{
	nb_term_rt_key(what, ch);
	nb_ui_get()->dirty = 1;
}

void nb_term_touch(int action, int x, int y)
{
	if (action != 1)
		return;
	/* 上半屏往回翻、下半屏往前翻 */
	nb_term_rt_key(y < NB_BODY_TOP + (NB_BODY_BOT - NB_BODY_TOP) / 2
		       ? NB_KEY_PGUP : NB_KEY_PGDN, 0);
	nb_ui_get()->dirty = 1;
}

void nb_term_draw(void)
{
	nb_ui *u = nb_ui_get();
	const nb_theme *th = u->th;

	nb_ui_header("终端", nb_term_rt_cwd());
	nb_term_rt_draw(0, NB_BODY_TOP, NB_SCREEN_W, NB_BODY_BOT - NB_BODY_TOP,
			th->text, th->bg);
	nb_ui_status(nb_term_rt_repl() ? "lua REPL" : "", "esc 退出", th->foot_bg);
}

void nb_term_exec(const char *cmd)
{
	if (!cmd || !cmd[0] || !term_ready())
		return;
	nb_term_rt_exec(cmd);
}

/* 后缀比较不分大小写：真机的目录列表在没有长名（LFN）时给的是 8.3 短名
 * （HELLO.C），nb_strcmp(dot, ".c") 就永远不相等 → "这个文件不能运行"。 */
static int ext_is(const char *dot, const char *want)
{
	int i;

	for (i = 0; want[i] || dot[i]; i++) {
		char a = dot[i];

		if (a >= 'A' && a <= 'Z')
			a = (char)(a - 'A' + 'a');
		if (a != want[i])
			return 0;
	}
	return 1;
}

/* 运行一个文件：.c -> tcc 编译 + run；.lua -> lua；.elf -> run。
 * 进终端页、cwd 放到文件所在目录，命令像用户敲的一样执行。 */
void nb_term_run_file(const char *path)
{
	char dir[NB_PATH_MAX], base[NB_PATH_MAX], cmd[128], elf[NB_PATH_MAX];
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
	if (dot && ext_is(dot, ".c"))
		kind = 1;
	else if (dot && ext_is(dot, ".lua"))
		kind = 2;
	else if (dot && ext_is(dot, ".elf"))
		kind = 3;
	if (!kind) {
		nb_ui_message("这个文件不能运行（.c / .lua / .elf）", 1);
		return;
	}
	if (!term_ready())
		return;
	if (last > 0) {
		nb_str_copy(dir, sizeof dir, path, last);
		nb_term_rt_set_dir(dir);
	}
	nb_term_enter();
	nb_term_rt_set_dir(last > 0 ? dir : nb_term_rt_cwd());

	if (kind == 1) {
		nb_str_copy(elf, sizeof elf, base, -1);
		n = (int)nb_strlen(elf) - 2;
		elf[n] = 0;
		nb_str_append(elf, sizeof elf, ".elf");
		nb_str_copy(cmd, sizeof cmd, "tcc ", -1);
		nb_str_append(cmd, sizeof cmd, base);
		nb_term_rt_exec(cmd);
		nb_str_copy(cmd, sizeof cmd, "run ", -1);
		nb_str_append(cmd, sizeof cmd, elf);
		nb_term_rt_exec(cmd);
		return;
	}
	if (kind == 2) {
		nb_str_copy(cmd, sizeof cmd, "lua ", -1);
		nb_str_append(cmd, sizeof cmd, base);
		nb_term_rt_exec(cmd);
		return;
	}
	nb_str_copy(cmd, sizeof cmd, "run ", -1);
	nb_str_append(cmd, sizeof cmd, base);
	nb_term_rt_exec(cmd);
}

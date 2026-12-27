/*
 * nb_term.h -- the in-application terminal (a shell-like page).
 *
 * 页面（屏幕缓冲、命令行、内置命令）在 nbterm 模块里（nb-package-index/
 * src/libs/nbterm）：它不画屏、不读文件、不跑东西，全靠宿主回调。
 * 这一半是宿主：进/出页面、把 nb_ui 的按键码转给模块、把模块的回调接到
 * nb_ui_puts / nb_dir_* / nblua / nbtcc / elfrun（port/nb_term_rt.c）。
 */
#ifndef NB_TERM_H
#define NB_TERM_H

/* enter / leave the terminal page (mode is NB_MODE_TERM while in it) */
void nb_term_enter(void);
/* 运行一个文件：.c -> tcc 编译 + run；.lua -> lua；.elf -> run。
 * 自己进终端页、把 cwd 放到那个文件的目录，并把命令像用户敲的一样执行。 */
void nb_term_run_file(const char *path);
/* 把一行命令当作用户敲的跑掉（「运行」键用） */
void nb_term_exec(const char *cmd);
void nb_term_leave(void);
int  nb_term_active(void);

void nb_term_draw(void);
void nb_term_key(int what, int ch);
void nb_term_touch(int action, int x, int y);

/* ---- runtime (port/nb_term_rt.c; host stubs in host/nb_port_host.c) ---- */

/* nbterm 模块：打开（装载 + bind 宿主表）；返回 0 = 好了 */
int  nb_term_rt_open(void);
void nb_term_rt_set_dir(const char *path);
void nb_term_rt_key(int what, int ch);
void nb_term_rt_exec(const char *cmd);
void nb_term_rt_draw(int x, int y, int w, int h, unsigned fg, unsigned bg);
const char *nb_term_rt_cwd(void);
const char *nb_term_rt_prompt(void);
int  nb_term_rt_repl(void);
void nb_term_rt_mod_close(void);	/* 退出：放模块 + lua/tcc */

/* 画字的三个回调（port/nb_term_cb.c：那里能 include nb_ui.h —— nbapp.h 和
 * nb_ui.h 都定义了 NB_KEY_*，一个文件里不能同时含） */
void nb_term_cb_fill(void *ctx, int x, int y, int w, int h, unsigned colour);
void nb_term_cb_text(void *ctx, int x, int y, const char *utf8, unsigned colour);
int  nb_term_cb_text_w(void *ctx, const char *utf8);

/* 回调的实现（模块通过宿主表调它们；也可以直接调） */
/* all return a status (0 = ok) and write text output into `out`. */

/* list a directory: one entry per line, "d name" / "- name  size" */
int  nb_term_rt_ls(const char *path, char *out, unsigned cap);
/* evaluate one Lua line (is_expr: try it as an expression first, REPL style).
 * The Lua state is kept between calls; nb_term_rt_lua_close() ends it. */
int  nb_term_rt_lua(const char *line, int is_expr, char *out, unsigned cap);
void nb_term_rt_lua_close(void);
void nb_term_rt_lua_release(void);	/* 状态 + nblua 模块 */
void nb_term_rt_tcc_release(void);	/* nbtcc 模块（418 KB） */
void nb_term_rt_close(void);		/* 退出时全放掉 */
/* compile src_path with TCC into out_path; errors into msg */
int  nb_term_rt_tcc(const char *src_path, const char *out_path,
                    const char *entry, char *msg, unsigned cap);
/* load and run a TCC-produced ELF; its printf output goes to out */
int  nb_term_rt_run(const char *elf_path, char *out, unsigned cap);

#endif /* NB_TERM_H */

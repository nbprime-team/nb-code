/*
 * nb_term.h -- the in-application terminal (a shell-like page).
 *
 * The page is a text screen with a prompt: built-in file commands and two
 * language commands.  `lua` runs Lua through the nblua module, `tcc` compiles C
 * with the nbtcc module (and `run` runs the produced ELF).  Those three touch
 * the nbapp SDK directly, so they live in port/nb_term_rt.c; this half is the
 * screen and the command line, testable on the host.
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

/* ---- runtime (port/nb_term_rt.c; host stubs in host/nb_port_host.c) ----
 * all return a status (0 = ok) and write text output into `out`. */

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

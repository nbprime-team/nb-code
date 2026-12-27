/*
 * nb_ime.h -- 输入法唤出（SuperChinese 拼音）。
 *
 * 编辑器里唤出一个候选条：打拼音字母 -> superchinese 模块查候选 -> 数字/回车
 * 选一个 -> 把 UTF-32 码点交给 nb_ui_editor_insert_cp()（按文件编码写字节）。
 * 模块和词典在 port/nb_ime_rt.c（要 <nbapp.h>）；候选条本身可宿主测试。
 */
#ifndef NB_IME_H
#define NB_IME_H

#define NB_IME_MAXCP	8

typedef struct nb_ime_cand {
	unsigned cp[NB_IME_MAXCP];	/* UTF-32，0 结尾 */
	unsigned char len;		/* 字数 */
	unsigned char consumed;		/* 吃掉的拼音字母数 */
} nb_ime_cand;

void nb_ime_open(void);
void nb_ime_close(void);
int  nb_ime_active(void);
void nb_ime_key(int what, int ch);
void nb_ime_draw(void);
int  nb_ime_touch(int action, int x, int y);	/* 1 = 这次触摸被吃了 */

/* ---- runtime (port/nb_ime_rt.c) ---- */
int  nb_ime_rt_query(const char *pinyin, nb_ime_cand *out, int max);
int  nb_ime_rt_open(void);		/* 0 = 词典 + 模块就绪 */
void nb_ime_rt_close(void);		/* 退出时放掉词典（222 KB） */

#endif /* NB_IME_H */

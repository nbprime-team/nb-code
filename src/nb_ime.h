/*
 * nb_ime.h -- 输入法唤出（SuperChinese 拼音）。
 *
 * 编辑器里唤出一个候选条：打拼音字母 -> superchinese 模块查候选 -> 数字/回车
 * 选一个 -> 把 UTF-32 码点交给 nb_ui_editor_insert_cp()（按文件编码写字节）。
 * 选完一个词之后条上给「联想」；TAB 把当前候选记进用户词库。
 *
 * 模块和词典在 port/nb_ime_rt.c（要 <nbapp.h>）；候选条本身可宿主测试。
 */
#ifndef NB_IME_H
#define NB_IME_H

#define NB_IME_MAXCP	16	/* 一个候选最多多少字（= sc_hit 的上限） */
#define NB_IME_NCAND	8	/* 一次拿回多少候选 */
#define NB_IME_PRED	6	/* 联想最多几条 */
#define NB_IME_PRED_LEN	24	/* 一条联想的 UTF-8 字节数 */

typedef struct nb_ime_cand {
	unsigned cp[NB_IME_MAXCP];	/* UTF-32，0 结尾 */
	unsigned char len;		/* 字数 */
	unsigned char consumed;		/* 吃掉的拼音字母数 */
	unsigned char bound;		/* 切分边界位图（bit i = 第 i 个字母后断开） */
	unsigned char src;		/* 0 词 1 字 2 用户词 3 整句 */
} nb_ime_cand;

void nb_ime_open(void);
void nb_ime_close(void);
int  nb_ime_active(void);
void nb_ime_key(int what, int ch);
void nb_ime_draw(void);
int  nb_ime_touch(int action, int x, int y);	/* 1 = 这次触摸被吃了 */

/* ---- runtime (port/nb_ime_rt.c) ---- */
int  nb_ime_rt_open(void);		/* 0 = 词典 + 模块就绪 */
void nb_ime_rt_close(void);		/* 退出时放掉词典（222 KB）并存表 */
int  nb_ime_rt_query(const char *pinyin, nb_ime_cand *out, int max);
/* 记下用户选了哪个候选：更新学习表 + 联想表，并把 text 记为「上一词」 */
void nb_ime_rt_commit(const char *pinyin, int consumed, unsigned bound,
		      const char *text);
/* 输完词后的联想（用「上一词」），返回条数 */
int  nb_ime_rt_predict(char out[][NB_IME_PRED_LEN], int max);
int  nb_ime_rt_user_add(const char *key, const char *text);

#endif /* NB_IME_H */

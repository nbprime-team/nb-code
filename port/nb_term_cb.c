/*
 * nb_term_cb.c -- nbterm 模块的三个「画」回调。
 *
 * 单独一个文件的原因：这里要 nb_ui.h（nb_ui_puts），而 port/nb_term_rt.c
 * 要 <nbapp.h>（nb_lib_open_req），两者都定义了 NB_KEY_* 且含义不同
 * （一个是设备扫描码，一个是编辑器语义），同一个翻译单元里放不下。
 */
#include "nb_ui.h"
#include "nb_gfx.h"
#include "nb_term.h"

void nb_term_cb_fill(void *ctx, int x, int y, int w, int h, unsigned colour)
{
	(void)ctx;
	nb_gfx_fill(x, y, w, h, colour);
}

void nb_term_cb_text(void *ctx, int x, int y, const char *utf8, unsigned colour)
{
	(void)ctx;
	nb_ui_puts(x, y, utf8, colour);
}

int nb_term_cb_text_w(void *ctx, const char *utf8)
{
	(void)ctx;
	return nb_ui_puts_w(utf8);
}

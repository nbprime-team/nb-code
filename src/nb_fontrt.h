/*
 * nb_fontrt.h -- optional runtime font (nbfont module).
 *
 * The editor's layout is in 8 px frames (a western character is 1 frame, a
 * CJK one 2).  So the only fonts it can use are MONOSPACE with a 2:1 ratio --
 * nb_fontrt_open() measures "i", "W" and "中" and refuses anything else.
 *   "sc-font"  the SuperChinese 16x16 unifont-derived bitmap (scfont.bin)
 *   anything else: a file next to the application (nbfont auto-detects SCF1/TTF)
 * Empty spec = keep the built-in Unifont table (nb_font_table).
 */
#ifndef NB_FONTRT_H
#define NB_FONTRT_H

#include "nb_common.h"

int  nb_fontrt_open(const char *spec);	/* 0 = 装好了；-1/-2 = 失败 */
void nb_fontrt_close(void);
int  nb_fontrt_active(void);
int  nb_fontrt_has(unsigned cp);	/* 这个字体有该字形？没有就回落内置 */
int  nb_fontrt_is_half(unsigned cp);	/* 1 = 8 px 半格 */
int  nb_fontrt_width(unsigned cp);	/* 8 或 16 */
void nb_fontrt_draw(int x, int y, unsigned cp, nb_u32 colour);
const char *nb_fontrt_error(void);

#endif /* NB_FONTRT_H */

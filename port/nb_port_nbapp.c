/* nb_port_nbapp.c -- nb_port.h 的 nbapp 实现：屏幕 / 输入 / 睡眠 / 日志 / 入口。
 *
 * 替代原来的 port/nb_screen.c + port/nb_input_fw.c（那两份是"自己装钩子、
 * 自己拿 LCD"的上一代写法）。这里只调 nbapp：屏幕是 nb_fb()/nb_present()，
 * 输入是 nb_key_* / nb_key_up_* / nb_touch_*（nbapp 的常驻中继钩子已经在跑）。
 */
#include "nb_common.h"
#include "nb_port.h"
#undef NB_BLACK
#undef NB_WHITE
#include <nbapp.h>

/* ---- screen ------------------------------------------------------------ */
static nb_u32 *screen_back;

int nb_screen_init(void)
{
	screen_back = (nb_u32 *)nb_fb();
	return screen_back != NB_NULL;
}

void nb_screen_free(void)
{
	screen_back = NB_NULL;		/* nbapp 退出时自己还帧缓冲 */
}

nb_u32 *nb_screen_back(void) { return screen_back; }
int nb_screen_width(void) { return nb_screen_w(); }
int nb_screen_height(void) { return nb_screen_h(); }
void nb_screen_present(void) { nb_present(); }

/* ---- sleep ------------------------------------------------------------- */
void nb_sleep(int ms) { nb_delay(ms); }

/* ---- input -------------------------------------------------------------
 * nbapp 的快照是"一帧一组"（nb_key_count/nb_key_up_count/nb_touch_count）。
 * nb_input_poll 是老接口：一次给一个 nb_event，取完为 0。这里把一帧的快照
 * 摊成一个本地队列，取空了再 nb_poll() 换下一帧。 */
#define NB_EVQ 64
static nb_event evq[NB_EVQ];
static int evq_n, evq_i;

static void evq_add(int type, int code, int down, int x, int y, int action)
{
	nb_event *e;

	if (evq_n >= NB_EVQ)
		return;
	e = &evq[evq_n++];
	e->type = type;
	e->code = code;
	e->down = down;
	e->x = x;
	e->y = y;
	e->action = action;
}

int nb_input_install(void) { return nb_input_ok() ? 1 : 0; }
void nb_input_remove(void) { }		/* 常驻块：退出不还槽 */
int nb_input_hooked(void) { return nb_input_ok(); }

int nb_input_poll(nb_event *ev)
{
	int i;

	if (!ev)
		return 0;
	if (evq_i >= evq_n) {
		evq_n = 0;
		evq_i = 0;
		nb_poll();
		for (i = 0; i < nb_key_count(); i++)
			evq_add(NB_EV_KEY, nb_key_at(i), 1, 0, 0, 0);
		for (i = 0; i < nb_key_up_count(); i++)
			evq_add(NB_EV_KEY, nb_key_up_at(i), 0, 0, 0, 0);
		for (i = 0; i < nb_touch_count(); i++) {
			int x = 0, y = 0, k = 0;

			if (nb_touch_at(i, &x, &y, &k))
				evq_add(NB_EV_TOUCH, 0, 0, x, y, k);
		}
		if (evq_n == 0)
			return 0;
	}
	*ev = evq[evq_i++];
	return 1;
}

/* ---- log ---------------------------------------------------------------
 * nb_log 是 nbapp 的（LOG=1 时写 <app>/log.txt）；其余几个是 nbCode 自己的
 * 诊断入口，转成 nb_logf 拼好的行。 */
void nb_log_num(const char *tag, unsigned int v) { nb_logf("%s%u\n", tag, v); }
void nb_log_hex(const char *tag, unsigned int v) { nb_logf("%s%08X\n", tag, v); }
void nb_logfile(const char *s) { nb_log(s); }
void nb_set_logpath(const char *p) { (void)p; }
void nb_milestone(const char *s) { nb_log(s); }
void nb_log_ret(int status) { nb_set_exit_code(status); }
void nb_run_finish(int status) { nb_set_exit_code(status); }

/* ---- string / memory helpers（原 nb_fw.c） ------------------------------ */
extern uint32_t nb_alloc_size(void *p);

void *nb_realloc(void *p, uint32_t n)
{
	void *q;
	unsigned int old;

	if (!p)
		return nb_alloc(n);
	if (n == 0) {
		nb_free(p);
		return NB_NULL;
	}
	old = nb_alloc_size(p);
	q = nb_alloc(n);
	if (!q)
		return NB_NULL;
	nb_memcpy(q, p, old < n ? old : n);
	nb_free(p);
	return q;
}

void *nb_memcpy(void *dst, const void *src, unsigned int n)
{
	unsigned char *d = (unsigned char *)dst;
	const unsigned char *s = (const unsigned char *)src;
	unsigned int i;

	for (i = 0; i < n; i++)
		d[i] = s[i];
	return dst;
}

void *nb_memset(void *dst, int c, unsigned int n)
{
	unsigned char *d = (unsigned char *)dst;
	unsigned int i;

	for (i = 0; i < n; i++)
		d[i] = (unsigned char)c;
	return dst;
}

int nb_memcmp(const void *a, const void *b, unsigned int n)
{
	const unsigned char *p = (const unsigned char *)a;
	const unsigned char *q = (const unsigned char *)b;
	unsigned int i;

	for (i = 0; i < n; i++) {
		if (p[i] != q[i])
			return p[i] < q[i] ? -1 : 1;
	}
	return 0;
}

unsigned int nb_strlen(const char *s)
{
	unsigned int n = 0;

	while (s[n])
		n++;
	return n;
}

int nb_strcmp(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

/* ---- the application entry --------------------------------------------- */
void nb_main(void) { nb_run(); }

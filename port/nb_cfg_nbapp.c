/* nb_cfg_nbapp.c -- nb_config 现场构造：现在没有 Python 启动器了。
 *
 * 原来 nbcode.cfg 是启动器（calc/main.py）扫描目录后写好的；现在 C 侧用
 * nb_dir_*（固件的 finder）自己扫：工作区 = 应用目录 / C:\DATA / C:\，
 * 每个工作区一份目录表（含一级子目录，比如 .hpappdir 文件夹）。
 * 表的结构与 nb_list.c 的读法一致（见 src/nb_cfg.h）。
 */
#include "nb_common.h"
#include "nb_port.h"
#include "nb_cfg.h"
#undef NB_BLACK
#undef NB_WHITE
#include <nbapp.h>

nb_config nb_cfg_instance;
char nb_cfg_font[64];

const char *nb_cfg_dir_hint(void)
{
	const char *a = nb_app_dir();

	return (a && a[0]) ? a : "";
}

void nb_cfg_defaults(nb_config *c)
{
	nb_memset(c, 0, sizeof(*c));
	c->magic = NB_CFG_MAGIC;
	c->version = NB_CFG_VERSION;
	c->tab_width = 4;
	c->default_workspace = 0;
}

static int cfg_name(nb_config *c, const char *s)
{
	int off = c->names_used;
	int n = 0;

	if (off + NB_CFG_NAME_MAX > (int)sizeof(c->names))
		return -1;
	while (s[n] && n < NB_CFG_NAME_MAX - 1) {
		c->names[off + n] = s[n];
		n++;
	}
	c->names[off + n] = 0;
	c->names_used += n + 1;
	return off;
}

static int cfg_add_dir(nb_config *c, const char *path, unsigned parent)
{
	int d, poff;

	if (c->ndirs >= NB_CFG_MAX_DIRS)
		return -1;
	poff = cfg_name(c, path);
	if (poff < 0)
		return -1;
	d = c->ndirs++;
	c->dir[d].path = (unsigned short)poff;
	c->dir[d].first = (unsigned short)c->nfiles;
	c->dir[d].count = 0;
	c->dir[d].parent = parent;
	return d;
}

static void cfg_scan_dir(nb_config *c, int di, int depth)
{
	nb_dir d;
	char name[NB_CFG_NAME_MAX];
	char full[NB_CFG_PATH_MAX];
	unsigned size;
	int isdir, i, first, added;

	if (di < 0 || di >= c->ndirs)
		return;
	if (!nb_dir_open(&d, c->names + c->dir[di].path)) {
		return;
	}
	/* first/count 必须在「开始扫这个目录」的时候定：cfg_add_dir 那一刻的
	 * c->nfiles 还会被父目录剩下的条目推走，拿那时侯的 first 会把父目录的
	 * 条目当成这个子目录的（→ 递归死循环）。 */
	c->dir[di].first = (unsigned short)c->nfiles;
	c->dir[di].count = 0;
	while (nb_dir_next(&d, name, (unsigned)sizeof(name), &size, &isdir)) {
		int noff;

		if (c->nfiles >= NB_CFG_MAX_FILES)
			break;
		if (isdir) {
			int child = -1;

			/* 子目录：路径 = 父路径 + '\' + 名字；只下探一层 */
			if (depth < 1) {
				nb_str_copy(full, sizeof(full),
					    c->names + c->dir[di].path, -1);
				nb_str_append(full, sizeof(full), "\\");
				nb_str_append(full, sizeof(full), name);
				child = cfg_add_dir(c, full, (unsigned)di);
			}
			if (child < 0)
				continue;
			noff = cfg_name(c, full);
			if (noff < 0)
				continue;
			c->file[c->nfiles].name = (unsigned short)noff;
			c->file[c->nfiles].bytes = (unsigned int)child;
			c->file[c->nfiles].isdir = 1;
			c->nfiles++;
			c->dir[di].count++;
		} else {
			noff = cfg_name(c, name);
			if (noff < 0)
				continue;
			c->file[c->nfiles].name = (unsigned short)noff;
			c->file[c->nfiles].bytes = size;
			c->file[c->nfiles].isdir = 0;
			c->nfiles++;
			c->dir[di].count++;
		}
	}
	nb_dir_close(&d);

	/* 下探刚加进来的子目录（first/added 是这一层自己的条目） */
	first = c->dir[di].first;
	added = c->dir[di].count;
	for (i = 0; i < added; i++) {
		nb_cfg_entry *e = &c->file[first + i];

		if (e->isdir && (int)e->bytes >= 0 && (int)e->bytes < c->ndirs)
			cfg_scan_dir(c, (int)e->bytes, depth + 1);
	}
}


/* ---- setting.json ------------------------------------------------------
 * 原启动器读的那份（theme / tab_width / … / workspaces）。只需要顶层几个键：
 * 找 "key"，跳到 ':'，读值。这是用户手改的文件：读不懂就用默认值。 */
static const char *cfg_skip_ws(const char *p)
{
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
		p++;
	return p;
}

static const char *cfg_find_key(const char *s, const char *key)
{
	const char *p = s;
	unsigned kl = nb_strlen(key);

	while (p && *p) {
		if (*p == '"') {
			unsigned i = 0;
			const char *q = p + 1;

			while (q[i] && q[i] != '"' && i < kl && q[i] == key[i])
				i++;
			if (i == kl && q[i] == '"') {
				const char *v = cfg_skip_ws(q + i + 1);

				if (*v == ':')
					return cfg_skip_ws(v + 1);
			}
		}
		p++;
	}
	return 0;
}

static int cfg_json_int(const char *v, int dflt)
{
	int sign = 1, n = 0, any = 0;

	if (!v)
		return dflt;
	if (*v == '-') {
		sign = -1;
		v++;
	}
	while (*v >= '0' && *v <= '9') {
		n = n * 10 + (*v - '0');
		v++;
		any = 1;
	}
	return any ? sign * n : dflt;
}

static int cfg_json_bool(const char *v, int dflt)
{
	if (!v)
		return dflt;
	if (v[0] == 't' && v[1] == 'r' && v[2] == 'u' && v[3] == 'e')
		return 1;
	if (v[0] == 'f' && v[1] == 'a' && v[2] == 'l' && v[3] == 's')
		return 0;
	return dflt;
}

/* 读一个 JSON 字符串（v 指着开引号）；返回用掉的字符数，0 = 不是字符串 */
static unsigned cfg_json_str(const char *v, char *out, unsigned cap)
{
	unsigned i = 1, n = 0;

	if (!v || *v != '"')
		return 0;
	while (v[i] && v[i] != '"') {
		if (v[i] == '\\' && v[i + 1])
			i++;
		if (n + 1 < cap)
			out[n++] = v[i];
		i++;
	}
	if (v[i] != '"')
		return 0;
	out[n] = 0;
	return i + 1;
}

static void cfg_add_ws(nb_config *c, const char *path)
{
	int j;

	if (!path || !path[0] || c->nworkspaces >= NB_CFG_MAX_WS)
		return;
	for (j = 0; j < c->nworkspaces; j++)
		if (nb_strcmp(c->workspace[j], path) == 0)
			return;
	nb_str_copy(c->workspace[c->nworkspaces], NB_CFG_PATH_MAX, path, -1);
	c->ws_dir[c->nworkspaces] = (int)NB_CFG_NO_DIR;
	c->nworkspaces++;
}

/* "workspaces": [ "C:\\DATA\\src", ["label", "C:\\DATA\\x"] ] */
static void cfg_read_workspaces(nb_config *c, const char *v)
{
	const char *p;
	char tmp[2][NB_CFG_PATH_MAX];

	if (!v || *v != '[')
		return;
	p = cfg_skip_ws(v + 1);
	while (*p && *p != ']') {
		if (*p == '"') {
			unsigned u = cfg_json_str(p, tmp[0], (unsigned)sizeof tmp[0]);

			if (!u)
				break;
			cfg_add_ws(c, tmp[0]);
			p += u;
		} else if (*p == '[') {
			int strs = 0;

			p = cfg_skip_ws(p + 1);
			while (*p && *p != ']') {
				if (*p == '"') {
					unsigned u = cfg_json_str(p, tmp[strs & 1],
								  (unsigned)sizeof tmp[0]);

					if (!u)
						break;
					strs++;
					p += u;
				} else {
					p++;
				}
				p = cfg_skip_ws(p);
				if (*p == ',')
					p = cfg_skip_ws(p + 1);
			}
			if (*p == ']')
				p++;
			if (strs >= 1)
				cfg_add_ws(c, strs >= 2 ? tmp[1] : tmp[0]);
		} else {
			p++;
		}
		p = cfg_skip_ws(p);
		if (*p == ',')
			p = cfg_skip_ws(p + 1);
	}
}

static void cfg_apply_settings(nb_config *c)
{
	char path[NB_CFG_PATH_MAX];
	const char *dir = nb_cfg_dir_hint();
	char *raw;
	int len = 0;
	const char *v;

	if (!dir || !dir[0])
		return;
	nb_str_copy(path, sizeof(path), dir, -1);
	nb_str_append(path, sizeof(path), "\\setting.json");
	raw = nb_file_slurp(path, &len, 0);
	if (!raw)
		return;

	v = cfg_find_key(raw, "theme");
	if (v)
		c->theme = cfg_json_int(v, 0) ? 1 : 0;
	v = cfg_find_key(raw, "tab_width");
	if (v) {
		int t = cfg_json_int(v, 4);

		if (t < 2 || t > 8)
			t = 4;
		c->tab_width = t;
	}
	v = cfg_find_key(raw, "readonly");
	if (v && cfg_json_bool(v, 0))
		c->flags |= NB_CFG_FLAG_READONLY;
	v = cfg_find_key(raw, "highlight");
	if (v && !cfg_json_bool(v, 1))
		c->flags |= NB_CFG_FLAG_NOHIGHLIGHT;
	v = cfg_find_key(raw, "show_line_numbers");
	if (v && !cfg_json_bool(v, 1))
		c->flags |= NB_CFG_FLAG_NOLINENUM;
	v = cfg_find_key(raw, "complete");
	if (v && !cfg_json_bool(v, 1))
		c->flags |= NB_CFG_FLAG_NOCOMPLETE;
	v = cfg_find_key(raw, "indent_guides");
	if (v && !cfg_json_bool(v, 1))
		c->flags |= NB_CFG_FLAG_NOGUIDES;
	v = cfg_find_key(raw, "language");
	if (v) {
		char l[16];
		unsigned u = cfg_json_str(v, l, (unsigned)sizeof l);

		if (u) {
			if (nb_strcmp(l, "ppl") == 0)
				c->language = NB_LANG_PPL;
			else if (nb_strcmp(l, "lua") == 0)
				c->language = NB_LANG_LUA;
			else if (nb_strcmp(l, "py") == 0 || nb_strcmp(l, "python") == 0)
				c->language = NB_LANG_PY;
			else if (nb_strcmp(l, "c") == 0)
				c->language = NB_LANG_C;
			else if (nb_strcmp(l, "txt") == 0 || nb_strcmp(l, "text") == 0)
				c->language = NB_LANG_TXT;
			else
				c->language = NB_LANG_AUTO;
		}
	}
	v = cfg_find_key(raw, "font");
	if (v) {
		char ff[64];

		if (cfg_json_str(v, ff, (unsigned)sizeof ff))
			nb_str_copy(nb_cfg_font, sizeof nb_cfg_font, ff, -1);
	}
	/* "open_file": 启动时直接打开这个文件（原启动器也有这一项）；"" = 文件列表 */
	v = cfg_find_key(raw, "open_file");
	if (v) {
		char of[NB_CFG_PATH_MAX];

		if (cfg_json_str(v, of, (unsigned)sizeof of))
			nb_str_copy(c->open_file, sizeof(c->open_file), of, -1);
	}
	v = cfg_find_key(raw, "workspaces");
	if (v)
		cfg_read_workspaces(c, v);
	v = cfg_find_key(raw, "default_workspace");
	if (v) {
		int d = cfg_json_int(v, 0);

		if (d >= 0 && d < c->nworkspaces)
			c->default_workspace = d;
	}
	nb_free(raw);
}

int nb_cfg_load(nb_config *c, const char *dir)
{
	static const char *defs[3] = { 0, "C:\\DATA", "C:\\" };
	int i, n;
	unsigned t0 = nb_millis();

	(void)dir;
	nb_cfg_defaults(c);
	cfg_apply_settings(c);          /* setting.json：theme/tab/lang/flags/workspaces */
	defs[0] = nb_cfg_dir_hint();

	for (i = 0; i < 3 && c->nworkspaces == 0 && c->nworkspaces < NB_CFG_MAX_WS; i++) {
		int j, dup = 0;

		if (!defs[i] || !defs[i][0])
			continue;
		for (j = 0; j < c->nworkspaces; j++) {
			if (nb_strcmp(c->workspace[j], defs[i]) == 0) {
				dup = 1;
				break;
			}
		}
		if (dup)
			continue;
		nb_str_copy(c->workspace[c->nworkspaces], NB_CFG_PATH_MAX,
			    defs[i], -1);
		c->ws_dir[c->nworkspaces] = (int)NB_CFG_NO_DIR;
		c->nworkspaces++;
	}

	for (i = 0; i < c->nworkspaces; i++) {
		int d = cfg_add_dir(c, c->workspace[i], NB_CFG_NO_DIR);

		if (d >= 0) {
			c->ws_dir[i] = d;
			cfg_scan_dir(c, d, 0);
		}
	}

	if (c->nworkspaces > 0) {
		nb_str_copy(c->cwd, sizeof(c->cwd), c->workspace[0], -1);
		/* 日志/剪贴板都挂在 logpath 上（nb_app.c 靠它判断要不要写） */
		nb_str_copy(c->logpath, sizeof(c->logpath), c->workspace[0], -1);
		nb_str_append(c->logpath, sizeof(c->logpath), "\\log.txt");
	}
	n = c->nfiles;
	nb_log_num("cfg: files=", (unsigned)n);
	nb_log_num("cfg: dirs=", (unsigned)c->ndirs);
	nb_log_num("cfg scan ms=", nb_millis() - t0);
	return 1;
}

const nb_config *nb_config_get(void) { return &nb_cfg_instance; }

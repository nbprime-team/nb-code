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

int nb_cfg_load(nb_config *c, const char *dir)
{
	static const char *defs[3] = { 0, "C:\\DATA", "C:\\" };
	int i, n;

	(void)dir;
	nb_cfg_defaults(c);
	defs[0] = nb_cfg_dir_hint();

	for (i = 0; i < 3 && c->nworkspaces < NB_CFG_MAX_WS; i++) {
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
	return 1;
}

const nb_config *nb_config_get(void) { return &nb_cfg_instance; }

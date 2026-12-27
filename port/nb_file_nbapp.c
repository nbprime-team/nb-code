/* nb_file_nbapp.c -- nb_port.h 的文件接口，落在 nbapp 的 nb_open 系列上。 */
#include "nb_common.h"
#include "nb_port.h"
#undef NB_BLACK
#undef NB_WHITE
#include <nbapp.h>

void *nb_file_open(const char *path, const char *mode)
{
	if (!path || !mode)
		return NB_NULL;
	return nb_open(path, mode);
}

int nb_file_read(void *h, char *buf, int len)
{
	if (!h || len <= 0)
		return 0;
	return nb_read(h, buf, len);
}

int nb_file_write(void *h, const char *buf, int len)
{
	if (!h || len <= 0)
		return 0;
	return nb_write(h, buf, len);
}

int nb_file_close(void *h)
{
	if (!h)
		return 0;
	nb_close(h);
	return 0;
}

int nb_file_size(const char *path)
{
	void *h = nb_file_open(path, "rb");
	int n;

	if (!h)
		return -1;
	n = nb_size(h);
	nb_file_close(h);
	return n;
}

char *nb_file_slurp(const char *path, int *len, const char **err)
{
	void *h;
	char *buf;
	int n;

	if (err)
		*err = "open failed";
	h = nb_file_open(path, "rb");
	if (!h)
		return NB_NULL;
	n = nb_size(h);
	if (n < 0) {
		nb_file_close(h);
		if (err)
			*err = "no size";
		return NB_NULL;
	}
	if (n > NB_FILE_MAX) {
		nb_file_close(h);
		if (err)
			*err = "file too big";
		return NB_NULL;
	}
	buf = (char *)nb_alloc((unsigned int)n + 1);
	if (!buf) {
		nb_file_close(h);
		if (err)
			*err = "no memory";
		return NB_NULL;
	}
	if (n > 0) {
		int got = nb_file_read(h, buf, n);

		if (got != n) {
			nb_free(buf);
			nb_file_close(h);
			if (err)
				*err = "read failed";
			return NB_NULL;
		}
	}
	buf[n] = 0;
	nb_file_close(h);
	if (len)
		*len = n;
	return buf;
}

static int write_all(const char *path, const char *data, int len,
		     const char **err)
{
	void *h = nb_file_open(path, "wb+");

	if (!h) {
		if (err)
			*err = "cannot create";
		return 0;
	}
	if (len > 0 && nb_file_write(h, data, len) != len) {
		nb_file_close(h);
		if (err)
			*err = "short write";
		return 0;
	}
	nb_file_close(h);
	return 1;
}

/* 原子保存：先写 .new，再把原来的删掉、把 .new 改名为它。
 * nbapp 有 nb_file_rename（_wrename），比原来"读回来再写一遍"省一半。 */
int nb_file_spit(const char *path, const char *data, int len, const char **err)
{
	char tmp[NB_PATH_MAX];

	if (err)
		*err = "";
	if (nb_strlen(path) + 5 > NB_PATH_MAX) {
		if (err)
			*err = "path too long";
		return 0;
	}
	nb_str_copy(tmp, sizeof(tmp), path, -1);
	nb_str_append(tmp, sizeof(tmp), ".new");
	if (!write_all(tmp, data, len, err))
		return 0;
	{
		int ok = nb_file_rename(tmp, path) == 0;

		if (!ok) {
			/* 改名失败：删了旧名再写（退路） */
			nb_file_remove(path);
			ok = write_all(path, data, len, err);
			nb_file_remove(tmp);
		}
		return ok;
	}
}

/* nb_file_delete：1 = 删掉了（nbapp 的 nb_file_remove 返回固件码，0 才是成功）。 */
int nb_file_delete(const char *path)
{
	return nb_file_remove(path) == 0;
}

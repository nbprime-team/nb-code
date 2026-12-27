/* hello.c -- nbCode 的样例文件
 *
 * 中英文 2:1：英文 8 px，中文 16 px
 */
#include <stdio.h>

static int 计数 = 0;

int main(void)
{
	for (int i = 0; i < 10; i++) {
		计数 += i;   /* 累加 */
	}
	printf("你好，世界 %d\n", 计数);
	return 0;
}

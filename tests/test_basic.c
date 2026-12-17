#include "../includes/ft_malloc.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>

#define R	"\033[0m"
#define B	"\033[1m"
#define G	"\033[1;32m"
#define RD	"\033[1;31m"
#define C	"\033[1;36m"
#define Y	"\033[1;33m"
#define D	"\033[2m"

static int	g_fail;
static int	g_color;

static void	check(int ok, const char *msg)
{
	if (!ok)
	{
		if (g_color)
			printf("%s✗ FAIL%s  %s\n", RD, R, msg);
		else
			printf("FAIL: %s\n", msg);
		g_fail++;
	}
	else if (g_color)
		printf("%s✓ OK%s    %s\n", G, R, msg);
	else
		printf("OK:   %s\n", msg);
}

static void	banner(const char *title)
{
	if (g_color)
		printf("\n%s%s── %s ──%s\n", B, C, title, R);
	else
		printf("\n=== %s ===\n", title);
}

int	main(void)
{
	void	*p;
	void	*q;
	void	*r;
	char	*s;
	int		i;

	g_fail = 0;
	g_color = !(getenv("FT_MALLOC_NOCOLOR") && getenv("FT_MALLOC_NOCOLOR")[0] == '1');
	setvbuf(stdout, NULL, _IONBF, 0);

	if (g_color)
		printf("%s%smalloc basic suite%s\n", B, Y, R);

	p = malloc(0);
	check(p != NULL, "malloc(0) returns non-NULL");
	check(((uintptr_t)p % 16) == 0, "malloc(0) aligned");
	free(p);

	free(NULL);
	check(1, "free(NULL) no-op");

	p = malloc(42);
	check(p != NULL, "malloc(42)");
	check(((uintptr_t)p % 16) == 0, "malloc(42) aligned");
	memset(p, 'A', 42);

	q = malloc(200);
	check(q != NULL, "malloc(200) SMALL");
	check(((uintptr_t)q % 16) == 0, "malloc(200) aligned");

	r = malloc(4096);
	check(r != NULL, "malloc(4096) LARGE");
	check(((uintptr_t)r % 16) == 0, "malloc(4096) aligned");

	s = (char *)realloc(p, 80);
	check(s != NULL, "realloc grow");
	check(s[0] == 'A', "realloc preserves data");
	p = s;

	p = realloc(p, 20);
	check(p != NULL, "realloc shrink");

	free(p);
	free(q);
	free(r);

	p = malloc(64);
	q = realloc(NULL, 64);
	check(q != NULL, "realloc(NULL, 64) == malloc");
	free(p);
	r = realloc(q, 0);
	check(r == NULL, "realloc(ptr, 0) returns NULL");

	banner("show_alloc_mem");
	p = malloc(42);
	q = malloc(500);
	r = malloc(8000);
	show_alloc_mem();
	banner("show_alloc_mem_ex");
	show_alloc_mem_ex();
	free(p);
	free(q);
	free(r);

	for (i = 0; i < 150; i++)
	{
		p = malloc(32);
		if (!p)
			break ;
		free(p);
	}
	check(i == 150, "150 tiny alloc/free cycles");
	{
		void	*arr[120];

		for (i = 0; i < 120; i++)
			arr[i] = malloc(64);
		check(arr[119] != NULL, "120 tiny allocations");
		for (i = 0; i < 120; i++)
			free(arr[i]);
		check(1, "freed 120 tiny allocations");
	}

	if (g_fail == 0)
	{
		if (g_color)
			printf("\n%s%s✓ All basic tests passed.%s\n", B, G, R);
		else
			printf("\nAll basic tests passed.\n");
	}
	else if (g_color)
		printf("\n%s%s✗ %d test(s) failed.%s\n", B, RD, g_fail, R);
	else
		printf("\n%d test(s) failed.\n", g_fail);
	return (g_fail != 0);
}

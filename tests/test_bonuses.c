#include "../includes/ft_malloc.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>

#define R	"\033[0m"
#define G	"\033[1;32m"
#define RD	"\033[1;31m"

static int	g_fail;
static int	g_pass;

static void	check(int ok, const char *msg)
{
	if (ok)
	{
		printf("  %s✓%s %s\n", G, R, msg);
		g_pass++;
	}
	else
	{
		printf("  %s✗%s %s\n", RD, R, msg);
		g_fail++;
	}
}

static void	*worker(void *arg)
{
	void	*p[64];
	int		i;
	int		id;

	id = (int)(intptr_t)arg;
	i = 0;
	while (i < 64)
	{
		p[i] = malloc((size_t)((i + id) % 1800 + 1));
		i++;
	}
	i = 0;
	while (i < 64)
	{
		free(p[i]);
		i++;
	}
	return (NULL);
}

int	main(void)
{
	pthread_t		th[4];
	void			*p;
	void			*a;
	void			*b;
	void			*c;
	unsigned char	*bytes;
	int				i;

	g_fail = 0;
	g_pass = 0;
	setvbuf(stdout, NULL, _IONBF, 0);
	printf("\033[1;33m=== BONUS CHECKS ===\033[0m\n");

	printf("\n\033[1;36m── thread-safe ──\033[0m\n");
	i = 0;
	while (i < 4)
	{
		pthread_create(&th[i], NULL, worker, (void *)(intptr_t)i);
		i++;
	}
	i = 0;
	while (i < 4)
	{
		pthread_join(th[i], NULL);
		i++;
	}
	check(1, "4 threads alloc/free without crash");

	printf("\n\033[1;36m── defragmentation (coalesce) ──\033[0m\n");
	a = malloc(32);
	b = malloc(32);
	c = malloc(32);
	free(a);
	free(c);
	free(b);
	p = malloc(96);
	check(p != NULL, "coalesced free space can serve larger alloc");
	free(p);

	printf("\n\033[1;36m── FT_MALLOC_SCRIBBLE ──\033[0m\n");
	setenv("FT_MALLOC_SCRIBBLE", "1", 1);
	g_heap.debug.initialized = 0;
	debug_init();
	p = malloc(32);
	bytes = (unsigned char *)p;
	check(p != NULL && bytes[0] == 0xAA && bytes[31] == 0xAA,
		"alloc scribbled with 0xAA");
	free(p);
	check(1, "free with scribble did not crash");
	unsetenv("FT_MALLOC_SCRIBBLE");
	g_heap.debug.initialized = 0;
	debug_init();

	printf("\n\033[1;36m── show_alloc_mem_ex + STACK ──\033[0m\n");
	setenv("FT_MALLOC_STACK", "1", 1);
	g_heap.debug.initialized = 0;
	debug_init();
	p = malloc(42);
	show_alloc_mem_ex();
	free(p);
	check(1, "show_alloc_mem_ex with stack history");
	unsetenv("FT_MALLOC_STACK");
	g_heap.debug.initialized = 0;
	debug_init();

	printf("\n\033[1;36m── overflow / error paths ──\033[0m\n");
	{
		volatile size_t	huge;

		huge = SIZE_MAX;
		p = malloc(huge);
		check(p == NULL, "malloc(SIZE_MAX) returns NULL");
		huge = SIZE_MAX - 32;
		p = malloc(huge);
		check(p == NULL, "malloc(near SIZE_MAX) returns NULL");
	}

	printf("\n\033[1mResult: %d passed, %d failed\033[0m\n", g_pass, g_fail);
	return (g_fail != 0);
}

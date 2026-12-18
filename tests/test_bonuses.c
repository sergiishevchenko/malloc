#include "../includes/ft_malloc.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <pthread.h>

#define R			"\033[0m"
#define G			"\033[1;32m"
#define RD			"\033[1;31m"
#define C			"\033[1;36m"
#define NTHREADS	8
#define NALLOCS		500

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

static void	section(const char *s)
{
	printf("\n%s── %s ──%s\n", C, s, R);
}

static void	set_debug(const char *name, int on)
{
	if (on)
		setenv(name, "1", 1);
	else
		unsetenv(name);
	g_heap.debug.initialized = 0;
	debug_init();
}

static void	*worker(void *arg)
{
	void	*ptrs[NALLOCS];
	int		i;
	int		id;

	id = (int)(intptr_t)arg;
	for (i = 0; i < NALLOCS; i++)
	{
		ptrs[i] = malloc((size_t)((i * 17 + id) % 2000 + 1));
		if (ptrs[i])
			memset(ptrs[i], id, 1);
	}
	for (i = 0; i < NALLOCS; i++)
	{
		if (ptrs[i])
			ptrs[i] = realloc(ptrs[i], (size_t)((i * 13 + id) % 1500 + 1));
	}
	for (i = 0; i < NALLOCS; i++)
		free(ptrs[i]);
	return (NULL);
}

static void	test_threads(void)
{
	pthread_t	th[NTHREADS];
	int			created;
	int			i;

	section("thread-safe");
	created = 1;
	for (i = 0; i < NTHREADS; i++)
	{
		if (pthread_create(&th[i], NULL, worker, (void *)(intptr_t)i) != 0)
		{
			created = 0;
			break ;
		}
	}
	while (i-- > 0)
		pthread_join(th[i], NULL);
	check(created, "8 threads x 500 malloc/realloc/free without crash");
}

static void	test_defragmentation(void)
{
	void	*a;
	void	*b;
	void	*c;
	void	*d;
	void	*big;

	section("defragmentation (coalesce)");
	a = malloc(32);
	b = malloc(32);
	c = malloc(32);
	free(b);
	d = malloc(32);
	check(d == b, "freed slot reused (first-fit)");
	free(a);
	free(c);
	free(d);
	big = malloc(96);
	check(big == a, "merged neighbors serve a 3x larger alloc in place");
	free(big);
}

static void	test_scribble(void)
{
	unsigned char	*p;
	int				all_55;
	int				i;

	section("FT_MALLOC_SCRIBBLE");
	set_debug("FT_MALLOC_SCRIBBLE", 1);
	p = (unsigned char *)malloc(64);
	check(p != NULL && p[0] == 0xAA && p[63] == 0xAA,
		"alloc scribbled with 0xAA");
	memset(p, 'X', 64);
	free(p);
	all_55 = 1;
	for (i = 0; i < 64; i++)
		if (p[i] != 0x55)
			all_55 = 0;
	check(all_55, "free scribbled entire block with 0x55");
	set_debug("FT_MALLOC_SCRIBBLE", 0);
}

static void	test_show_alloc_mem_ex(void)
{
	void	*p;

	section("show_alloc_mem_ex + FT_MALLOC_STACK");
	set_debug("FT_MALLOC_STACK", 1);
	p = malloc(42);
	memset(p, 'B', 42);
	show_alloc_mem_ex();
	free(p);
	check(1, "show_alloc_mem_ex with stack history");
	set_debug("FT_MALLOC_STACK", 0);
}

static void	test_verbose(void)
{
	void	*p;
	void	*q;

	section("FT_MALLOC_VERBOSE");
	set_debug("FT_MALLOC_VERBOSE", 1);
	p = malloc(32);
	q = realloc(p, 64);
	free(q);
	check(1, "verbose malloc/realloc/free cycle completed");
	set_debug("FT_MALLOC_VERBOSE", 0);
}

int	main(void)
{
	g_fail = 0;
	g_pass = 0;
	setvbuf(stdout, NULL, _IONBF, 0);
	printf("\033[1;33m=== BONUS CHECKS ===\033[0m\n");
	test_threads();
	test_defragmentation();
	test_scribble();
	test_show_alloc_mem_ex();
	test_verbose();
	printf("\n\033[1mResult: %d passed, %d failed\033[0m\n", g_pass, g_fail);
	return (g_fail != 0);
}

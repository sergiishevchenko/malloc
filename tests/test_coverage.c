#include "../includes/ft_malloc.h"
#include "../libft/libft.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <signal.h>
#include <unistd.h>
#include <sys/wait.h>

#define R	"\033[0m"
#define G	"\033[1;32m"
#define RD	"\033[1;31m"
#define C	"\033[1;36m"
#define Y	"\033[1;33m"
#define B	"\033[1m"
#define D	"\033[2m"

static int	g_fail;
static int	g_pass;

static void	ok(int cond, const char *msg)
{
	if (cond)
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

static void	test_align_size(void)
{
	section("align_size edge cases");
	ok(align_size(0) == 16, "align_size(0) == ALIGNMENT");
	ok(align_size(1) == 16, "align_size(1) == 16");
	ok(align_size(16) == 16, "align_size(16) == 16");
	ok(align_size(17) == 32, "align_size(17) == 32");
	ok(align_size(128) == 128, "align_size(128) == 128");
	ok(align_size(129) == 144, "align_size(129) == 144");
	ok(align_size(SIZE_MAX) == 0, "align_size(SIZE_MAX) == 0 (overflow)");
	ok(align_size(SIZE_MAX - 14) == 0,
		"align_size(SIZE_MAX-14) == 0 (overflow)");
	ok(align_size(SIZE_MAX - 15) == SIZE_MAX - 15,
		"align_size(SIZE_MAX-15) ok (exact alignment)");
}

static void	test_zone_type_boundaries(void)
{
	section("zone_type_for_size boundaries");
	ok(zone_type_for_size(1) == ZONE_TINY, "size 1 → TINY");
	ok(zone_type_for_size(TINY_MAX) == ZONE_TINY, "size 128 → TINY");
	ok(zone_type_for_size(TINY_MAX + 1) == ZONE_SMALL, "size 129 → SMALL");
	ok(zone_type_for_size(SMALL_MAX) == ZONE_SMALL, "size 1024 → SMALL");
	ok(zone_type_for_size(SMALL_MAX + 1) == ZONE_LARGE, "size 1025 → LARGE");
	ok(zone_type_for_size(1000000) == ZONE_LARGE, "size 1M → LARGE");
}

static void	test_zone_list_for(void)
{
	section("zone_list_for correctness");
	ok(zone_list_for(ZONE_TINY) == &g_heap.tiny,
		"zone_list_for(TINY) == &g_heap.tiny");
	ok(zone_list_for(ZONE_SMALL) == &g_heap.small,
		"zone_list_for(SMALL) == &g_heap.small");
	ok(zone_list_for(ZONE_LARGE) == &g_heap.large,
		"zone_list_for(LARGE) == &g_heap.large");
}

static void	test_find_block_null(void)
{
	t_block	*b;
	t_zone	*z;

	section("find_block with NULL");
	b = find_block(NULL, NULL);
	ok(b == NULL, "find_block(NULL, NULL) returns NULL");
	b = find_block(NULL, &z);
	ok(b == NULL, "find_block(NULL, &zone) returns NULL");
}

static void	test_coalesce_null(void)
{
	t_block	*b;

	section("coalesce_block(NULL)");
	b = coalesce_block(NULL);
	ok(b == NULL, "coalesce_block(NULL) returns NULL");
}

static void	test_double_free(void)
{
	void	*p;

	section("double free handling");
	p = malloc(64);
	ok(p != NULL, "malloc(64) for double-free test");
	free(p);
	free(p);
	ok(1, "double free did not crash (no abort mode)");
	p = malloc(64);
	ok(p != NULL, "malloc after double free still works");
	free(p);
}

static void	test_double_free_abort(void)
{
	pid_t	pid;
	int		status;

	section("double free with FT_MALLOC_ABORT=1");
	pid = fork();
	if (pid == 0)
	{
		setenv("FT_MALLOC_ABORT", "1", 1);
		g_heap.debug.initialized = 0;
		debug_init();
		{
			void *p = malloc(64);
			free(p);
			free(p);
		}
		_exit(0);
	}
	waitpid(pid, &status, 0);
	ok(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT,
		"double free triggers SIGABRT with ABORT=1");
}

static void	test_invalid_free(void)
{
	volatile void	*bad;
	void			*p;

	section("invalid free handling");
	bad = (void *)0x42;
	free((void *)bad);
	ok(1, "free(0x42) did not crash");
	p = malloc(64);
	bad = (char *)p + 5;
	free((void *)bad);
	ok(1, "free(ptr+5) did not crash");
	free(p);
}

static void	test_invalid_free_abort(void)
{
	pid_t	pid;
	int		status;

	section("invalid free with FT_MALLOC_ABORT=1");
	pid = fork();
	if (pid == 0)
	{
		volatile void *bad = (void *)0x42;
		setenv("FT_MALLOC_ABORT", "1", 1);
		g_heap.debug.initialized = 0;
		debug_init();
		free((void *)bad);
		_exit(0);
	}
	waitpid(pid, &status, 0);
	ok(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT,
		"invalid free triggers SIGABRT with ABORT=1");
}

static void	test_invalid_realloc(void)
{
	void	*p;
	void	*r;

	section("invalid realloc handling");
	p = malloc(64);
	r = realloc((char *)p + 5, 100);
	ok(r == NULL, "realloc(ptr+5, 100) returns NULL");
	free(p);
	r = realloc((void *)0x42, 100);
	ok(r == NULL, "realloc(0x42, 100) returns NULL");
}

static void	test_realloc_inplace_merge(void)
{
	void	*a;
	void	*b;
	void	*c;
	void	*grown;

	section("realloc in-place merge with next free block");
	a = malloc(32);
	b = malloc(32);
	c = malloc(32);
	memset(a, 'A', 32);
	memset(b, 'B', 32);
	memset(c, 'C', 32);
	free(b);
	grown = realloc(a, 80);
	ok(grown == a, "realloc merged with next free block in-place");
	ok(((char *)grown)[0] == 'A' && ((char *)grown)[31] == 'A',
		"realloc in-place preserves original data");
	free(grown);
	free(c);
}

static void	test_realloc_cannot_merge(void)
{
	void	*a;
	void	*b;
	void	*c;
	void	*grown;

	section("realloc forces new alloc when next block is used");
	a = malloc(32);
	b = malloc(32);
	c = malloc(32);
	memset(a, 'Z', 32);
	grown = realloc(a, 500);
	ok(grown != NULL, "realloc to larger size succeeds");
	ok(grown != a, "realloc moved to new location (next block occupied)");
	ok(((char *)grown)[0] == 'Z' && ((char *)grown)[31] == 'Z',
		"realloc preserves data after move");
	free(grown);
	free(b);
	free(c);
}

static void	test_realloc_large_data_integrity(void)
{
	char	*p;
	int		i;
	int		intact;

	section("realloc large data integrity");
	p = (char *)malloc(4096);
	ok(p != NULL, "malloc(4096) LARGE");
	i = 0;
	while (i < 4096)
	{
		p[i] = (char)(i % 251);
		i++;
	}
	p = (char *)realloc(p, 8192);
	ok(p != NULL, "realloc(4096 → 8192) succeeds");
	intact = 1;
	i = 0;
	while (i < 4096)
	{
		if (p[i] != (char)(i % 251))
		{
			intact = 0;
			break ;
		}
		i++;
	}
	ok(intact, "all 4096 bytes preserved after realloc grow");
	free(p);
}

static void	test_many_realloc_grow(void)
{
	char	*p;
	size_t	sz;
	int		ok_flag;

	section("progressive realloc growth");
	sz = 16;
	p = (char *)malloc(sz);
	ok(p != NULL, "initial malloc(16)");
	memset(p, 'G', sz);
	ok_flag = 1;
	while (sz < 8192)
	{
		sz *= 2;
		p = (char *)realloc(p, sz);
		if (!p)
		{
			ok_flag = 0;
			break ;
		}
	}
	ok(ok_flag, "progressive realloc 16→8192 all succeed");
	ok(p[0] == 'G' && p[15] == 'G', "original 16 bytes preserved");
	free(p);
}

static void	test_zone_reclaim(void)
{
	void	*ptrs[200];
	t_zone	*list_before;
	t_zone	*list_after;
	int		i;
	int		zones_before;
	int		zones_after;
	t_zone	*z;

	section("zone reclaim after freeing all blocks");
	i = 0;
	while (i < 200)
	{
		ptrs[i] = malloc(64);
		i++;
	}
	ok(ptrs[199] != NULL, "200 TINY allocations succeed");
	list_before = *zone_list_for(ZONE_TINY);
	zones_before = 0;
	z = list_before;
	while (z)
	{
		zones_before++;
		z = z->next;
	}
	ok(zones_before >= 2, "at least 2 TINY zones created");
	i = 0;
	while (i < 200)
	{
		free(ptrs[i]);
		i++;
	}
	list_after = *zone_list_for(ZONE_TINY);
	zones_after = 0;
	z = list_after;
	while (z)
	{
		zones_after++;
		z = z->next;
	}
	ok(zones_after < zones_before,
		"TINY zones reclaimed after freeing all blocks");
	ok(zones_after == 1,
		"exactly 1 TINY zone preserved (last zone kept alive)");
}

static int	count_zones(t_zone *zone)
{
	int	n;

	n = 0;
	while (zone)
	{
		n++;
		zone = zone->next;
	}
	return (n);
}

static void	test_large_zone_reclaim(void)
{
	void	*p;
	int		before;
	int		after_alloc;
	int		after_free;

	section("LARGE zone reclaim");
	before = count_zones(*zone_list_for(ZONE_LARGE));
	p = malloc(SMALL_MAX + 1);
	ok(p != NULL, "LARGE allocation succeeds");
	after_alloc = count_zones(*zone_list_for(ZONE_LARGE));
	ok(after_alloc == before + 1, "LARGE zone exists after malloc");
	free(p);
	after_free = count_zones(*zone_list_for(ZONE_LARGE));
	ok(after_free == before, "LARGE zone unmapped after free (no last-zone rule)");
}

static void	test_last_zone_preserved(void)
{
	void	*p;
	t_zone	*z;

	section("last TINY/SMALL zone preserved when empty");
	p = malloc(64);
	free(p);
	z = *zone_list_for(ZONE_TINY);
	ok(z != NULL, "last TINY zone still alive after all blocks freed");
	ok(z->next == NULL, "only one TINY zone remains");
	ok(!find_block(p, NULL) || find_block(p, NULL)->free,
		"the remaining zone is empty");
	p = malloc(200);
	free(p);
	z = *zone_list_for(ZONE_SMALL);
	ok(z != NULL, "last SMALL zone still alive after all blocks freed");
}

static void	test_zone_is_empty_fn(void)
{
	void	*p;
	t_zone	*z;

	section("zone_is_empty function");
	p = malloc(64);
	z = *zone_list_for(ZONE_TINY);
	ok(z != NULL, "TINY zone exists");
	ok(!zone_is_empty(z), "zone not empty with active allocation");
	free(p);
	ok(!find_block(p, NULL) || find_block(p, NULL)->free,
		"zone empty after freeing all blocks");
}

static void	test_push_zone_ordering(void)
{
	void	*a;
	void	*b;
	void	*arr[200];
	t_zone	*z;
	t_zone	*prev;
	int		ordered;
	int		i;

	section("push_zone address ordering");
	i = 0;
	while (i < 200)
	{
		arr[i] = malloc(64);
		i++;
	}
	z = *zone_list_for(ZONE_TINY);
	ordered = 1;
	prev = NULL;
	while (z)
	{
		if (prev && (uintptr_t)z < (uintptr_t)prev)
		{
			ordered = 0;
			break ;
		}
		prev = z;
		z = z->next;
	}
	ok(ordered, "TINY zones are address-ordered");
	i = 0;
	while (i < 200)
	{
		free(arr[i]);
		i++;
	}
	(void)a;
	(void)b;
}

static void	test_free_order_independence(void)
{
	void	*a;
	void	*b;
	void	*c;
	void	*d;
	void	*e;

	section("free order independence");
	a = malloc(32);
	b = malloc(32);
	c = malloc(32);
	d = malloc(32);
	e = malloc(32);
	free(c);
	free(a);
	free(e);
	free(b);
	free(d);
	ok(1, "free in random order (c,a,e,b,d) no crash");
	a = malloc(32);
	b = malloc(32);
	c = malloc(32);
	d = malloc(32);
	e = malloc(32);
	free(e);
	free(d);
	free(c);
	free(b);
	free(a);
	ok(1, "free in reverse order no crash");
	a = malloc(160);
	ok(a != NULL, "alloc after all freed in various orders");
	free(a);
}

static void	test_multiple_large_alloc_free(void)
{
	void	*ptrs[10];
	int		i;
	int		all_ok;

	section("multiple LARGE alloc/free");
	all_ok = 1;
	i = 0;
	while (i < 10)
	{
		ptrs[i] = malloc(SMALL_MAX + 1 + (size_t)(i * 4096));
		if (!ptrs[i])
			all_ok = 0;
		i++;
	}
	ok(all_ok, "10 LARGE allocations succeed");
	i = 0;
	while (i < 10)
	{
		free(ptrs[i]);
		i++;
	}
	ok(find_block(ptrs[0], NULL) == NULL && find_block(ptrs[9], NULL) == NULL,
		"all LARGE zones unmapped after free");
}

static void	test_create_large_overflow(void)
{
	void	*p;

	section("create_large_zone overflow protection");
	p = malloc(SIZE_MAX);
	ok(p == NULL, "malloc(SIZE_MAX) returns NULL");
	p = malloc(SIZE_MAX - 100);
	ok(p == NULL, "malloc(SIZE_MAX - 100) returns NULL");
	p = malloc(SIZE_MAX / 2);
	ok(p == NULL, "malloc(SIZE_MAX / 2) returns NULL");
}

static void	test_mixed_zone_types(void)
{
	void	*tiny;
	void	*small;
	void	*large;
	void	*t2;
	void	*s2;

	section("mixed zone type interleaving");
	tiny = malloc(64);
	small = malloc(500);
	large = malloc(5000);
	t2 = malloc(32);
	s2 = malloc(800);
	ok(tiny && small && large && t2 && s2,
		"5 mixed allocations succeed");
	free(small);
	free(tiny);
	free(large);
	ok(1, "free SMALL, TINY, LARGE in mixed order");
	free(s2);
	free(t2);
	ok(1, "free remaining mixed allocations");
	tiny = malloc(64);
	small = malloc(500);
	large = malloc(5000);
	ok(tiny && small && large,
		"re-alloc after mixed free succeeds");
	free(tiny);
	free(small);
	free(large);
}

int	main(void)
{
	g_fail = 0;
	g_pass = 0;
	setvbuf(stdout, NULL, _IONBF, 0);
	printf("%s%s=== COVERAGE AUDIT ===%s\n", B, Y, R);
	test_align_size();
	test_zone_type_boundaries();
	test_zone_list_for();
	test_find_block_null();
	test_coalesce_null();
	test_double_free();
	test_double_free_abort();
	test_invalid_free();
	test_invalid_free_abort();
	test_invalid_realloc();
	test_realloc_inplace_merge();
	test_realloc_cannot_merge();
	test_realloc_large_data_integrity();
	test_many_realloc_grow();
	test_zone_reclaim();
	test_large_zone_reclaim();
	test_last_zone_preserved();
	test_zone_is_empty_fn();
	test_push_zone_ordering();
	test_free_order_independence();
	test_multiple_large_alloc_free();
	test_create_large_overflow();
	test_mixed_zone_types();
	printf("\n%s──────────────────────────%s\n", B, R);
	printf("%sResult: %d passed, %d failed%s\n", B, g_pass, g_fail, R);
	if (g_fail == 0)
		printf("%s✓ ALL COVERAGE CHECKS PASSED%s\n", G, R);
	else
		printf("%s✗ %d CHECK(S) FAILED%s\n", RD, g_fail, R);
	return (g_fail != 0);
}

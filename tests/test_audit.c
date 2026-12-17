#include "../includes/ft_malloc.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>

static int g_fail;
static int g_pass;

static void ok(int cond, const char *msg)
{
	if (cond) { printf("  \033[32m✓\033[0m %s\n", msg); g_pass++; }
	else      { printf("  \033[31m✗\033[0m %s\n", msg); g_fail++; }
}

static void section(const char *s)
{
	printf("\n\033[1;36m── %s ──\033[0m\n", s);
}

int	main(void)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	printf("\033[1;33m=== FULL AUDIT ===\033[0m\n");

	section("Zone geometry");
	{
		size_t page = get_page_size();
		size_t tz = zone_size_for(ZONE_TINY);
		size_t sz = zone_size_for(ZONE_SMALL);
		size_t tiny_slot = sizeof(t_block) + TINY_MAX;
		size_t small_slot = sizeof(t_block) + SMALL_MAX;
		size_t tiny_cap = (tz - sizeof(t_zone)) / tiny_slot;
		size_t small_cap = (sz - sizeof(t_zone)) / small_slot;

		printf("    pagesize=%zu  t_block=%zu  t_zone=%zu\n",
			page, sizeof(t_block), sizeof(t_zone));
		printf("    TINY zone=%zu  SMALL zone=%zu\n", tz, sz);
		printf("    TINY cap=%zu  SMALL cap=%zu\n", tiny_cap, small_cap);

		ok(tz % page == 0, "TINY zone size is page-aligned");
		ok(sz % page == 0, "SMALL zone size is page-aligned");
		ok(tiny_cap >= 100, "TINY zone fits >= 100 allocations");
		ok(small_cap >= 100, "SMALL zone fits >= 100 allocations");
	}

	section("Alignment (all zone types)");
	{
		size_t sizes[] = {1, 8, 15, 16, 42, 64, TINY_MAX, TINY_MAX+1,
			200, 512, SMALL_MAX, SMALL_MAX+1, 4096, 65536};
		size_t n = sizeof(sizes) / sizeof(sizes[0]);
		int all_ok = 1;
		for (size_t i = 0; i < n; i++) {
			void *p = malloc(sizes[i]);
			if (!p || (uintptr_t)p % 16 != 0) {
				printf("    FAIL: malloc(%zu) = %p\n", sizes[i], p);
				all_ok = 0;
			}
			free(p);
		}
		ok(all_ok, "all 14 sizes return 16-byte aligned pointers");
	}

	section("malloc edge cases");
	{
		void *p = malloc(0);
		ok(p != NULL, "malloc(0) returns non-NULL");
		free(p);

		free(NULL);
		ok(1, "free(NULL) is a no-op");

		void *q = malloc(1);
		ok(q != NULL, "malloc(1) succeeds");
		free(q);
	}

	section("realloc semantics");
	{
		void *p = malloc(42);
		memset(p, 'X', 42);

		void *q = realloc(p, 100);
		ok(q != NULL, "realloc grow succeeds");
		ok(((char *)q)[0] == 'X' && ((char *)q)[41] == 'X',
			"realloc preserves old data on grow");

		void *r = realloc(q, 20);
		ok(r != NULL, "realloc shrink succeeds");
		ok(((char *)r)[0] == 'X' && ((char *)r)[19] == 'X',
			"realloc preserves data on shrink");
		free(r);

		void *s = realloc(NULL, 64);
		ok(s != NULL, "realloc(NULL, 64) == malloc(64)");
		free(s);

		void *t = malloc(32);
		void *u = realloc(t, 0);
		ok(u == NULL, "realloc(ptr, 0) returns NULL");
	}

	section("LARGE allocations");
	{
		void *a = malloc(SMALL_MAX + 1);
		void *b = malloc(100000);
		ok(a != NULL, "malloc(1025) LARGE succeeds");
		ok(b != NULL, "malloc(100000) LARGE succeeds");
		ok((uintptr_t)a % 16 == 0, "LARGE is aligned");
		memset(a, 'L', SMALL_MAX + 1);
		memset(b, 'M', 100000);
		free(a);
		free(b);
		ok(1, "LARGE free succeeds (munmap)");
	}

	section("Zone expansion (>100 TINY allocations)");
	{
		void *arr[200];
		int alloc_ok = 1;
		for (int i = 0; i < 200; i++) {
			arr[i] = malloc(64);
			if (!arr[i]) { alloc_ok = 0; break; }
		}
		ok(alloc_ok, "200 TINY allocations succeed (needs 2+ zones)");
		for (int i = 0; i < 200; i++)
			free(arr[i]);
		ok(1, "all 200 freed without crash");
	}

	section("Zone expansion (>100 SMALL allocations)");
	{
		void *arr[150];
		int alloc_ok = 1;
		for (int i = 0; i < 150; i++) {
			arr[i] = malloc(TINY_MAX + 1);
			if (!arr[i]) { alloc_ok = 0; break; }
		}
		ok(alloc_ok, "150 SMALL allocations succeed (needs 2+ zones)");
		for (int i = 0; i < 150; i++)
			free(arr[i]);
		ok(1, "all 150 freed without crash");
	}

	section("Coalesce / defragmentation");
	{
		void *a = malloc(32);
		void *b = malloc(32);
		void *c = malloc(32);
		free(b);
		void *d = malloc(32);
		ok(d == b, "freed slot reused (first-fit after coalesce)");
		free(a);
		free(c);
		free(d);

		void *big = malloc(96);
		ok(big != NULL, "alloc after coalescing neighbors");
		free(big);
	}

	section("show_alloc_mem format (visual check)");
	{
		void *p1 = malloc(42);
		void *p2 = malloc(500);
		void *p3 = malloc(8000);
		show_alloc_mem();
		free(p1);
		free(p2);
		free(p3);
		ok(1, "show_alloc_mem ran without crash");
	}

	section("show_alloc_mem_ex (visual check)");
	{
		void *p1 = malloc(42);
		show_alloc_mem_ex();
		free(p1);
		ok(1, "show_alloc_mem_ex ran without crash");
	}

	printf("\n\033[1m──────────────────────────\033[0m\n");
	printf("\033[1mResult: %d passed, %d failed\033[0m\n", g_pass, g_fail);
	if (g_fail == 0)
		printf("\033[1;32m✓ ALL CHECKS PASSED\033[0m\n");
	else
		printf("\033[1;31m✗ %d CHECK(S) FAILED\033[0m\n", g_fail);
	return (g_fail != 0);
}

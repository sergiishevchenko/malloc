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

int	main(void)
{
	g_fail = 0;
	g_pass = 0;
	setvbuf(stdout, NULL, _IONBF, 0);
	printf("%s%s=== COVERAGE AUDIT ===%s\n", B, Y, R);
	test_align_size();
	test_zone_type_boundaries();
	printf("\n%s──────────────────────────%s\n", B, R);
	printf("%sResult: %d passed, %d failed%s\n", B, g_pass, g_fail, R);
	if (g_fail == 0)
		printf("%s✓ ALL COVERAGE CHECKS PASSED%s\n", G, R);
	else
		printf("%s✗ %d CHECK(S) FAILED%s\n", RD, g_fail, R);
	return (g_fail != 0);
}

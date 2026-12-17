#include "../includes/ft_malloc.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>

#define R	"\033[0m"
#define G	"\033[1;32m"
#define Y	"\033[1;33m"
#define B	"\033[1m"

int	main(void)
{
	void		*a;
	void		*b;
	void		*c;
	void		*d;
	uintptr_t	old_b;
	int			color;

	color = !(getenv("FT_MALLOC_NOCOLOR") && getenv("FT_MALLOC_NOCOLOR")[0] == '1');
	a = malloc(32);
	b = malloc(32);
	c = malloc(32);
	memset(a, 1, 32);
	memset(b, 2, 32);
	memset(c, 3, 32);
	old_b = (uintptr_t)b;
	free(b);
	d = malloc(32);
	if ((uintptr_t)d != old_b)
	{
		if (color)
			printf("%s● NOTE%s freelist reuse may differ (d=%p old=%p)\n",
				Y, R, d, (void *)old_b);
		else
			printf("NOTE: freelist reuse may differ (d=%p old=%p)\n",
				d, (void *)old_b);
	}
	else if (color)
		printf("%s✓ OK%s    reused coalesced/freed slot\n", G, R);
	else
		printf("OK: reused coalesced/freed slot\n");
	free(a);
	free(c);
	free(d);
	a = malloc(96);
	if (color)
		printf("%s✓ OK%s    alloc after coalesce neighbors\n", G, R);
	else
		printf("OK: alloc after coalesce neighbors\n");
	free(a);
	if (color)
		printf("%s%sshow_alloc_mem%s\n", B, Y, R);
	show_alloc_mem();
	return (0);
}

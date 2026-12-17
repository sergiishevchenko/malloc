#include "ft_malloc.h"

int	main(void)
{
	void	*a;
	void	*b;
	void	*c;
	void	*d;
	void	*e;

	a = malloc(1024);
	b = malloc(1024 * 32);
	c = malloc(1024 * 1024);
	d = malloc(1024 * 1024 * 16);
	e = malloc(1024 * 1024 * 128);
	(void)a;
	(void)b;
	(void)c;
	(void)d;
	(void)e;
	show_alloc_mem_ex();
	return (0);
}

#include "../includes/ft_malloc.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define NTHREADS	8
#define NALLOCS		500
#define R	"\033[0m"
#define G	"\033[1;32m"
#define RD	"\033[1;31m"
#define B	"\033[1m"
#define Y	"\033[1;33m"

static void	*worker(void *arg)
{
	void	*ptrs[NALLOCS];
	int		i;
	int		id;

	id = *(int *)arg;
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

int	main(void)
{
	pthread_t	th[NTHREADS];
	int			ids[NTHREADS];
	int			i;
	int			color;

	color = !(getenv("FT_MALLOC_NOCOLOR") && getenv("FT_MALLOC_NOCOLOR")[0] == '1');
	for (i = 0; i < NTHREADS; i++)
	{
		ids[i] = i;
		if (pthread_create(&th[i], NULL, worker, &ids[i]) != 0)
		{
			if (color)
				printf("%s✗ FAIL%s  pthread_create\n", RD, R);
			else
				printf("FAIL: pthread_create\n");
			return (1);
		}
	}
	for (i = 0; i < NTHREADS; i++)
		pthread_join(th[i], NULL);
	if (color)
		printf("%s✓ OK%s    thread stress completed (%s%d%s threads × %s%d%s allocs)\n",
			G, R, Y, NTHREADS, R, Y, NALLOCS, R);
	else
		printf("OK: thread stress completed (%d threads x %d allocs)\n",
			NTHREADS, NALLOCS);
	if (color)
		printf("%s%sshow_alloc_mem%s\n", B, Y, R);
	show_alloc_mem();
	return (0);
}

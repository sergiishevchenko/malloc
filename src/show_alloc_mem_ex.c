#include "ft_malloc.h"

static int	block_is_last(t_block *block)
{
	return (!block || !block->next);
}

static size_t	show_zone_ex(t_zone *zone, const char *label)
{
	t_block	*block;
	void	*start;
	void	*end;
	size_t	total;
	int		last;

	total = 0;
	print_zone_header(zone, label, 1);
	block = zone->blocks;
	while (block)
	{
		start = block_to_ptr(block);
		end = (char *)start + block->size;
		last = block_is_last(block);
		print_block_range(start, end, block->size, (int)block->free, last);
		if (!block->free)
		{
			hexdump_mem(start, block->size > 64 ? 64 : block->size,
				last ? "   " : "│  ");
			if (block->size > 64)
			{
				ft_putstyle(C_BGREEN);
				ft_putstr(last ? "   " : "│  ");
				ft_putstyle(C_DIM);
				ft_putstr("...\n");
				ft_putstyle(C_RESET);
			}
			total += block->size;
		}
		block = block->next;
	}
	ft_putstr("\n");
	return (total);
}

static size_t	show_list_ex(t_zone *list, const char *label)
{
	size_t	total;

	total = 0;
	while (list)
	{
		total += show_zone_ex(list, label);
		list = list->next;
	}
	return (total);
}

void	show_alloc_mem_ex(void)
{
	size_t	total;

	pthread_mutex_lock(&g_malloc_mutex);
	debug_init();
	total = 0;
	total += show_list_ex(g_heap.tiny, "TINY");
	total += show_list_ex(g_heap.small, "SMALL");
	total += show_list_ex(g_heap.large, "LARGE");
	ft_putstyle(C_DIM);
	ft_putstr("────────────────────────────────────\n");
	ft_putstyle(C_RESET);
	print_alloc_total(total);
	debug_print_history();
	pthread_mutex_unlock(&g_malloc_mutex);
}

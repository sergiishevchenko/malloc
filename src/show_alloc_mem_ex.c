#include "ft_malloc.h"

static size_t	show_zone_ex(t_zone *zone, const char *label)
{
	t_block	*block;
	void	*start;
	void	*end;
	size_t	total;

	total = 0;
	ft_putstyle(zone_color(label));
	ft_putstr(label);
	ft_putstyle(C_RESET);
	ft_putstr(" : ");
	ft_putstyle(C_DIM);
	ft_puthex((unsigned long)(uintptr_t)zone);
	ft_putstyle(C_RESET);
	ft_putstr(" (");
	ft_putstyle(C_YELLOW);
	ft_putulong((unsigned long)zone->size);
	ft_putstyle(C_RESET);
	ft_putstr(" bytes mapped)\n");
	block = zone->blocks;
	while (block)
	{
		start = block_to_ptr(block);
		end = (char *)start + block->size;
		ft_putstyle(C_CYAN);
		ft_puthex((unsigned long)(uintptr_t)start);
		ft_putstyle(C_RESET);
		ft_putstr(" - ");
		ft_putstyle(C_CYAN);
		ft_puthex((unsigned long)(uintptr_t)end);
		ft_putstyle(C_RESET);
		ft_putstr(" : ");
		ft_putstyle(C_GREEN);
		ft_putulong((unsigned long)block->size);
		ft_putstyle(C_RESET);
		ft_putstr(" bytes");
		if (block->free)
		{
			ft_putstyle(C_DIM);
			ft_putstr(" [");
			ft_putstyle(C_RED);
			ft_putstr("free");
			ft_putstyle(C_DIM);
			ft_putstr("]\n");
			ft_putstyle(C_RESET);
		}
		else
		{
			ft_putstyle(C_DIM);
			ft_putstr(" [");
			ft_putstyle(C_BGREEN);
			ft_putstr("used");
			ft_putstyle(C_DIM);
			ft_putstr("]\n");
			ft_putstyle(C_RESET);
			hexdump_mem(start, block->size > 64 ? 64 : block->size);
			if (block->size > 64)
			{
				ft_putstyle(C_DIM);
				ft_putstr("  ...\n");
				ft_putstyle(C_RESET);
			}
			total += block->size;
		}
		block = block->next;
	}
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
	ft_putstyle(C_BOLD);
	ft_putstr("Total : ");
	ft_putstyle(C_BGREEN);
	ft_putulong((unsigned long)total);
	ft_putstyle(C_RESET);
	ft_putstyle(C_BOLD);
	ft_putstr(" bytes\n");
	ft_putstyle(C_RESET);
	debug_print_history();
	pthread_mutex_unlock(&g_malloc_mutex);
}

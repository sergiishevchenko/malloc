#include "ft_malloc.h"

void	free_unlocked(void *ptr)
{
	t_block	*block;
	t_zone	*zone;

	debug_init();
	if (!ptr)
		return ;
	block = find_block(ptr);
	if (!block)
	{
		debug_abort("invalid free");
		return ;
	}
	if (block->free)
	{
		debug_abort("double free");
		return ;
	}
	debug_on_free(ptr, block->size);
	debug_scribble_free(ptr, block->size);
	block->free = 1;
	zone = find_zone_for_block(block);
	block = coalesce_block(block);
	if (zone)
		try_unmap_zone(zone);
}

void	free(void *ptr)
{
	pthread_mutex_lock(&g_malloc_mutex); // Lock the mutex to prevent multiple threads from freeing the same memory
	debug_verbose_free(ptr);
	free_unlocked(ptr);
	pthread_mutex_unlock(&g_malloc_mutex);
}

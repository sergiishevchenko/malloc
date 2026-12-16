#include "ft_malloc.h"

t_heap			g_heap = {0}; // {0} is a way to initialize the structure with all zeros
pthread_mutex_t	g_malloc_mutex = PTHREAD_MUTEX_INITIALIZER; // PTHREAD_MUTEX_INITIALIZER is a way to initialize the mutex with all zeros

static t_zone	**zone_list_for(t_zone_type type)
{
	if (type == ZONE_TINY)
		return (&g_heap.tiny); // return the address of the tiny zone
	if (type == ZONE_SMALL)
		return (&g_heap.small); // the address of the small zone
	return (&g_heap.large); // the address of the large zone
}

static void	*alloc_large(size_t size)
{
	t_zone	*zone;
	void	*ptr;

	zone = create_large_zone(size);
	if (!zone)
		return (NULL);
	push_zone(&g_heap.large, zone); // push the zone to the large zone
	ptr = block_to_ptr(zone->blocks); // get the pointer to the first block in the zone
	debug_scribble_alloc(ptr, size);
	debug_on_alloc(ptr, size);
	return (ptr);
}

static void	*alloc_in_zone(size_t size, t_zone_type type)
{
	t_zone	**list;
	t_zone	*zone;
	t_block	*block;
	void	*ptr;

	list = zone_list_for(type);
	size = align_size(size); // align the size to the next multiple of 8
	zone = *list;
	while (zone)
	{
		block = find_free_block(zone, size);
		if (block)
		{
			split_block(block, size);
			block->free = 0;
			ptr = block_to_ptr(block);
			debug_scribble_alloc(ptr, size);
			debug_on_alloc(ptr, size);
			return (ptr);
		}
		zone = zone->next;
	}
	zone = create_zone(type);
	if (!zone)
		return (NULL);
	push_zone(list, zone);
	block = find_free_block(zone, size);
	if (!block)
		return (NULL);
	split_block(block, size);
	block->free = 0;
	ptr = block_to_ptr(block);
	debug_scribble_alloc(ptr, size);
	debug_on_alloc(ptr, size);
	return (ptr);
}

void	*malloc_unlocked(size_t size)
{
	t_zone_type	type;
	size_t		ask;
	size_t		aligned;

	debug_init();
	ask = (size == 0) ? 1 : size; // if the size is 0, set it to 1
	aligned = align_size(ask);
	if (aligned == 0)
		return (NULL);
	type = zone_type_for_size(aligned); // get the type of the zone for the aligned size
	if (type == ZONE_LARGE)
		return (alloc_large(ask));
	return (alloc_in_zone(ask, type));
}

void	*malloc(size_t size)
{
	void	*ptr;

	pthread_mutex_lock(&g_malloc_mutex);
	ptr = malloc_unlocked(size);
	debug_verbose_alloc(ptr, size);
	pthread_mutex_unlock(&g_malloc_mutex);
	return (ptr);
}

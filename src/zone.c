#include "ft_malloc.h"

static t_block	*init_zone_block(t_zone *zone)
{
	t_block	*block;

	block = (t_block *)(zone + 1);
	block->size = zone->size - sizeof(t_zone) - sizeof(t_block);
	block->free = 1;
	block->next = NULL;
	block->prev = NULL;
	zone->blocks = block;
	return (block);
}

t_zone	*create_zone(t_zone_type type)
{
	t_zone	*zone;
	size_t	size;

	size = zone_size_for(type);
	/* mmap - map a memory area into the process's address space */
	/* NULL - map the memory area at the given address */
	/* size - the size of the memory area to map */
	/* PROT_READ | PROT_WRITE - can read and write the memory area */
	/* MAP_ANON | MAP_PRIVATE - anonymous mapping, changes are private */
	/* -1 - the file descriptor */
	/* 0 - the offset */
	zone = (t_zone *)mmap(NULL, size, PROT_READ | PROT_WRITE,
			MAP_ANON | MAP_PRIVATE, -1, 0);
	if (zone == MAP_FAILED) /* mmap failed */
		return (NULL);
	zone->size = size;
	zone->type = type;
	zone->next = NULL;
	init_zone_block(zone);
	return (zone);
}

t_zone	*create_large_zone(size_t size)
{
	t_zone	*zone;
	size_t	total;
	size_t	page;
	size_t	headers;

	page = get_page_size();
	size = align_size(size);
	if (size == 0)
		return (NULL);
	headers = sizeof(t_zone) + sizeof(t_block); // zone header and block header
	if (size > SIZE_MAX - headers - page)
		return (NULL);
	total = headers + size;
	total = ((total + page - 1) / page) * page;
	zone = (t_zone *)mmap(NULL, total, PROT_READ | PROT_WRITE,
			MAP_ANON | MAP_PRIVATE, -1, 0);
	if (zone == MAP_FAILED)
		return (NULL);
	zone->size = total;
	zone->type = ZONE_LARGE;
	zone->next = NULL;
	zone->blocks = (t_block *)(zone + 1);
	zone->blocks->size = size;
	zone->blocks->free = 0;
	zone->blocks->next = NULL;
	zone->blocks->prev = NULL;
	return (zone);
}

void	push_zone(t_zone **list, t_zone *zone)
{
	t_zone	*cur;
	t_zone	*prev;

	if (!list || !zone)
		return ;
	zone->next = NULL;
	if (!*list || (uintptr_t)zone < (uintptr_t)(*list)) // if list is empty or zone address is less than first zone address, add zone to the beginning of the list
	{
		zone->next = *list;
		*list = zone;
		return ;
	}
	prev = *list;
	cur = (*list)->next;
	while (cur && (uintptr_t)cur < (uintptr_t)zone)
	{
		prev = cur;
		cur = cur->next;
	}
	prev->next = zone;
	zone->next = cur;
}

void	remove_zone(t_zone **list, t_zone *zone)
{
	t_zone	*cur;
	t_zone	*prev;

	if (!list || !*list || !zone)
		return ;
	if (*list == zone)
	{
		*list = zone->next;
		return ;
	}
	prev = *list;
	cur = (*list)->next;
	while (cur)
	{
		if (cur == zone)
		{
			prev->next = cur->next;
			return ;
		}
		prev = cur;
		cur = cur->next;
	}
}

int	zone_is_empty(t_zone *zone)
{
	t_block	*block;

	if (!zone || !zone->blocks)
		return (1);
	block = zone->blocks;
	while (block)
	{
		if (!block->free)
			return (0);
		block = block->next;
	}
	return (1);
}

void	try_unmap_zone(t_zone *zone)
{
	t_zone	**list;

	if (!zone)
		return ;
	if (zone->type == ZONE_TINY)
		list = &g_heap.tiny;
	else if (zone->type == ZONE_SMALL)
		list = &g_heap.small;
	else
		list = &g_heap.large;
	if (!zone_is_empty(zone))
		return ;
	if (zone->type != ZONE_LARGE && *list == zone && zone->next == NULL)
		return ;
	remove_zone(list, zone); // remove the zone from the list
	munmap(zone, zone->size); // unmap the zone from the process's address space
}

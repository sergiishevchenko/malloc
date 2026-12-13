#include "ft_malloc.h"

void	*block_to_ptr(t_block *block)
{
	return ((void *)(block + 1)); // + 1 to skip the t_block header
}

t_block	*ptr_to_block(void *ptr)
{
	return (((t_block *)ptr) - 1); // - 1 to go back to the t_block header
}

t_block	*split_block(t_block *block, size_t size)
{
	t_block	*new_block;
	size_t	remaining; // the remaining size of the block

	if (!block)
		return (NULL);
	size = align_size(size);
	if (block->size < size + sizeof(t_block) + ALIGNMENT)
		return (block);
	remaining = block->size - size - sizeof(t_block);
	new_block = (t_block *)((char *)block_to_ptr(block) + size);
	new_block->size = remaining;
	new_block->free = 1;
	new_block->next = block->next;
	new_block->prev = block;
	if (block->next)
		block->next->prev = new_block;
	block->next = new_block;
	block->size = size;
	return (block);
}

t_block	*find_free_block(t_zone *zone, size_t size)
{
	t_block	*block;

	if (!zone)
		return (NULL);
	block = zone->blocks;
	while (block)
	{
		if (block->free && block->size >= size)
			return (block);
		block = block->next;
	}
	return (NULL);
}

t_block	*coalesce_block(t_block *block)
{
	if (!block)
		return (NULL);
	if (block->next && block->next->free)
	{
		block->size += sizeof(t_block) + block->next->size;
		block->next = block->next->next;
		if (block->next)
			block->next->prev = block;
	}
	if (block->prev && block->prev->free)
	{
		block->prev->size += sizeof(t_block) + block->size;
		block->prev->next = block->next;
		if (block->next)
			block->next->prev = block->prev;
		block = block->prev;
	}
	return (block);
}

int	block_in_zone(t_zone *zone, t_block *block)
{
	uintptr_t	start; // address of the start of the zone: 0x1040
	uintptr_t	end; // address of the end of the zone: 0x1040 + 4096 = 0x1040 + 0x1000 = 0x2040
	uintptr_t	addr; // address of the checked block: 0x1040

	if (!zone || !block)
		return (0);
	start = (uintptr_t)zone;
	end = start + zone->size;
	addr = (uintptr_t)block;
	return (addr >= start && addr < end);
	// true (1) if the address of the checked block is between the start and the end of the zone
	// false (0) if the address of the checked block is not between the start and the end of the zone
}

t_zone	*find_zone_for_block(t_block *block)
{
	t_zone	*zone;
	t_zone	**lists[3]; // the lists of zones (tiny, small, large)
	int		i;

	lists[0] = &g_heap.tiny;
	lists[1] = &g_heap.small;
	lists[2] = &g_heap.large;
	i = 0;
	while (i < 3)
	{
		zone = *lists[i];
		while (zone)
		{
			if (block_in_zone(zone, block))
				return (zone);
			zone = zone->next;
		}
		i++;
	}
	return (NULL);
}

/*
** Check that ptr is a real malloc pointer that belongs to this zone:
** the header is inside the zone, ptr is the start of this payload,
** and the block is present in the zone list.
*/
static t_block	*validate_in_zone(t_zone *zone, t_block *block, void *ptr)
{
	t_block	*cur; // the current block in the zone

	if (!block_in_zone(zone, block) || block_to_ptr(block) != ptr)
		return (NULL);
	cur = zone->blocks;
	while (cur)
	{
		if (cur == block)
			return (block);
		cur = cur->next;
	}
	return (NULL);
}

t_block	*find_block(void *ptr)
{
	t_block	*block;     // the block that contains the pointer (from the ptr)
	t_block	*found;     // the block that contains the pointer found in the zone
	t_zone	*zone;      // the zone that contains the block
	t_zone	**lists[3]; // the lists of zones (tiny, small, large)
	int		i;

	if (!ptr)
		return (NULL);
	block = ptr_to_block(ptr); // get the block that contains the pointer
	lists[0] = &g_heap.tiny;
	lists[1] = &g_heap.small;
	lists[2] = &g_heap.large;
	i = 0;
	while (i < 3) // 3 because there are 3 lists of zones
	{
		zone = *lists[i];
		while (zone)
		{
			found = validate_in_zone(zone, block, ptr);
			if (found)
				return (found);
			zone = zone->next;
		}
		i++;
	}
	return (NULL);
}

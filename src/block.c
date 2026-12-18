#include "ft_malloc.h"

void	*block_to_ptr(t_block *block)
{
	return ((void *)(block + 1));
}

t_block	*ptr_to_block(void *ptr)
{
	return (((t_block *)ptr) - 1);
}

t_block	*split_block(t_block *block, size_t size)
{
	t_block	*new_block;
	size_t	remaining;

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

static int	block_in_zone(t_zone *zone, t_block *block)
{
	uintptr_t	start;
	uintptr_t	end;
	uintptr_t	addr;

	if (!zone || !block)
		return (0);
	start = (uintptr_t)zone;
	end = start + zone->size;
	addr = (uintptr_t)block;
	return (addr >= start && addr < end);
}

static t_block	*validate_in_zone(t_zone *zone, t_block *block, void *ptr)
{
	t_block	*cur;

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

t_block	*find_block(void *ptr, t_zone **out_zone)
{
	t_block	*block;
	t_block	*found;
	t_zone	*zone;
	int		i;

	if (!ptr)
		return (NULL);
	if (out_zone)
		*out_zone = NULL;
	block = ptr_to_block(ptr);
	i = 0;
	while (i < 3)
	{
		zone = *zone_list_for((t_zone_type)i);
		while (zone)
		{
			found = validate_in_zone(zone, block, ptr);
			if (found)
			{
				if (out_zone)
					*out_zone = zone;
				return (found);
			}
			zone = zone->next;
		}
		i++;
	}
	return (NULL);
}

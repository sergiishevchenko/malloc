#include "ft_malloc.h"
#include "../libft/libft.h"

void	*realloc_unlocked(void *ptr, size_t size)
{
	t_block	*block;
	void	*new_ptr;
	size_t	aligned; // the aligned size of the new memory
	size_t	copy; // the size of the data to copy

	debug_init();
	if (!ptr)
		return (malloc_unlocked(size));
	if (size == 0)
	{
		free_unlocked(ptr);
		return (NULL);
	}
	block = find_block(ptr, NULL);
	if (!block)
	{
		debug_abort("invalid realloc");
		return (NULL);
	}
	aligned = align_size(size);
	if (aligned == 0)
		return (NULL);
	if (aligned <= block->size) // if the aligned size is less than the size of the block, split the block
	{
		split_block(block, aligned);
		return (ptr);
	}
	if (block->next && block->next->free 
		&& block->size + sizeof(t_block) + block->next->size >= aligned)
	{
		block->size += sizeof(t_block) + block->next->size;
		block->next = block->next->next;
		if (block->next)
			block->next->prev = block;
		split_block(block, aligned);
		return (ptr);
	}
	new_ptr = malloc_unlocked(size);
	if (!new_ptr)
		return (NULL);
	copy = block->size < size ? block->size : size;
	ft_memcpy(new_ptr, ptr, copy);
	free_unlocked(ptr);
	return (new_ptr);
}

void	*realloc(void *ptr, size_t size)
{
	void	*new_ptr;

	pthread_mutex_lock(&g_malloc_mutex);
	new_ptr = realloc_unlocked(ptr, size);
	debug_verbose_realloc(ptr, new_ptr, size);
	pthread_mutex_unlock(&g_malloc_mutex);
	return (new_ptr);
}

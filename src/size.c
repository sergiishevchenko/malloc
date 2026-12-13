#include "ft_malloc.h"

size_t	align_size(size_t size)
{
	if (size == 0)
		return (ALIGNMENT);
	if (size > SIZE_MAX - (ALIGNMENT - 1)) // if the size is greater than the maximum size of the address space
		return (0);
	return ((size + (ALIGNMENT - 1)) & ~(size_t)(ALIGNMENT - 1)); // 20 + 15 = 35 (00100011) & ~15 (11110000) = 32 (00100000)
}

size_t	get_page_size(void)
{
	long	page;

#ifdef __APPLE__
	page = getpagesize(); // by default, page size is 4096
#else
	page = sysconf(_SC_PAGESIZE);
#endif
	if (page <= 0)
		return (4096); // default page size
	return ((size_t)page);
}

t_zone_type	zone_type_for_size(size_t size)
{
	if (size <= TINY_MAX)
		return (ZONE_TINY);
	if (size <= SMALL_MAX)
		return (ZONE_SMALL);
	return (ZONE_LARGE);
}

size_t	zone_size_for(t_zone_type type)
{
	size_t	page;
	size_t	slot; // size of the block
	size_t	needed;
	size_t	max_payload;

	page = get_page_size();
	if (type == ZONE_TINY)
		max_payload = TINY_MAX;
	else
		max_payload = SMALL_MAX;
	slot = sizeof(t_block) + max_payload;
	needed = sizeof(t_zone) + (MIN_ALLOCATIONS * slot);
	return (((needed + page - 1) / page) * page); // example: 1024 + 4096 - 1 = 5120 / 4096 = 1 * 4096 = 4096
}

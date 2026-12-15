#include "ft_malloc.h"
#include "../libft/libft.h"

void	debug_init(void)
{
	const char	*val;

	if (g_heap.debug.initialized)
		return ;
	g_heap.debug.initialized = 1;
	val = getenv("FT_MALLOC_SCRIBBLE");
	g_heap.debug.scribble = (val && val[0] == '1');
	val = getenv("FT_MALLOC_ABORT");
	g_heap.debug.abort_on_error = (val && val[0] == '1');
	val = getenv("FT_MALLOC_VERBOSE");
	g_heap.debug.verbose = (val && val[0] == '1');
	val = getenv("FT_MALLOC_STACK");
	g_heap.debug.stack = (val && val[0] == '1');
	ft_bzero(g_heap.debug.history, sizeof(g_heap.debug.history));
	g_heap.debug.history_index = 0;
}

void	debug_abort(const char *msg)
{
	if (!g_heap.debug.abort_on_error)
		return ;
	ft_putstyle_fd(C_BRED, 2);
	ft_putstr_fd((char *)"ft_malloc: ", 2);
	ft_putstr_fd((char *)msg, 2);
	ft_putstyle_fd(C_RESET, 2);
	ft_putstr_fd((char *)"\n", 2);
	abort();
}

void	debug_scribble_alloc(void *ptr, size_t size)
{
	if (g_heap.debug.scribble && ptr && size)
		ft_memset(ptr, 0xAA, size); // 0xAA - scribble value | 0xAA = 10101010
}

void	debug_scribble_free(void *ptr, size_t size)
{
	if (g_heap.debug.scribble && ptr && size)
		ft_memset(ptr, 0x55, size); // 0x55 - scribble value | 0x55 = 01010101
}

void	debug_verbose_alloc(void *ptr, size_t size)
{
	if (!g_heap.debug.verbose)
		return ;
	ft_putstyle_fd(C_BGREEN, 2);
	ft_putstr_fd((char *)"● malloc", 2);
	ft_putstyle_fd(C_RESET, 2);
	ft_putstr_fd((char *)"(", 2);
	ft_putstyle_fd(C_YELLOW, 2);
	ft_putulong_fd((unsigned long)size, 2);
	ft_putstyle_fd(C_RESET, 2);
	ft_putstr_fd((char *)") = ", 2);
	ft_putstyle_fd(C_CYAN, 2);
	ft_puthex_fd((unsigned long)(uintptr_t)ptr, 2);
	ft_putstyle_fd(C_RESET, 2);
	ft_putstr_fd((char *)"\n", 2);
}

void	debug_verbose_free(void *ptr)
{
	if (!g_heap.debug.verbose)
		return ;
	ft_putstyle_fd(C_BRED, 2);
	ft_putstr_fd((char *)"● free", 2);
	ft_putstyle_fd(C_RESET, 2);
	ft_putstr_fd((char *)"(", 2);
	ft_putstyle_fd(C_CYAN, 2);
	ft_puthex_fd((unsigned long)(uintptr_t)ptr, 2);
	ft_putstyle_fd(C_RESET, 2);
	ft_putstr_fd((char *)")\n", 2);
}

void	debug_verbose_realloc(void *old_ptr, void *new_ptr, size_t size)
{
	if (!g_heap.debug.verbose)
		return ;
	ft_putstyle_fd(C_BYELLOW, 2);
	ft_putstr_fd((char *)"● realloc", 2);
	ft_putstyle_fd(C_RESET, 2);
	ft_putstr_fd((char *)"(", 2);
	ft_putstyle_fd(C_CYAN, 2);
	ft_puthex_fd((unsigned long)(uintptr_t)old_ptr, 2);
	ft_putstyle_fd(C_RESET, 2);
	ft_putstr_fd((char *)", ", 2);
	ft_putstyle_fd(C_YELLOW, 2);
	ft_putulong_fd((unsigned long)size, 2);
	ft_putstyle_fd(C_RESET, 2);
	ft_putstr_fd((char *)") = ", 2);
	ft_putstyle_fd(C_CYAN, 2);
	ft_puthex_fd((unsigned long)(uintptr_t)new_ptr, 2);
	ft_putstyle_fd(C_RESET, 2);
	ft_putstr_fd((char *)"\n", 2);
}

void	debug_on_alloc(void *ptr, size_t size)
{
	t_alloc_record	*rec;

	if (!g_heap.debug.stack || !ptr)
		return ;
	rec = &g_heap.debug.history[g_heap.debug.history_index % HISTORY_SIZE]; // get the current allocation record
	rec->ptr = ptr;
	rec->size = size;
	rec->used = 1;
	rec->stack[0] = __builtin_return_address(0); // GCC/Clang builtin: return address of this call (level 0 = direct caller)
	rec->stack_depth = 1;
	g_heap.debug.history_index++;
}

void	debug_on_free(void *ptr, size_t size)
{
	size_t	i;

	(void)size;
	if (!g_heap.debug.stack || !ptr) // if stack trace is not enabled or pointer is NULL, return
		return ;
	i = 0;
	while (i < HISTORY_SIZE)
	{
		if (g_heap.debug.history[i].used
			&& g_heap.debug.history[i].ptr == ptr)
		{
			g_heap.debug.history[i].used = 0;
			return ;
		}
		i++;
	}
}

void	debug_print_history(void)
{
	size_t	i;
	size_t	count; // count of allocation records
	size_t	idx;

	if (!g_heap.debug.stack)
		return ;
	ft_putstyle(C_BOLD);
	ft_putstr("Alloc history");
	ft_putstyle(C_RESET);
	ft_putstyle(C_DIM);
	ft_putstr(" (most recent last):\n");
	ft_putstyle(C_RESET);
	count = g_heap.debug.history_index;
	if (count > HISTORY_SIZE)
		count = HISTORY_SIZE;
	i = 0;
	while (i < count)
	{
		if (g_heap.debug.history_index > HISTORY_SIZE)
			idx = (g_heap.debug.history_index - count + i) % HISTORY_SIZE;
		else
			idx = i;
		if (g_heap.debug.history[idx].used)
		{
			ft_putstr("  ");
			ft_putstyle(C_CYAN);
			ft_puthex((unsigned long)(uintptr_t)g_heap.debug.history[idx].ptr); // print the pointer
			ft_putstyle(C_RESET);
			ft_putstr(" : ");
			ft_putstyle(C_GREEN);
			ft_putulong((unsigned long)g_heap.debug.history[idx].size);
			ft_putstyle(C_RESET);
			ft_putstr(" bytes");
			if (g_heap.debug.history[idx].stack_depth > 0)
			{
				ft_putstyle(C_DIM);
				ft_putstr("  ret=");
				ft_puthex((unsigned long)(uintptr_t)g_heap.debug.history[idx].stack[0]); // print the return address
				ft_putstyle(C_RESET);
			}
			ft_putstr("\n");
		}
		i++;
	}
}

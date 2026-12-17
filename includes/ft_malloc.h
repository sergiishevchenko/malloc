#ifndef FT_MALLOC_H
# define FT_MALLOC_H

# ifndef _GNU_SOURCE // to use mmap
#  define _GNU_SOURCE
# endif

# include <stddef.h>
# include <stdint.h>
# include <limits.h>
# include <sys/mman.h>
# include <sys/resource.h>
# include <unistd.h>
# include <pthread.h>
# include <stdlib.h>

# ifndef MAP_ANON // to use MAP_ANONYMOUS on MacOS
#  define MAP_ANON MAP_ANONYMOUS
# endif

# define ALIGNMENT		    16   // 16 bytes alignment
# define TINY_MAX		    128  // 128 bytes max for tiny zones
# define SMALL_MAX		    1024 // 1024 bytes max for small zones
# define MIN_ALLOCATIONS	100  // minimum number of allocations to trigger a coalesce
# define HISTORY_SIZE		64   // size of the history array
# define STACK_DEPTH		8    // depth of the stack trace

# define C_RESET		"\033[0m"
# define C_BOLD			"\033[1m"
# define C_DIM			"\033[2m"
# define C_RED			"\033[31m"
# define C_GREEN		"\033[32m"
# define C_YELLOW		"\033[33m"
# define C_BLUE			"\033[34m"
# define C_MAGENTA		"\033[35m"
# define C_CYAN			"\033[36m"
# define C_WHITE		"\033[37m"
# define C_BGREEN		"\033[1;32m"
# define C_BRED			"\033[1;31m"
# define C_BCYAN		"\033[1;36m"
# define C_BYELLOW		"\033[1;33m"
# define C_BMAGENTA		"\033[1;35m"
# define C_BBLUE		"\033[1;34m"
# define C_BWHITE		"\033[1;37m"
# define C_BG_GREEN		"\033[42;30m"
# define C_BG_RED		"\033[41;37m"

typedef enum e_zone_type
{
	ZONE_TINY = 0,  // 0-128 bytes
	ZONE_SMALL = 1, // 129-1024 bytes
	ZONE_LARGE = 2  // > 1024 bytes
}	t_zone_type;

typedef struct s_block
{
	size_t			size;
	size_t			free;
	struct s_block	*next;
	struct s_block	*prev;
}	t_block;

typedef struct s_zone
{
	size_t			size;
	t_zone_type		type;
	t_block			*blocks;
	struct s_zone	*next;
}	t_zone;

typedef struct s_alloc_record
{
	void	*ptr;                          // pointer to the allocated memory
	size_t	size;                          // size of the allocated memory
	void	*stack[STACK_DEPTH];
	int		stack_depth;        	       // depth of the stack trace
	int		used;
}	t_alloc_record;

typedef struct s_debug
{
	int				scribble;              // whether to scribble the allocated memory
	int				abort_on_error;        // whether to abort on error
	int				verbose;               // whether to print verbose information
	int				stack;                 // whether to print stack trace
	int				initialized;           // whether the debug system is initialized
	t_alloc_record	history[HISTORY_SIZE]; // history of allocations
	size_t			history_index;         // index of the current allocation in the history
}	t_debug;

typedef struct s_heap
{
	t_zone	*tiny;
	t_zone	*small;
	t_zone	*large;
	t_debug	debug;
}	t_heap;

extern t_heap			g_heap;
extern pthread_mutex_t	g_malloc_mutex;

void	*malloc(size_t size);
void	free(void *ptr);
void	*realloc(void *ptr, size_t size);
void	show_alloc_mem(void);
void	show_alloc_mem_ex(void);

size_t	align_size(size_t size);
size_t	get_page_size(void);
size_t	zone_size_for(t_zone_type type);
t_zone_type	zone_type_for_size(size_t size);

void	*block_to_ptr(t_block *block);
t_block	*ptr_to_block(void *ptr);
t_block	*split_block(t_block *block, size_t size);
t_block	*find_free_block(t_zone *zone, size_t size);
t_block	*coalesce_block(t_block *block);
t_block	*find_block(void *ptr, t_zone **out_zone);

t_zone	**zone_list_for(t_zone_type type);
t_zone	*create_zone(t_zone_type type);
t_zone	*create_large_zone(size_t size);
void	push_zone(t_zone **list, t_zone *zone);
void	remove_zone(t_zone **list, t_zone *zone);
int		zone_is_empty(t_zone *zone);
void	try_unmap_zone(t_zone *zone);

void	*malloc_unlocked(size_t size);
void	free_unlocked(void *ptr);
void	*realloc_unlocked(void *ptr, size_t size);

void	ft_puthex(unsigned long n);
void	ft_puthex_fd(unsigned long n, int fd);
void	ft_putulong(unsigned long n);
void	ft_putulong_fd(unsigned long n, int fd);
void	ft_putstr(const char *s);
void	hexdump_mem(const void *addr, size_t len, const char *prefix);
int		ft_color_enabled(int fd);
void	ft_putstyle_fd(const char *style, int fd);
void	ft_putstyle(const char *style);
const char	*zone_color(const char *label);
void	print_zone_header(t_zone *zone, const char *label, int show_size);
void	print_block_range(void *start, void *end, size_t size, int free_flag,
			int tree_last);
void	print_alloc_total(size_t total);

void	debug_init(void);
void	debug_on_alloc(void *ptr, size_t size);
void	debug_on_free(void *ptr);
void	debug_scribble_alloc(void *ptr, size_t size);
void	debug_scribble_free(void *ptr, size_t size);
void	debug_abort(const char *msg);
void	debug_verbose_alloc(void *ptr, size_t size);
void	debug_verbose_free(void *ptr);
void	debug_verbose_realloc(void *old_ptr, void *new_ptr, size_t size);
void	debug_print_history(void);

#endif

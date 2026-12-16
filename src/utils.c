#include "ft_malloc.h"
#include "../libft/libft.h"

static char	hex_digit(unsigned char n)
{
	return ("0123456789abcdef"[n]);
}

int	ft_color_enabled(int fd)
{
	const char	*env;

	env = getenv("FT_MALLOC_NOCOLOR"); // if FT_MALLOC_NOCOLOR is set (in the terminal) to 1, color is disabled
	if (env && env[0] == '1')
		return (0);
	env = getenv("FT_MALLOC_COLOR"); // if FT_MALLOC_COLOR is set to 1, color is enabled
	if (env && env[0] == '1')
		return (1);
	return (isatty(fd)); // if the file descriptor is a terminal, color is enabled
}

void	ft_putstyle_fd(const char *style, int fd)
{
	if (!style || !ft_color_enabled(fd))
		return ;
	ft_putstr_fd((char *)C_RESET, fd);
	ft_putstr_fd((char *)style, fd);
}

void	ft_putstyle(const char *style)
{
	ft_putstyle_fd(style, 1);
}

const char	*zone_color(const char *label)
{
	if (!label)
		return (C_WHITE);
	if (label[0] == 'T') // if the label starts with 'T', return the cyan color
		return (C_BCYAN);
	if (label[0] == 'S') // if the label starts with 'S', return the yellow color
		return (C_BYELLOW);
	return (C_BMAGENTA); // if the label starts with anything else, return the magenta color
}

void	ft_putstr(const char *s)
{
	if (s)
		ft_putstr_fd((char *)s, 1);
}

void	ft_puthex_fd(unsigned long n, int fd)
{
	char	buf[2 * sizeof(unsigned long)]; // buffer to store the hexadecimal representation of the number
	int		i;

	ft_putstr_fd((char *)"0x", fd); // print '0x' to the file descriptor
	if (n == 0)
	{
		ft_putchar_fd('0', fd);
		return ;
	}
	i = 0;
	while (n)
	{
		buf[i++] = "0123456789ABCDEF"[n % 16];
		n /= 16;
	}
	while (--i >= 0)
		ft_putchar_fd(buf[i], fd);
}

void	ft_puthex(unsigned long n)
{
	ft_puthex_fd(n, 1);
}

void	ft_putulong_fd(unsigned long n, int fd)
{
	if (n >= 10)
		ft_putulong_fd(n / 10, fd); // if the number is greater than 10, print the number divided by 10
	ft_putchar_fd((char)('0' + (n % 10)), fd); // print the last digit of the number to the file descriptor
}

void	ft_putulong(unsigned long n)
{
	ft_putulong_fd(n, 1);
}

void	hexdump_mem(const void *addr, size_t len, const char *prefix)
{
	const unsigned char	*p; // pointer to the memory address to dump
	size_t				i;	// index of the current byte
	size_t				j;	// index of the current column

	p = (const unsigned char *)addr;
	i = 0;
	while (i < len)
	{
		if (prefix)
		{
			ft_putstyle(C_BGREEN);
			ft_putstr(prefix);
			ft_putstyle(C_RESET);
		}
		ft_putstyle(C_DIM);
		ft_puthex((unsigned long)(uintptr_t)(p + i)); // print the hexadecimal representation of the current byte
		ft_putstyle(C_RESET);
		ft_putstr("  ");
		j = 0;
		while (j < 16)
		{
			if (i + j < len)
			{
				ft_putstyle(C_CYAN);
				ft_putchar_fd(hex_digit(p[i + j] / 16), 1);
				ft_putchar_fd(hex_digit(p[i + j] % 16), 1);
				ft_putstyle(C_RESET);
			}
			else
				ft_putstr("  ");
			ft_putchar_fd(' ', 1);
			if (j == 7)
				ft_putchar_fd(' ', 1);
			j++;
		}
		ft_putstr(" ");
		ft_putstyle(C_DIM);
		ft_putstr("|");
		ft_putstyle(C_RESET);
		j = 0;
		while (j < 16 && i + j < len)
		{
			if (p[i + j] >= 32 && p[i + j] <= 126)
			{
				ft_putstyle(C_GREEN);
				ft_putchar_fd((char)p[i + j], 1);
				ft_putstyle(C_RESET);
			}
			else
			{
				ft_putstyle(C_DIM);
				ft_putchar_fd('.', 1);
				ft_putstyle(C_RESET);
			}
			j++;
		}
		ft_putstyle(C_DIM);
		ft_putstr("|\n");
		ft_putstyle(C_RESET);
		i += 16;
	}
}

void	print_zone_header(t_zone *zone, const char *label, int show_size)
{
	const char	*color;

	color = zone_color(label);
	if (show_size)
	{
		ft_putstyle(color);
		ft_putstr("╭─ ");
		ft_putstr(label);
		ft_putstr(" ────────────────────────────────");
		ft_putstyle(C_RESET);
		ft_putstr("\n");
		ft_putstyle(color);
		ft_putstr("│  zone ");
		ft_putstyle(C_BWHITE);
		ft_puthex((unsigned long)(uintptr_t)zone);
		ft_putstyle(color);
		ft_putstr("  ·  ");
		ft_putstyle(C_BYELLOW);
		ft_putulong((unsigned long)zone->size);
		ft_putstyle(color);
		ft_putstr(" bytes mapped");
		ft_putstyle(C_RESET);
		ft_putstr("\n");
		return ;
	}
	ft_putstyle(color);
	ft_putstr(label);
	ft_putstyle(C_RESET);
	ft_putstr(" : ");
	ft_putstyle(C_BWHITE);
	ft_puthex((unsigned long)(uintptr_t)zone);
	ft_putstyle(C_RESET);
	ft_putstr("\n");
}

void	print_block_range(void *start, void *end, size_t size, int free_flag,
		int tree_last)
{
	const char	*addr_color;
	const char	*size_color;

	if (free_flag > 0)
	{
		addr_color = C_DIM;
		size_color = C_RED;
	}
	else
	{
		addr_color = C_BCYAN;
		size_color = C_BGREEN;
	}
	if (tree_last >= 0)
	{
		ft_putstyle(free_flag > 0 ? C_BRED : C_BGREEN);
		ft_putstr(tree_last ? "╰─ " : "├─ ");
		ft_putstyle(C_RESET);
	}
	ft_putstyle(addr_color);
	ft_puthex((unsigned long)(uintptr_t)start);
	ft_putstyle(C_DIM);
	ft_putstr(" → ");
	ft_putstyle(addr_color);
	ft_puthex((unsigned long)(uintptr_t)end);
	ft_putstyle(C_DIM);
	ft_putstr("  ·  ");
	ft_putstyle(size_color);
	ft_putulong((unsigned long)size);
	ft_putstyle(C_RESET);
	ft_putstr(" bytes");
	if (free_flag >= 0)
	{
		ft_putstr("  ");
		if (free_flag)
		{
			ft_putstyle(C_BG_RED);
			ft_putstr(" FREE ");
			ft_putstyle(C_RESET);
		}
		else
		{
			ft_putstyle(C_BG_GREEN);
			ft_putstr(" USED ");
			ft_putstyle(C_RESET);
		}
	}
	ft_putstr("\n");
}

void	print_alloc_total(size_t total)
{
	ft_putstyle(C_BWHITE);
	ft_putstr("Total : ");
	ft_putstyle(C_BGREEN);
	ft_putulong((unsigned long)total);
	ft_putstyle(C_BWHITE);
	ft_putstr(" bytes\n");
	ft_putstyle(C_RESET);
}

ifeq ($(HOSTTYPE),)
HOSTTYPE := $(shell uname -m)_$(shell uname -s)
endif

NAME		= libft_malloc_$(HOSTTYPE).so
LINK_NAME	= libft_malloc.so
CC			= cc
CFLAGS		= -Wall -Wextra -Werror -fPIC -Iincludes -Ilibft
LDFLAGS		= -shared
LIBS		= -pthread

SRCS		= src/malloc.c \
			  src/free.c \
			  src/realloc.c \
			  src/show_alloc_mem.c \
			  src/show_alloc_mem_ex.c \
			  src/zone.c \
			  src/block.c \
			  src/size.c \
			  src/debug.c \
			  src/utils.c

OBJS		= $(SRCS:.c=.o)

LIBFT_DIR	= libft
LIBFT		= $(LIBFT_DIR)/libft.a

TEST_BINS	= tests/test_basic \
			  tests/test_threads \
			  tests/test_coalesce \
			  tests/test_audit \
			  tests/test_bonuses \
			  tests/test_coverage \
			  tests/test0 \
			  tests/test1 \
			  tests/test2 \
			  tests/test3 \
			  tests/test4 \
			  tests/test5 \
			  tests/test6

GREEN		= \033[1;32m
CYAN		= \033[1;36m
YELLOW		= \033[1;33m
RESET		= \033[0m

.PHONY: all clean fclean re test

all: $(NAME) $(LINK_NAME)
	@printf "$(GREEN)✓$(RESET) $(CYAN)$(NAME)$(RESET) ready\n"

test: all
	@./tests/run.sh

$(LIBFT):
	@$(MAKE) -s -C $(LIBFT_DIR) CC_FLAGS="-Wall -Wextra -Werror -fPIC"
	@printf "$(GREEN)✓$(RESET) $(YELLOW)libft.a$(RESET)\n"

$(NAME): $(OBJS) $(LIBFT)
	@$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LIBFT) $(LIBS)
	@printf "$(GREEN)✓$(RESET) linked $(CYAN)$@$(RESET)\n"

$(LINK_NAME): $(NAME)
	@ln -sf $(NAME) $(LINK_NAME)

%.o: %.c includes/ft_malloc.h
	@$(CC) $(CFLAGS) -c $< -o $@
	@printf "$(GREEN)✓$(RESET) $<\n"

clean:
	@$(MAKE) -s -C $(LIBFT_DIR) clean
	@rm -f $(OBJS)
	@printf "$(YELLOW)cleaned objects$(RESET)\n"

fclean: clean
	@$(MAKE) -s -C $(LIBFT_DIR) fclean
	@rm -f $(NAME) $(LINK_NAME) $(TEST_BINS)
	@printf "$(YELLOW)cleaned binaries$(RESET)\n"

re: fclean all

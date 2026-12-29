#!/bin/sh
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

if [ "${FT_MALLOC_NOCOLOR}" = "1" ]; then
	R='' B='' G='' C='' Y='' RD=''
else
	R="$(printf '\033[0m')"
	B="$(printf '\033[1m')"
	G="$(printf '\033[1;32m')"
	C="$(printf '\033[1;36m')"
	Y="$(printf '\033[1;33m')"
	RD="$(printf '\033[1;31m')"
fi

banner() {
	printf "\n${B}${C}━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━${R}\n"
	printf "${B}${C}  %s${R}\n" "$1"
	printf "${B}${C}━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━${R}\n"
}

ok() {
	printf "${G}✓${R} %s\n" "$1"
}

fail() {
	printf "${B}${RD}✗${R} %s\n" "$1"
}

run_preload() {
	./run_linux.sh "$@"
}

page_metric() {
	/usr/bin/time -v "$@" 2>&1 | awk -F: '/Minor.*page faults/ {gsub(/ /,"",$2); print $2; exit}'
}

page_metric_preload() {
	./run_linux.sh /usr/bin/time -v "$@" 2>&1 | awk -F: '/Minor.*page faults/ {gsub(/ /,"",$2); print $2; exit}'
}

score_overhead() {
	extra="$1"
	if [ -z "$extra" ]; then
		fail "could not compute malloc overhead"
		return
	fi
	printf "  extra pages vs system malloc: ${Y}%s${R} → score " "$extra"
	if [ "$extra" -lt 0 ]; then
		printf "${B}${RD}0${R} (allocated memory is insufficient)\n"
	elif [ "$extra" -ge 181 ]; then
		printf "${Y}1${R} (overhead way too big)\n"
	elif [ "$extra" -ge 91 ]; then
		printf "${Y}2${R} (overhead too big)\n"
	elif [ "$extra" -ge 51 ]; then
		printf "${Y}3${R} (overhead very big)\n"
	elif [ "$extra" -ge 21 ]; then
		printf "${Y}4${R} (overhead big)\n"
	else
		printf "${G}5${R} (overhead fine)\n"
	fi
}

make

LIB="$ROOT/libft_malloc.so"
if [ ! -e "$LIB" ]; then
	printf "${B}${RD}✗ missing %s${R}\n" "$LIB" >&2
	exit 1
fi

chmod +x ./run_linux.sh

TEST_CFLAGS="-Wall -Wextra -Werror -Wno-use-after-free -Wno-free-nonheap-object -Wno-alloc-size-larger-than -Iincludes"

cc $TEST_CFLAGS -o tests/test_audit tests/test_audit.c \
	"$LIB" -pthread "-Wl,-rpath,$ROOT"
cc $TEST_CFLAGS -o tests/test_bonuses tests/test_bonuses.c \
	"$LIB" -pthread "-Wl,-rpath,$ROOT"
cc $TEST_CFLAGS -o tests/test_coverage tests/test_coverage.c \
	"$LIB" -pthread "-Wl,-rpath,$ROOT"

cc -o tests/test0 tests/test0.c
cc -o tests/test1 tests/test1.c
cc -o tests/test2 tests/test2.c
cc -o tests/test3 tests/test3.c -L. -lft_malloc "-Wl,-rpath,$ROOT"
cc -o tests/test4 tests/test4.c -L. -lft_malloc "-Wl,-rpath,$ROOT"
cc -o tests/test5 tests/test5.c -L. -lft_malloc "-Wl,-rpath,$ROOT"

banner "test_audit (mandatory)"
./tests/test_audit

banner "test_bonuses"
./tests/test_bonuses

banner "test_coverage (edge cases)"
./tests/test_coverage

banner "HOSTTYPE / nm"
if [ -L libft_malloc.so ]; then
	ok "libft_malloc.so is a symlink"
else
	fail "libft_malloc.so is not a symlink"
fi
if nm -g libft_malloc.so | grep -q " T malloc" \
	&& nm -g libft_malloc.so | grep -q " T free" \
	&& nm -g libft_malloc.so | grep -q " T realloc" \
	&& nm -g libft_malloc.so | grep -q " T show_alloc_mem"; then
	ok "malloc/free/realloc/show_alloc_mem exported"
else
	fail "required symbols are not exported"
fi

banner "preload"
if FT_MALLOC_VERBOSE=1 run_preload ./tests/test1 2>&1 | grep -q "malloc(1024)"; then
	ok "preload redirects malloc to ft_malloc"
else
	fail "preload did not redirect malloc"
fi

banner "evaluation test0–test5"
sys0="$(page_metric ./tests/test0 || true)"
sys1="$(page_metric ./tests/test1 || true)"
our0="$(page_metric_preload ./tests/test0 || true)"
our1="$(page_metric_preload ./tests/test1 || true)"
our2="$(page_metric_preload ./tests/test2 || true)"
printf "  ${C}system${R} test0/test1 pages: ${Y}%s${R} / ${Y}%s${R}\n" "${sys0:-?}" "${sys1:-?}"
printf "  ${C}ft_malloc${R} test0/test1/test2 pages: ${Y}%s${R} / ${Y}%s${R} / ${Y}%s${R}\n" \
	"${our0:-?}" "${our1:-?}" "${our2:-?}"
if [ -n "$sys0" ] && [ -n "$sys1" ] && [ -n "$our0" ] && [ -n "$our1" ]; then
	sys_used=$((sys1 - sys0))
	our_used=$((our1 - our0))
	extra=$((our_used - sys_used))
	printf "  system malloc used pages: ${Y}%s${R}\n" "$sys_used"
	printf "  ft_malloc used pages: ${Y}%s${R}\n" "$our_used"
	score_overhead "$extra"
else
	fail "could not read page metrics"
fi

if run_preload ./tests/test1 >/dev/null; then
	ok "test1 malloc 1024 x 1024"
else
	fail "test1 malloc"
fi

if [ -n "$our1" ] && [ -n "$our2" ] && [ "$our2" -lt "$our1" ]; then
	ok "test2 free works (pages $our2 < test1 $our1)"
else
	fail "test2 free check (test2=${our2:-?} test1=${our1:-?})"
fi
if [ -n "$our0" ] && [ -n "$our2" ] && [ $((our2 - our0)) -le 10 ]; then
	ok "test2 free quality (≤ test0 + 10 pages)"
else
	fail "test2 free quality (delta test2-test0=$(( ${our2:-0} - ${our0:-0} )), limit 10)"
fi

out3="$(run_preload ./tests/test3)"
if [ "$out3" = "$(printf 'Hello world!\nHello world!')" ]; then
	ok "test3 realloc prints Hello world twice"
else
	fail "test3 realloc output"
fi

out4="$(run_preload ./tests/test4)"
if printf "%s\n" "$out4" | grep -q "TINY :" \
	&& printf "%s\n" "$out4" | grep -q "SMALL :" \
	&& printf "%s\n" "$out4" | grep -q "LARGE :" \
	&& printf "%s\n" "$out4" | grep -q "Total :"; then
	ok "test4 show_alloc_mem format"
	printf "%s\n" "$out4"
else
	fail "test4 show_alloc_mem output"
	printf "%s\n" "$out4"
fi

if run_preload ./tests/test5 >/dev/null; then
	ok "test5 alignment"
else
	fail "test5 alignment"
fi

printf "\n${B}${G}✓ All test runners finished.${R}\n"

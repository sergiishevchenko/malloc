#!/bin/sh
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

if [ "${FT_MALLOC_NOCOLOR}" = "1" ]; then
	R='' B='' G='' C='' Y='' M='' D='' RD=''
else
	R="$(printf '\033[0m')"
	B="$(printf '\033[1m')"
	G="$(printf '\033[1;32m')"
	C="$(printf '\033[1;36m')"
	Y="$(printf '\033[1;33m')"
	M="$(printf '\033[1;35m')"
	D="$(printf '\033[2m')"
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
	if [ "$(uname -s)" = "Darwin" ]; then
		DYLD_LIBRARY_PATH="$ROOT" \
		DYLD_INSERT_LIBRARIES="$ROOT/libft_malloc.so" \
		DYLD_FORCE_FLAT_NAMESPACE=1 \
		"$@"
	else
		LD_PRELOAD="$ROOT/libft_malloc.so" \
		"$@"
	fi
}

page_reclaims() {
	if [ "$(uname -s)" = "Darwin" ]; then
		/usr/bin/time -l "$@" 2>&1 | awk '/page reclaims/ {print $1; exit}'
	else
		/usr/bin/time -v "$@" 2>&1 | awk -F: '/Minor.*page faults/ {gsub(/ /,"",$2); print $2; exit}'
	fi
}

score_malloc_pages() {
	pages="$1"
	if [ -z "$pages" ]; then
		fail "could not read page reclaims"
		return
	fi
	printf "  page reclaims: ${Y}%s${R} → score " "$pages"
	if [ "$pages" -lt 255 ]; then
		printf "${B}${RD}0${R} (insufficient memory)\n"
	elif [ "$pages" -ge 1023 ]; then
		printf "${Y}1${R} (~1 page per alloc)\n"
	elif [ "$pages" -ge 513 ]; then
		printf "${Y}2${R} (overhead too high)\n"
	elif [ "$pages" -ge 313 ]; then
		printf "${Y}3${R} (overhead very high)\n"
	elif [ "$pages" -ge 273 ]; then
		printf "${Y}4${R} (overhead high)\n"
	else
		printf "${G}5${R} (reasonable overhead)\n"
	fi
}

make

LIB="$ROOT/libft_malloc.so"
if [ ! -e "$LIB" ]; then
	printf "${B}${RD}✗ missing %s${R}\n" "$LIB" >&2
	exit 1
fi

CFLAGS_TEST="-Wall -Wextra -Werror -Iincludes"

compile_linked() {
	cc $CFLAGS_TEST -o "$1" "$2" "$LIB" -pthread "-Wl,-rpath,$ROOT"
}

compile_linked tests/test_basic tests/test_basic.c
compile_linked tests/test_threads tests/test_threads.c
compile_linked tests/test_coalesce tests/test_coalesce.c
compile_linked tests/test_audit tests/test_audit.c
compile_linked tests/test_bonuses tests/test_bonuses.c
compile_linked tests/test_coverage tests/test_coverage.c

compile_linked tests/test0 tests/test0.c
compile_linked tests/test1 tests/test1.c
compile_linked tests/test2 tests/test2.c
compile_linked tests/test3 tests/test3.c
compile_linked tests/test4 tests/test4.c
compile_linked tests/test5 tests/test5.c
compile_linked tests/test6 tests/test6.c

banner "test_basic"
./tests/test_basic

banner "test_coalesce"
./tests/test_coalesce

banner "test_threads"
./tests/test_threads

banner "test_audit (mandatory)"
./tests/test_audit

banner "test_bonuses"
./tests/test_bonuses

banner "test_coverage (gap audit)"
./tests/test_coverage

banner "debug verbose"
FT_MALLOC_VERBOSE=1 FT_MALLOC_SCRIBBLE=1 FT_MALLOC_STACK=1 \
	./tests/test_coalesce >/dev/null

banner "preload ls"
if [ "$(uname -s)" = "Darwin" ]; then
	run_preload ls >/dev/null && ok "ls with DYLD_INSERT_LIBRARIES"
	run_preload ls -l >/dev/null && ok "ls -l with DYLD_INSERT_LIBRARIES"
else
	run_preload ls >/dev/null && ok "ls with LD_PRELOAD"
	run_preload ls -l >/dev/null && ok "ls -l with LD_PRELOAD"
fi

banner "test0–test6"
pr0="$(page_reclaims ./tests/test0 || true)"
pr1="$(page_reclaims ./tests/test1 || true)"
pr2="$(page_reclaims ./tests/test2 || true)"
printf "  ${C}test0${R} (baseline) page reclaims: ${Y}%s${R}\n" "${pr0:-?}"
printf "  ${C}test1${R} (malloc)   "
score_malloc_pages "$pr1"
if [ -n "$pr1" ] && [ -n "$pr2" ] && [ "$pr2" -lt "$pr1" ]; then
	ok "test2 free works (reclaims $pr2 < test1 $pr1)"
else
	fail "test2 free check (reclaims test2=${pr2:-?} test1=${pr1:-?})"
fi
if [ -n "$pr0" ] && [ -n "$pr2" ] && [ $((pr2 - pr0)) -le 3 ]; then
	ok "test2 free quality (≤ test0 + 3 pages)"
else
	printf "  ${Y}~${R} test2 free quality (delta test2-test0=%s, ideal ≤3)\n" \
		"$((${pr2:-0} - ${pr0:-0}))"
fi

out3="$(./tests/test3)"
if [ "$out3" = "$(printf 'Bonjours\nBonjours\n')" ]; then
	ok "test3 realloc output"
else
	fail "test3 realloc output"
fi

out4="$(./tests/test4)"
if [ "$out4" = "$(printf 'Bonjours\nBonjours\n')" ]; then
	ok "test4 realloc++ output"
else
	fail "test4 realloc++ output"
fi

out5="$(./tests/test5)"
if [ "$out5" = "$(printf 'Bonjours\n')" ]; then
	ok "test5 error management"
else
	fail "test5 error management"
fi

printf "  ${C}test6${R} show_alloc_mem_ex:\n"
./tests/test6
ok "test6 show_alloc_mem_ex ran"

printf "\n${B}${G}✓ All test runners finished.${R}\n"

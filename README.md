# ft_malloc

Thread-safe custom memory allocator.  
Implements `malloc`, `free`, `realloc`, and `show_alloc_mem` using `mmap` / `munmap` only — no libc allocator underneath.

## Features

- **TINY / SMALL / LARGE** zone strategy (`≤128`, `≤1024`, otherwise large)
- Page-aligned zones sized for at least **100** allocations of the max slot
- **16-byte** payload alignment
- First-fit search, block **split**, free-list **coalesce**
- Large allocations get a dedicated mapping and are unmapped on free
- Empty TINY/SMALL zones are returned to the OS (the last zone of each type is kept)
- Global **mutex** for thread safety
- Bonus helpers: `show_alloc_mem_ex`, scribble, verbose logs, allocation history, abort-on-error

## Architecture

```
g_heap
 ├── tiny  → zone → zone → …
 ├── small → zone → zone → …
 └── large → zone → zone → …

zone
 ├── t_zone header
 └── doubly linked t_block list
      └── user payload starts at (block + 1)
```

Each allocation is a `t_block` header plus payload. The program never sees the header:

```
[ t_block | payload .............. ]
  ^ block   ^ ptr returned by malloc
```

`block_to_ptr` moves forward by `sizeof(t_block)`.  
`ptr_to_block` moves back the same distance. `free` / `realloc` then check that this candidate really belongs to a zone.

| Path | Role |
|------|------|
| `src/malloc.c` | Public `malloc`, zone dispatch |
| `src/free.c` | Public `free`, invalid / double-free checks |
| `src/realloc.c` | Shrink / grow in place / move |
| `src/zone.c` | `mmap` zones, push/remove, `munmap` |
| `src/block.c` | Pointer conversion, split, coalesce, pointer checks |
| `src/size.c` | Alignment, page size, zone size |
| `src/show_alloc_mem*.c` | Mandatory + extended dump |
| `src/debug.c` | Env-driven debug hooks |
| `src/utils.c` | Hex / decimal / color output |

## How allocation works

1. `malloc(0)` is treated as `malloc(1)`.
2. The request is aligned up to 16 bytes.
3. TINY / SMALL: search existing zones first-fit, split the free block if the tail is large enough, mark it used, return `block + 1`.
4. If no free block fits, a new zone is created with `mmap` and one big free block, then split.
5. LARGE: a dedicated mapping of `t_zone + t_block + size`, rounded up to a page.

`free` finds the block from the user pointer, marks it free, merges adjacent free neighbors, and may `munmap` an empty zone.

`realloc`:

- `NULL` → `malloc`
- size `0` → `free` and `NULL`
- shrink → split in place, same pointer
- grow into a free next block → absorb it, split, same pointer
- otherwise → new allocation, copy, free the old one

## Zones

| Type | Payload | Zone size |
|------|---------|-----------|
| TINY | 1–128 | page-rounded `t_zone + 100 * (t_block + 128)` |
| SMALL | 129–1024 | page-rounded `t_zone + 100 * (t_block + 1024)` |
| LARGE | >1024 | one mapping per allocation |

On a typical 64-bit machine with 4096-byte pages that is **16384** bytes for TINY and **106496** for SMALL.

## Build

```sh
make        # libft_malloc_<hosttype>.so + symlink libft_malloc.so
make test   # build + run tests/run.sh
make clean
make fclean
make re
```

`HOSTTYPE` defaults to `uname -m`_`uname -s` (e.g. `aarch64_Linux`, `arm64_Darwin`).

## Usage

Link against the shared library, or preload it over the system allocator:

```sh
# Linux
LD_PRELOAD=./libft_malloc.so ls

# macOS
DYLD_LIBRARY_PATH=. \
DYLD_INSERT_LIBRARIES=./libft_malloc.so \
DYLD_FORCE_FLAT_NAMESPACE=1 \
ls
```

Exported symbols:

```c
void	*malloc(size_t size);
void	free(void *ptr);
void	*realloc(void *ptr, size_t size);
void	show_alloc_mem(void);
void	show_alloc_mem_ex(void);	/* bonus */
```

`show_alloc_mem` prints used blocks only (zones + ranges):

![show_alloc_mem](docs/images/show_alloc_mem.png)

`show_alloc_mem_ex` also shows free blocks, mapped zone size, and a hex dump of the payload:

![show_alloc_mem_ex](docs/images/show_alloc_mem_ex.png)

With `FT_MALLOC_STACK=1` the extended dump ends with a short allocation history:

![show_alloc_mem_ex + STACK](docs/images/show_alloc_mem_ex_stack.png)

## Tests

```sh
make test
# or
./tests/run.sh
```

Runs:

| Suite | Covers |
|-------|--------|
| `test_basic` | Tiny / small / large paths, alignment, dumps |
| `test_coalesce` | Free merge behaviour |
| `test_threads` | Concurrent allocate / free |
| `test_audit` | Mandatory API / behaviour checks |
| `test_bonuses` | Extended dump / debug features |
| `test0`–`test6` | Page-reclaim / realloc / dump correction cases |
| preload `ls` | Real-world smoke test |

`test0.c`–`test6.c` are the classic 42 malloc correction cases (same as the subject attachments). Local copies came from public mirrors:

- https://github.com/0x050f/malloc (`tests/`)
- https://github.com/gbersac/malloc-42 (`test/`)

Verbose + scribble during coalesce (slot reuse visible in the log):

![FT_MALLOC_VERBOSE](docs/images/verbose.png)

## Debug environment

Set to `1` to enable:

| Variable | Effect |
|----------|--------|
| `FT_MALLOC_SCRIBBLE` | Fill on alloc (`0xAA`) and free (`0x55`) |
| `FT_MALLOC_VERBOSE` | Log malloc / free / realloc |
| `FT_MALLOC_ABORT` | `abort()` on invalid / double free |
| `FT_MALLOC_STACK` | Record short backtraces in history |
| `FT_MALLOC_NOCOLOR` | Disable ANSI colors in tests / dump |

Example:

```sh
FT_MALLOC_VERBOSE=1 FT_MALLOC_SCRIBBLE=1 ./tests/test_coalesce
```

## Limits (this implementation)

| Constant | Value |
|----------|-------|
| Alignment | 16 bytes |
| TINY max | 128 bytes |
| SMALL max | 1024 bytes |
| Min slots per TINY/SMALL zone | 100 |

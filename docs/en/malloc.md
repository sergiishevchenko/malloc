# malloc

## Purpose

`malloc` (memory allocation) allocates a block of memory in the heap and returns a pointer to the start of the user data. The memory is not initialized: contents are unpredictable until the program fills them itself.

```c
void	*malloc(size_t size);
```

| Argument | Meaning |
|----------|---------|
| `size`   | How many bytes the program needs |

| Return    | Meaning |
|-----------|---------|
| pointer   | Address of the allocated block |
| `NULL`    | Allocation failed (or, in some implementations, `size == 0`) |

## Why malloc is needed

The stack (`auto` variables) lives until the end of the function and has limited size. The heap is needed when:

- data size is unknown at compile time;
- data must outlive the calling function;
- large buffers are needed;
- a data structure grows dynamically (lists, trees, strings).

Without a matching `free`, memory “leaks”: the process holds it until it exits.

## Standard behavior (C / POSIX)

1. On success the pointer is aligned so that any basic type can be stored through it (usually a multiple of 8 or 16 bytes).
2. On out-of-memory, `NULL` is returned; errno is often set to `ENOMEM` (not required in an educational implementation).
3. `malloc(0)` is implementation-defined: may return `NULL` or a unique non-null pointer that must still be `free`d.
4. Overflow of `size` (for example, `n * sizeof(T)` with a huge `n`) is a common vulnerability source; size must be computed carefully.

## How the heap works in general

The kernel does not hand out “byte by byte”. Typically the allocator:

1. Requests large chunks from the OS via `mmap` / `sbrk`.
2. Carves them into blocks with a service header (size, flags, links).
3. Gives the user the address **after** the header.
4. On `free` marks the block free and coalesces neighbors when possible.

```
┌──────────────┬─────────────────────────────┐
│  t_block     │   user data                 │
│  (metadata)  │   ← pointer from malloc     │
└──────────────┴─────────────────────────────┘
```

## Implementation in this project

### Global state

```c
extern t_heap            g_heap;
extern pthread_mutex_t   g_malloc_mutex;
```

`g_heap` holds three zone lists: TINY, SMALL, LARGE. Public `malloc` takes the mutex and calls `malloc_unlocked`.

### Alignment

All user block sizes are multiples of `ALIGNMENT` (16 bytes):

```c
aligned = (size + 15) & ~15;
```

If aligning overflows `size_t`, the function returns `NULL`.

### Classification by size

After alignment a zone type is chosen:

| Type  | Payload condition | Strategy |
|-------|-------------------|----------|
| TINY  | `≤ 128`           | Shared mmap zone ≥ 100 slots |
| SMALL | `≤ 1024`          | Shared mmap zone ≥ 100 slots |
| LARGE | `> 1024`          | Separate mmap per request |

Thresholds are macros `TINY_MAX` and `SMALL_MAX` in `ft_malloc.h`.

### `malloc_unlocked` algorithm

1. `debug_init()` — reads debug environment variables (once).
2. If `size == 0`, a minimum of 1 byte is requested (then aligned to 16).
3. Zone type is chosen from the aligned size.
4. **LARGE:** `create_large_zone` → `mmap` for `sizeof(t_zone) + sizeof(t_block) + size`, rounded up to a page → block marked in use immediately → returns `block + 1`.
5. **TINY / SMALL:**
   - walk existing zones in the list;
   - first-fit: first free block with `block->size >= need`;
   - `split_block` — excess is cut into a new free block;
   - block marked `free = 0`;
   - if no room — `create_zone` (new page(s) via `mmap`), zone inserted into the list by address, search and split again.

### Split

If a free block has room for the requested size **plus** another `t_block` header and a minimum payload (`ALIGNMENT`), the tail becomes a separate free block. Otherwise the block is given whole (internal fragmentation is allowed).

### Threads

`malloc` serializes access with a global `pthread_mutex_t`. Internal functions (`malloc_unlocked` and others) assume the lock is already held — needed for `realloc`, which calls allocate/free without locking again.

### Debugging

With `FT_MALLOC_SCRIBBLE` fresh memory is filled with a pattern; with `FT_MALLOC_VERBOSE` a log is printed; allocation history is written to a ring buffer (`debug_on_alloc`).

## Typical usage mistakes

- Forgetting to check `NULL`.
- Writing past the allocated size (heap overflow).
- Using a pointer after `free` (use-after-free).
- Assuming memory is zeroed (need `calloc` or a manual `memset`).
- Leaks: every successful `malloc` must have a path to `free` (except intentionally “live until process end” buffers).

## Relation to other functions

| Function  | Role relative to malloc |
|-----------|-------------------------|
| `free`    | Returns the block to the allocator |
| `realloc` | Changes size; when needed does a new `malloc` + copy + `free` |
| `calloc`  | Essentially `malloc` + zeroing (may be absent in the project) |

## Brief flow diagram

```
malloc(size)
  └─ lock
       └─ malloc_unlocked
            ├─ align / classify
            ├─ LARGE → mmap(zone+block+payload)
            └─ TINY/SMALL
                 ├─ find_free_block in existing zones
                 ├─ else create_zone + push_zone
                 ├─ split_block
                 └─ return payload
  └─ unlock
```

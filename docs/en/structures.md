# Project structures

All types are declared in `includes/ft_malloc.h`. Below — why each is needed and how they relate.

## Overview

```
g_heap  (t_heap)
 ├── tiny  ──► t_zone ──► t_zone ──► …
 ├── small ──► t_zone ──► t_zone ──► …
 ├── large ──► t_zone ──► t_zone ──► …
 └── debug (t_debug)
                └── history[64]  (t_alloc_record)

t_zone (one mmap)
 ├── zone header
 └── blocks ──► t_block ↔ t_block ↔ t_block
                     │
                     └─ immediately after the header: user payload
```

Memory inside a zone lies **linearly** in one `mmap` region: first `t_zone`, then the chain of blocks. The pointer from `malloc` is the address immediately after `t_block`.

---

## `t_zone_type` (enum)

```c
typedef enum e_zone_type
{
	ZONE_TINY = 0,
	ZONE_SMALL = 1,
	ZONE_LARGE = 2
}	t_zone_type;
```

Classification of a request by payload size (after alignment):

| Value        | Condition      | Meaning |
|--------------|----------------|---------|
| `ZONE_TINY`  | `size ≤ 128`   | Many small allocations in shared zones |
| `ZONE_SMALL` | `size ≤ 1024`  | Medium allocations in shared zones |
| `ZONE_LARGE` | `size > 1024`  | A separate `mmap` for each request |

The choice is made by `zone_type_for_size()`. Thresholds are the macros `TINY_MAX` / `SMALL_MAX`.

---

## `t_block`

```c
typedef struct s_block
{
	size_t			size;
	size_t			free;
	struct s_block	*next;
	struct s_block	*prev;
}	t_block;
```

The minimal accounting unit inside a zone. The user does **not** see this structure: `malloc` returns `(void *)(block + 1)`.

| Field  | Type       | Meaning |
|--------|------------|---------|
| `size` | `size_t`   | **Payload** size in bytes (without the header). Already aligned to `ALIGNMENT` (16). |
| `free` | `size_t`   | `1` — free, `0` — in use. `size_t`, not `int`, so fields and structure alignment are more predictable. |
| `next` | `t_block *` | Next block in the same zone (right neighbor in address space with normal carving). |
| `prev` | `t_block *` | Previous block. Needed for coalesce leftward in O(1). |

### Memory layout

```
[ t_block ][ .......... payload .......... ][ t_block ][ payload ]…
 ↑                ↑
 block            block_to_ptr(block)  ← what the program sees
```

### Important invariants

- `ptr_to_block(ptr)` = `(t_block *)ptr - 1` — the reverse conversion.
- On `free` the block does not disappear: only `free` changes and, possibly, neighbors via coalesce/split.
- `find_block` does not trust a bare `ptr - sizeof(t_block)`: it checks that the block actually exists in the zone's list.

---

## `t_zone`

```c
typedef struct s_zone
{
	size_t			size;
	t_zone_type		type;
	t_block			*blocks;
	struct s_zone	*next;
}	t_zone;
```

One contiguous region from `mmap`. For TINY/SMALL there are many blocks inside; for LARGE usually one in-use block for the entire payload.

| Field    | Type          | Meaning |
|----------|---------------|---------|
| `size`   | `size_t`      | Full mapping size (including the zone header and all blocks), a multiple of the page size. |
| `type`   | `t_zone_type` | TINY / SMALL / LARGE — which `g_heap` list the zone belongs to. |
| `blocks` | `t_block *`   | Head of the block list. Usually right after `t_zone`: `(t_block *)(zone + 1)`. |
| `next`   | `t_zone *`    | Next zone of the **same type**. The list is kept sorted by address (`push_zone`). |

### TINY / SMALL

- Zone size is computed by `zone_size_for()`: enough for at least `MIN_ALLOCATIONS` (100) slots of the maximum payload + headers, rounded up to page size.
- On creation `init_zone_block` makes **one** large free block over the entire usable area; then `split_block` carves it by request.

### LARGE

- `create_large_zone(size)`: `sizeof(t_zone) + sizeof(t_block) + aligned_size`, rounded up to a page.
- The block is created already in use (`free = 0`).
- After `free` the zone is empty → almost always `munmap`.

---

## `t_alloc_record`

```c
typedef struct s_alloc_record
{
	void	*ptr;
	size_t	size;
	void	*stack[STACK_DEPTH];
	int		stack_depth;
	int		used;
}	t_alloc_record;
```

One entry in the debug allocation history (bonus). Does not participate in handing out memory.

| Field         | Meaning |
|---------------|---------|
| `ptr`         | Pointer given to the user |
| `size`        | Requested / recorded size |
| `stack[]`     | Up to `STACK_DEPTH` (8) return addresses if `FT_MALLOC_STACK` is enabled |
| `stack_depth` | How many stack slots are actually filled |
| `used`        | Slot occupied by a record (`1`) or empty (`0`) |

On `free` the corresponding record is marked unused / cleared by `debug_on_free` logic.

---

## `t_debug`

```c
typedef struct s_debug
{
	int				scribble;
	int				abort_on_error;
	int				verbose;
	int				stack;
	int				initialized;
	t_alloc_record	history[HISTORY_SIZE];
	size_t			history_index;
}	t_debug;
```

Debug state. Lives inside `g_heap.debug`. Initialized once in `debug_init()` from environment variables.

| Field            | Source / meaning |
|------------------|------------------|
| `scribble`       | `FT_MALLOC_SCRIBBLE=1` — fill with `0xAA` on alloc, `0x55` on free |
| `abort_on_error` | `FT_MALLOC_ABORT=1` — `abort()` on invalid / double free |
| `verbose`        | `FT_MALLOC_VERBOSE=1` — log operations |
| `stack`          | `FT_MALLOC_STACK=1` — write backtrace into `t_alloc_record` |
| `initialized`    | Flag “env already read” |
| `history[]`      | Ring buffer of `HISTORY_SIZE` (64) records |
| `history_index`  | Where to write the next record |

Without enabled flags the fields stay 0. History is written only when `FT_MALLOC_STACK=1` (`debug_on_alloc` / `debug_on_free`). More detail: [`debug.md`](debug.md).

---

## `t_heap`

```c
typedef struct s_heap
{
	t_zone	*tiny;
	t_zone	*small;
	t_zone	*large;
	t_debug	debug;
}	t_heap;
```

The allocator's root object. The single global instance:

```c
extern t_heap			g_heap;           /* = {0} in malloc.c */
extern pthread_mutex_t	g_malloc_mutex;   /* PTHREAD_MUTEX_INITIALIZER */
```

| Field   | Meaning |
|---------|---------|
| `tiny`  | Head of the TINY zone list |
| `small` | Head of the SMALL zone list |
| `large` | Head of the LARGE zone list |
| `debug` | Nested debug configuration and history |

All public `malloc` / `free` / `realloc` / `show_alloc_mem*` run under `g_malloc_mutex`. Internal `*_unlocked` functions already assume the mutex is held.

---

## Type relationships (who references whom)

```
t_heap
  ├─► t_zone ─► t_zone ─► …
  │      └─► t_block ↔ t_block ↔ …
  │             (type: t_zone_type)
  └─ t_debug
        └─ t_alloc_record[64]
```

| Type             | Owner / where stored         | Lifetime |
|------------------|------------------------------|----------|
| `t_heap`         | global `g_heap`              | whole process |
| `t_zone`         | lists in `g_heap`            | from `mmap` to `munmap` |
| `t_block`        | inside the zone's bytes      | while the zone lives |
| `t_debug`        | field `g_heap.debug`         | whole process |
| `t_alloc_record` | array in `t_debug`           | slots are reused |
| `t_zone_type`    | value in `t_zone.type`       | — |

---

## Sizes and alignment (practice)

Exact `sizeof` values depend on the platform, but the logic is:

- `t_block` — several `size_t` and two pointers → usually 32 bytes on LP64.
- Payload always starts at an address multiple of 16 (`ALIGNMENT`), because `block + 1` comes right after the header, and zone/block sizes are consistent with alignment.
- `t_zone` sits at the start of a page-aligned mapping from `mmap`.

When studying the code, look at the conversions:

```c
block_to_ptr(block)  →  (void *)(block + 1)
ptr_to_block(ptr)    →  (t_block *)ptr - 1
first block of zone  →  (t_block *)(zone + 1)
```

---

## What is not a “project structure”, but nearby

| Name | Role |
|------|------|
| `pthread_mutex_t g_malloc_mutex` | Serializing the heap across threads |
| Macros `ALIGNMENT`, `TINY_MAX`, … | Numeric parameters of allocator policy |
| Color `C_*` macros | Only output of `show_alloc_mem*` / debug |

They are not in a `typedef`, but without them structure behavior (when to create a zone, how to carve a block) is incomplete.

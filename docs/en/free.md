# free

## Purpose

`free` returns a block previously allocated via `malloc` / `realloc` back to the allocator. After the call the pointer becomes invalid: any access to that memory is undefined behavior.

```c
void	free(void *ptr);
```

| Argument | Meaning |
|----------|---------|
| `ptr`    | Pointer obtained from `malloc`/`realloc`, or `NULL` |

There is no return value.

## Standard rules

1. **`free(NULL)` is a safe no-op.** It may be called without a check.
2. The pointer must be exactly what the allocator returned (not “the middle of a buffer”, not arithmetic “a bit to the left”).
3. Freeing the same pointer again (**double free**) is UB; often corrupts the heap or crashes.
4. After `free` you must not read/write the old address (**use-after-free**).
5. Memory not allocated by this allocator (`alloca`, stack, another malloc) must not be freed.

## What a good free does “under the hood”

1. Finds the block header from the user pointer.
2. Checks that the block really belongs to the heap and is currently in use.
3. Marks the block free.
4. **Coalesce** — merges with neighboring free blocks to reduce fragmentation.
5. If an entire mmap zone is empty — may return it to the OS via `munmap`.

Without coalesce the heap quickly becomes “Swiss cheese”: many small free chunks, and nowhere to put a large request.

## Implementation in this project

### Public API and locking

```c
void	free(void *ptr)
{
	pthread_mutex_lock(&g_malloc_mutex);
	debug_verbose_free(ptr);
	free_unlocked(ptr);
	pthread_mutex_unlock(&g_malloc_mutex);
}
```

All logic is in `free_unlocked` so that `realloc` can free without taking the mutex again.

### Step-by-step `free_unlocked` algorithm

1. **`debug_init()`** — as in `malloc`.
2. **`ptr == NULL`** → return immediately.
3. **`find_block(ptr)`** — recover `t_block *` and validate:
   - from the payload, a candidate `ptr - sizeof(t_block)` is obtained;
   - the address must lie inside some TINY/SMALL/LARGE zone;
   - the candidate must appear in that zone's linked list of blocks;
   - `block_to_ptr(block)` must match the original `ptr`.
4. If the block is not found → `debug_abort("invalid free")` (with `FT_MALLOC_ABORT` may terminate the process).
5. If `block->free == 1` → `debug_abort("double free")`.
6. **`debug_on_free` / `debug_scribble_free`** — history and filling freed memory with a pattern (catches use-after-free when debugging).
7. **`block->free = 1`**.
8. **`coalesce_block(block)`** — merge with neighbors.
9. **`try_unmap_zone(zone)`** — return pages to the kernel if needed.

### Finding the zone and block

`find_zone_for_block` / `find_block` walk the three `g_heap` lists:

```
tiny  → zone → zone → ...
small → zone → zone → ...
large → zone → zone → ...
```

Inside a zone, blocks are linked in a doubly linked list (`prev` / `next`). That lets coalesce look at neighbors in O(1).

### Coalesce (`coalesce.c`)

Order matters:

1. If the **next** block is free — the current one absorbs it (size += `sizeof(t_block) + next->size`, relink `next`/`prev`).
2. If the **previous** is free — the previous absorbs the current; a pointer to the previous is returned (it becomes the “head” of the merged chunk).

After merging, instead of two/three small holes you get one large free block — which `malloc` can take again via first-fit.

### Returning memory to the OS: `try_unmap_zone`

A zone is returned via `munmap` only if **all** of its blocks are free (`zone_is_empty`).

Extra rule for TINY/SMALL:

- the sole remaining zone of that type is **not** unmapped (`*list == zone && zone->next == NULL`);
- this avoids constant mmap/munmap on alternating allocate/free of one size.

For **LARGE**, an empty zone is always removed from the list and `munmap`’d — each large request lived in its own mapping.

### LARGE differences

A large zone contains one block for the entire payload. After `free` the block is free → the zone is empty → almost always immediate `munmap`: large chunks must not hang forever in the process.

## Typical bugs and how they are caught

| Bug | Symptom | Project defense |
|-----|---------|-----------------|
| Double free | List corruption / repeated free | Check `block->free`, abort |
| Invalid free | Pointer not from the heap | `find_block` + abort |
| Use-after-free | “Random” data / crash | Scribble with `FT_MALLOC_SCRIBBLE` |
| Free of wrong address | `ptr + n` instead of `ptr` | Block list validation |
| Free without malloc | Garbage pointer | Same as invalid free |

## Fragmentation

Even with coalesce, **external** fragmentation is possible: free blocks exist, but none is large enough, and they are separated by used ones. Then TINY/SMALL create a new zone via `mmap`.

**Internal** fragmentation — when a block is slightly larger than the request (alignment or refusal to split) — on `free` is simply returned as-is; on the next allocate, split may cut the tail again.

## Relation to malloc / realloc

```
malloc  →  used block in a zone
free    →  free block (+ coalesce, + maybe munmap)
realloc →  may call free_unlocked if a move is needed
```

On shrinking, `realloc` is **not** required to call `free`: it may `split_block` and keep the same pointer. A full `free` happens when the old block is no longer used (a move, or `realloc(ptr, 0)` in this implementation).

## Brief flow diagram

```
free(ptr)
  └─ lock
       └─ free_unlocked
            ├─ NULL → return
            ├─ find_block → invalid? abort
            ├─ already free? abort
            ├─ scribble / history
            ├─ free = 1
            ├─ coalesce_block
            └─ try_unmap_zone
  └─ unlock
```

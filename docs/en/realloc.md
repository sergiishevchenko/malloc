# realloc

## Purpose

`realloc` changes the size of a previously allocated block. Contents are preserved up to the minimum of the old and new sizes. The pointer may stay the same or become new — the program must continue using **only** the return value.

```c
void	*realloc(void *ptr, size_t size);
```

| Arguments | Meaning |
|-----------|---------|
| `ptr`     | Block from `malloc`/`realloc`, or `NULL` |
| `size`    | New desired size in bytes |

| Return  | Meaning |
|---------|---------|
| pointer | Block of the requested size (possibly the same address) |
| `NULL`  | Failed to grow; **the old block remains valid** (if `size != 0`) |

## Standard contract (important edge cases)

1. **`realloc(NULL, size)`** is equivalent to **`malloc(size)`**.
2. **`realloc(ptr, 0)`** is implementation-defined. Often behaves like `free(ptr)` and returns `NULL` (as in this project). Portable code must not rely on that blindly.
3. On a failed grow, `NULL` is returned and `ptr` is **not** freed — otherwise the only copy of the data would leak.
4. If a new address is returned, the old one is considered freed; you must not keep writing to `ptr`.
5. Alignment of the new block is the same as for `malloc`.

## Why realloc is needed

A typical scenario is a growing buffer:

```c
buf = malloc(cap);
...
cap *= 2;
tmp = realloc(buf, cap);
if (!tmp)
	/* handle the error; buf is still alive */
else
	buf = tmp;
```

Without `realloc` you would do it by hand: `malloc` → `memcpy` → `free`.

## Size-change strategies

The allocator tries **not to copy** when possible:

1. **Shrink** — trim the block (split), same pointer.
2. **Grow in place** — if there is a free neighbor on the right of sufficient size, absorb it and split.
3. **Move** — new `malloc`, copy `min(old, new)` bytes, `free` the old.

A move is more expensive: syscalls are unlikely for TINY/SMALL (memory is already in a zone), but copying is O(n) and the address may change.

## Implementation in this project

### Wrapper

```c
void	*realloc(void *ptr, size_t size)
{
	void	*new_ptr;

	pthread_mutex_lock(&g_malloc_mutex);
	new_ptr = realloc_unlocked(ptr, size);
	debug_verbose_realloc(ptr, new_ptr, size);
	pthread_mutex_unlock(&g_malloc_mutex);
	return (new_ptr);
}
```

Internally it uses `malloc_unlocked` / `free_unlocked` so the mutex is not taken again.

### `realloc_unlocked` algorithm

```
1. ptr == NULL        → malloc_unlocked(size)
2. size == 0          → free_unlocked(ptr); return NULL
3. find_block(ptr)    → no block? abort / NULL
4. aligned = align_size(size)
5. aligned == 0       → NULL  (overflow)
6. aligned <= old     → split_block; return ptr          // shrink in place
7. next is free and
   old + header + next >= aligned
                      → merge with next; split; return ptr // grow in place
8. else               → malloc; memcpy; free; return new // move
```

### Shrink in place

If the new aligned size is not greater than `block->size`:

- `split_block(block, aligned)` is called;
- the tail becomes a free block if there is enough room;
- the user address does not change;
- data in the remaining part are untouched.

### Growing via the neighbor

Condition:

```c
block->next && block->next->free
&& block->size + sizeof(t_block) + block->next->size >= aligned
```

Meaning: immediately to the right is a free block, and the combined payload (plus the space that was the neighbor's header) is enough for the new size. Then:

1. current size grows by `sizeof(t_block) + next->size`;
2. the neighbor is unlinked from the list;
3. `split_block` is done for the exact `aligned`;
4. the same `ptr` is returned.

This is a special case of coalesce “forward only”, and only if space is already enough — there is no full coalesce with `prev` here, because merging with the previous would shift the payload and require memmove.

### Move

If growing in place is impossible:

1. `new_ptr = malloc_unlocked(size)` — normal TINY/SMALL/LARGE classification;
2. on failure → `NULL`, old block intact;
3. `copy = min(block->size, size)` — copy no more than the user's new size and no more than the old payload;
4. `ft_memcpy(new_ptr, ptr, copy)`;
5. `free_unlocked(ptr)` — with all coalesce / unmap;
6. return `new_ptr`.

Important: `block->size` is used as the upper bound on old data (the size field in the header is the block payload), not some “magic” once-requested unaligned size.

### Changing zone type

Example: the block was TINY (`≤ 128`), the new size makes it LARGE (`> 1024`). In-place via a neighbor in a TINY zone will almost certainly not be enough → a move into a large mmap. The reverse shrink LARGE → TINY also usually goes through a new allocate + free (a large zone is one block; split inside large is possible on shrink if the tail satisfies split rules).

When shrinking a large block, `split_block` may create a free tail **inside the same large zone**. That tail does not become a separate mapping while the zone lives; on a full `free` the zone goes away entirely via `munmap`.

## Correct usage

```c
void	*p = malloc(32);
void	*q;

q = realloc(p, 128);
if (q == NULL)
{
	/* p is still valid */
	free(p);
	return ;
}
p = q;	/* must reassign */
```

Mistakes:

- continuing to use the old `ptr` after a successful `realloc` that returned a different address;
- writing `p = realloc(p, n)` and on `NULL` losing the only reference to the old block;
- assuming “extra” bytes on grow are zero — they are uninitialized, as after `malloc`.

## Comparing the three paths

| Situation | Pointer | Copying | free old |
|-----------|---------|---------|----------|
| Shrink + split | same | no | no (tail is a free block) |
| Grow via next | same | no | no |
| Move | new | yes | yes |
| `ptr == NULL` | like malloc | — | — |
| `size == 0` | `NULL` | no | yes |

## Performance

- In-place paths — O(1) aside from the cost of split/list relinking.
- Move — O(n) in data + cost of a new allocate/free.
- Under the mutex the whole `realloc` is atomic relative to other threads using this allocator: between “found the block” and “copied”, another thread cannot intervene.

## Debugging

`debug_verbose_realloc` may log the old and new address. On an invalid pointer, `debug_abort("invalid realloc")` fires. Scribble on the new block during a move goes through the normal `malloc_unlocked` path.

## Brief flow diagram

```
realloc(ptr, size)
  └─ lock
       └─ realloc_unlocked
            ├─ NULL ptr     → malloc
            ├─ size 0       → free → NULL
            ├─ shrink       → split → same ptr
            ├─ grow in-place→ merge next → split → same ptr
            └─ move         → malloc → memcpy → free → new ptr
  └─ unlock
```

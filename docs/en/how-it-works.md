# How the project works

A detailed description of how `ft_malloc` is built: the big picture, layers, data flows, then a breakdown by subsystem.  
Related docs: [`structures.md`](structures.md), [`block.md`](block.md), [`zone.md`](zone.md), [`debug.md`](debug.md), [`malloc.md`](malloc.md), [`free.md`](free.md), [`realloc.md`](realloc.md), [`mutex.md`](mutex.md), [`mmap-munmap.md`](mmap-munmap.md).

---

## 1. Project goal

Replace the system allocator with your own shared library:

| Function | Required |
|----------|----------|
| `malloc` | yes |
| `free` | yes |
| `realloc` | yes |
| `show_alloc_mem` | yes |
| `show_alloc_mem_ex` | bonus |
| thread safety | bonus |
| debugging (scribble, verbose, history) | bonus |

Memory from the OS is obtained only through **`mmap` / `munmap`**, not through libc `malloc`.

The build result is `libft_malloc_<HOSTTYPE>.so` and the symlink `libft_malloc.so`. Programs either link against it, or replace the allocator via `LD_PRELOAD` / `DYLD_INSERT_LIBRARIES`.

---

## 2. How the project works overall

### 2.1. In one sentence

`ft_malloc` is a **user-space heap manager**: the program asks for “give me N bytes” / “take this pointer back” / “change the size”, and the library itself goes to the kernel for large chunks (`mmap`), splits them into blocks, tracks occupancy, coalesces holes, and sometimes returns pages (`munmap`).

The system `malloc` from libc does essentially the same thing (more complex and faster). This project is a teaching, readable version of the same idea.

### 2.2. Where things live at runtime

```
┌─────────────────────────────────────────────────────────────┐
│  process (ls, test, your program)                           │
│                                                             │
│   application code ──call──► malloc / free / realloc        │
│                                │                            │
│                                ▼                            │
│   ┌─────────────────────────────────────────────────────┐   │
│   │  libft_malloc.so                                    │   │
│   │                                                     │   │
│   │  g_malloc_mutex  ← thread serialization             │   │
│   │  g_heap                                             │   │
│   │    ├── tiny  → [zone] → [zone] → …                  │   │
│   │    ├── small → [zone] → …                           │   │
│   │    ├── large → [zone] → …                           │   │
│   │    └── debug (flags, history)                       │   │
│   │                                                     │   │
│   │  each zone = one mmap region                        │   │
│   │    [t_zone][t_block|payload][t_block|payload]…      │   │
│   └─────────────────────────────────────────────────────┘   │
│                                │                            │
│                         mmap / munmap                       │
│                                ▼                            │
│                         OS kernel (RAM pages)               │
└─────────────────────────────────────────────────────────────┘
```

It is important to separate three levels:

| Level | Who | What it does |
|-------|-----|--------------|
| Application | your C code, `ls`, tests | calls `malloc(32)` and gets a `void *` |
| Allocator | `libft_malloc.so` | block tracking, TINY/SMALL/LARGE policy, mutex |
| Kernel | `mmap`/`munmap` | grants/reclaims whole virtual memory regions |

The application does **not** know about zones and `t_block`. The kernel does **not** know about a “32-byte block”. All the fine-grained work sits between them, in the `.so`.

### 2.3. Request lifecycle (top view)

Every public entry point is structured the same way:

1. **Enter under the mutex** — only one thread in the heap at a time.
2. **Do the work** in `*_unlocked` (search/split/coalesce/mmap).
3. **Optionally log** (verbose).
4. **Leave the mutex** and return the result to the application.

```
application               allocator                        OS
    │                         │                              │
    │  malloc(n) ────────────►│ lock                         │
    │                         │ classify n                   │
    │                         │ free block? ──yes──► split   │
    │                         │        │ no                  │
    │                         │        ▼                     │
    │                         │   mmap(zone) ───────────────►│
    │                         │◄────── region ───────────────│
    │                         │ split / mark used            │
    │◄──── ptr ───────────────│ unlock                       │
```

`free` is the mirror: find block → mark free → coalesce → sometimes `munmap`.  
`realloc` either shrinks/grows in place, or “new malloc + copy + free”.

### 2.4. Main design idea: zones and blocks

Memory is arranged in two levels of metadata:

1. **Zone (`t_zone`)** — one contiguous `mmap`. This is a “warehouse” for one size class (or one LARGE request).
2. **Block (`t_block`)** — a cell inside the warehouse: how many payload bytes, whether free, left/right neighbors.

```
zone (mmap):
┌──────────┬────────────┬───────────┬────────────┬───────────┐
│ t_zone   │ t_block    │ payload   │ t_block    │ payload   │
│ header   │ (used)     │ ← user    │ (free)     │           │
└──────────┴────────────┴───────────┴────────────┴───────────┘
```

The user pointer is **not** to `t_block`, but to the byte right after the block header.  
`free` on that pointer recovers the header (`ptr - sizeof(t_block)`) and checks that the block is genuine.

Three zone lists in `g_heap` (TINY / SMALL / LARGE) — so you can quickly decide *where* to look for space for a new size, and so LARGE can be returned to the OS independently.

### 2.5. Size policy (why three classes)

| Request after align | Class | Strategy |
|---------------------|-------|----------|
| ≤ 128 | TINY | shared large zone, many small blocks |
| ≤ 1024 | SMALL | same, but larger slots |
| > 1024 | LARGE | separate mmap per request |

The point:

- small allocs are very frequent → you cannot `mmap` for each one;
- large ones are rare and big → easier to give a whole region and `munmap` on `free`;
- the thresholds and “≥ 100 allocations per zone” are a trade-off between syscall count and internal memory overhead.

16-byte alignment — so the pointer suits any ordinary type (and so block carving is predictable).

### 2.6. How subsystems connect

The project reads as a pipeline of layers (bottom-up):

```
size.c          “how many bytes / which class / zone size”
     ▲
block.c         “split, find free, coalesce, find_block”
     ▲
zone.c          “mmap/munmap, zone lists”
     ▲
malloc/free/realloc.c   “public policy + mutex”
     ▲
show_*/debug/utils      “observability”
```

- `malloc` does not call `mmap` directly — it asks `create_zone` / `create_large_zone`.
- `free` does not call `munmap` directly — only `try_unmap_zone` if the zone is empty.
- `realloc` does not duplicate allocate/free logic — it calls `malloc_unlocked` / `free_unlocked`.
- `show_alloc_mem` does not change the heap — it only reads the same lists under the same mutex.

Globals (`g_heap`, `g_malloc_mutex`) live in `malloc.c` and are visible to the rest through `ft_malloc.h`.

### 2.7. Threads: what is parallel, what is not

From the outside the process can be multithreaded.  
Inside the allocator all heap operations are **serialized** by one `g_malloc_mutex`:

- two `malloc`s do not carve the same block at once;
- `realloc` entirely (including internal malloc+free) is one critical section;
- a dump does not walk a list that is being rewritten in parallel.

The cost: allocations queue one after another. For a teaching allocator this is a normal trade of complexity for correctness. More detail — [`mutex.md`](mutex.md).

### 2.8. How the library gets into another process

The build produces a `.so` with exported symbols `malloc`, `free`, `realloc`, …

Two ways to use it:

1. **Linking** — a test explicitly links with `libft_malloc.so` (`tests/run.sh`).
2. **Preload** — the dynamic loader inserts your `.so` *before* libc; `ls` thinks it calls ordinary `malloc`, but lands in yours.

As long as symbols match by name and ABI (`void *malloc(size_t)` etc.), the swap is transparent. The heap state is then **yours** (`g_heap`), not the glibc heap — so you cannot mix “some allocs in libc, free in ft_malloc”: hence the idea of preloading the whole allocator.

### 2.9. What happens from process start to the first malloc

1. The loader maps the `.so` into the process.
2. `g_heap = {0}` — zone lists empty, debug not initialized.
3. `g_malloc_mutex` is already ready (`PTHREAD_MUTEX_INITIALIZER`).
4. First `malloc`:
   - lock;
   - `debug_init()` reads env (once);
   - no zones yet → `mmap` a new TINY/SMALL/LARGE zone;
   - carve a block → return;
   - unlock.
5. Later small allocs often proceed **without** a new `mmap`: first-fit over already existing zones.

So the heap “grows on demand”, and is not reserved at start.

### 2.10. What happens on free “down to zero”

- Blocks are marked free and merged (coalesce), but a TINY/SMALL mapping may remain — especially the last zone of that type (cache).
- LARGE on a full free usually `munmap`s immediately.
- After many alloc/free the process is not required to return to zero virtual memory: caching one zone is expected behavior, not necessarily an allocator logic leak.

### 2.11. Mental model for debugging

When something breaks, it helps to ask questions by layer:

1. **Is the pointer valid?** Does `find_block` find it? (invalid / double free)
2. **Is the size class correct?** Did the request land in LARGE because of align?
3. **Is the zone still mapped?** use-after-unmap?
4. **Are the lists intact?** After split/coalesce are `prev`/`next` consistent?
5. **A race?** Forgotten lock on a new public path?
6. **Preload?** Is your `.so` really being called, not libc?

`FT_MALLOC_SCRIBBLE` / `VERBOSE` / `ABORT` and `show_alloc_mem_ex` help answer these without a debugger.

### 2.12. What the project deliberately does not do

So you do not expect extra from the code:

- no per-thread arena and lock-free structures — one global mutex;
- no glibc-style binning (many exact-size bins) — linear first-fit per zone;
- no `calloc` / `posix_memalign` as separate exports (unless added separately);
- no returning a “hole in the middle” of a zone via partial `munmap` — only the whole zone;
- dump printing with its own code, not `printf`, so preload is less likely to recurse into someone else’s malloc.

This is still a full allocator by API contract, but with a simple internal policy.

---

## 3. File map

```
includes/ft_malloc.h   — types, constants, prototypes
src/
  size.c               — align, page size, TINY/SMALL/LARGE classification
  block.c              — split, find, coalesce, pointer validation
  zone.c               — zone mmap, lists, munmap
  malloc.c             — g_heap, mutex, public malloc
  free.c               — public free
  realloc.c            — public realloc
  show_alloc_mem.c     — dump of used blocks
  show_alloc_mem_ex.c  — extended dump + free blocks + hexdump
  debug.c              — env flags, history, scribble, abort
  utils.c              — hex/number/color printing
libft/                 — ft_memcpy, ft_memset, ft_putstr_fd, …
tests/                 — unit suites + run.sh
```

Public functions take `g_malloc_mutex` and call `*_unlocked`. Internal paths (`realloc` → `malloc`/`free`) do not lock again — otherwise there would be a deadlock.

---

## 4. Memory model

### Three classes

After alignment the size falls into one of the classes:

| Class | Payload | Where it lives |
|-------|---------|----------------|
| TINY  | ≤ 128 bytes | shared zones ≥ 100 slots |
| SMALL | ≤ 1024 bytes | shared zones ≥ 100 slots |
| LARGE | > 1024 bytes | separate `mmap` per request |

Thresholds: `TINY_MAX`, `SMALL_MAX`. Minimum slots: `MIN_ALLOCATIONS` (100). Payload alignment: `ALIGNMENT` (16).

### Hierarchy

```
g_heap
  tiny  → zone → zone → …
  small → zone → zone → …
  large → zone → zone → …

one zone (one mmap):
  [ t_zone ][ t_block | payload ][ t_block | payload ]…
```

- The list of zones of one type is singly linked, **sorted by address** (`push_zone`).
- The list of blocks inside a zone is **doubly linked** (`prev`/`next`); blocks lie contiguously in the same mapping.
- The user pointer = address right after the block header: `block + 1`.

### Why zones

`mmap` is expensive. TINY/SMALL take a large page(s) upfront and carve it into blocks. LARGE is not put in a shared heap: a large chunk after `free` is returned to the OS immediately.

---

## 5. Zone lifecycle

### Creating TINY/SMALL — `create_zone`

1. `zone_size_for(type)` computes the needed byte size:
   - slot = `sizeof(t_block) + max_payload`;
   - need = `sizeof(t_zone) + 100 * slot`;
   - round up to page size.
2. `mmap(MAP_ANON | MAP_PRIVATE)`.
3. Fill the `t_zone` header.
4. `init_zone_block`: right after the zone, one **free** block covering the remaining space.

Then `malloc` carves that block via `split_block`.

### Creating LARGE — `create_large_zone`

1. Align the requested size.
2. `total = sizeof(t_zone) + sizeof(t_block) + size`, round up to page.
3. `mmap`.
4. One block, immediately **used** (`free = 0`).

### Removal — `try_unmap_zone`

Called from `free` after coalesce:

1. If the zone has any used block — do nothing.
2. TINY/SMALL: if this is the **only** zone of that type — **keep** it (cache for later allocs).
3. Otherwise remove from the list and `munmap`.
4. LARGE: an empty zone is always unmapped.

---

## 6. Block operations

### Alignment — `align_size` (`size.c`)

```
aligned = (size + 15) & ~15
```

`size == 0` → `ALIGNMENT`. On `size_t` overflow → `0` (error signal upward).

### Split — `split_block`

If the block has enough room for:

- the needed payload, **and**
- another `t_block`, **and**
- a minimum tail of `ALIGNMENT`,

then the tail becomes a new free block on the right. Otherwise the block is given whole (internal fragmentation).

### First-fit — `find_free_block`

Linear walk of `zone->blocks`: first with `free && size >= need`.

### Coalesce — `coalesce_block` (in `block.c`)

On `free`:

1. if the right neighbor is free — absorb it;
2. if the left neighbor is free — absorb the current into the left and return the left block.

Holes merge, and the next `malloc` can again take a large chunk.

### Lookup by pointer — `find_block`

You cannot blindly do `ptr - sizeof(t_block)`:

1. candidate = `ptr_to_block(ptr)`;
2. walk TINY/SMALL/LARGE;
3. check that the candidate address is inside the zone mapping;
4. that `block_to_ptr(candidate) == ptr`;
5. that the block is really in the zone’s list.

Otherwise invalid free/realloc are caught explicitly.

---

## 7. `malloc` path

```
malloc(size)
  lock
  malloc_unlocked
    debug_init()
    ask = (size == 0) ? 1 : size
    aligned = align_size(ask)     // 0 → NULL
    type = zone_type_for_size(aligned)
    if LARGE:
      create_large_zone → push_zone(large) → return payload
    else:  // TINY / SMALL
      walk existing zones, find_free_block
      if found: split → free=0 → return
      else: create_zone → push → split → return
  verbose log
  unlock
```

Key details:

- `malloc(0)` internally becomes a request for 1 byte → after align, minimum 16.
- Zones are inserted into the list by ascending address — convenient for a predictable dump.
- After allocate: scribble `0xAA` (if enabled) and a history record.

---

## 8. `free` path

```
free(ptr)
  lock
  free_unlocked
    NULL → return
    find_block → none? abort("invalid free")
    already free? abort("double free")
    history + scribble 0x55
    free = 1
    coalesce_block
    try_unmap_zone
  unlock
```

`free(NULL)` is safe. After a successful free the old pointer must not be used (with scribble the memory is filled with `0x55` — easier to catch use-after-free).

---

## 9. `realloc` path

```
realloc(ptr, size)
  lock
  realloc_unlocked
    ptr == NULL     → malloc_unlocked(size)
    size == 0       → free_unlocked(ptr); NULL
    find_block      → none? abort / NULL
    aligned <= old  → split; same ptr          // shrink
    next free enough → merge next; split; same ptr  // grow in place
    else → malloc; memcpy(min); free; new ptr // relocate
  unlock
```

On a failed relocate (`malloc` returned `NULL`) the old block is **not** touched — a standard requirement.

In-place growth only looks at the **right** neighbor: merging with the left would shift the payload.

---

## 10. Threads

One global `pthread_mutex_t g_malloc_mutex`:

- any public heap operation under it;
- `show_alloc_mem*` also locks — the dump is consistent;
- inside `*_unlocked` a second lock is forbidden by design.

This is a simple and correct model (one big lock), not the most parallel: threads serialize on every allocation.

---

## 11. Debugging (`debug.c`)

`debug_init()` reads env once:

| Variable | Effect |
|----------|--------|
| `FT_MALLOC_SCRIBBLE=1` | alloc → `0xAA`, free → `0x55` |
| `FT_MALLOC_VERBOSE=1` | log malloc/free/realloc |
| `FT_MALLOC_ABORT=1` | `abort()` on invalid/double free |
| `FT_MALLOC_STACK=1` | short backtraces in history |
| `FT_MALLOC_NOCOLOR=1` | no ANSI (tests / output) |

History is a ring of 64 `t_alloc_record`. Printing: `debug_print_history` / part of `show_alloc_mem_ex`.

---

## 12. Memory dump

### `show_alloc_mem`

For each zone TINY → SMALL → LARGE prints only **used** blocks:

```
TINY : 0x...
0xA - 0xB : N bytes
Total : T bytes
```

Format: zone type, zone address, used-block ranges, and Total.

### `show_alloc_mem_ex`

Bonus: zone mapping size, `[free]` / `[used]` tags, content hexdump, and history when needed.

Output goes through its own `ft_put*` / colors from `utils.c`, not through the allocator’s `printf` (to avoid recursively calling libc `malloc` under preload — in the project printing is own/libft).

---

## 13. Build and preload

```sh
make          # .so + symlink
make test     # ./tests/run.sh
```

`HOSTTYPE` = `uname -m`_`uname -s`. Flags: `-fPIC -shared -pthread`, linking with `libft.a`.

Preload (the “like a real malloc” test idea):

```sh
# Linux
LD_PRELOAD=./libft_malloc.so ls

# macOS
DYLD_INSERT_LIBRARIES=./libft_malloc.so DYLD_FORCE_FLAT_NAMESPACE=1 ls
```

The dynamic linker resolves `malloc`/`free`/`realloc` symbols to your library before the system one.

---

## 14. End-to-end example

```c
char *a = malloc(32);   // TINY
char *b = malloc(200);  // SMALL
char *c = malloc(4096); // LARGE
free(a);
b = realloc(b, 50);     // shrink in place (split)
free(b);
free(c);                // munmap large zone
show_alloc_mem();
```

What happens inside (simplified):

1. First TINY: no zones → `mmap` a large TINY zone → one free block → split for 32 (align 32) → used + free tail.
2. SMALL: separate list/zone by the same principle.
3. LARGE: its own `mmap`, one occupied block.
4. `free(a)` → free=1 → coalesce with the tail if it is still free → possibly one big free again.
5. `realloc(b, 50)` → aligned ≤ old → split, same pointer.
6. `free(c)` → zone empty → `munmap`.

---

## 15. Invariants (what the code relies on)

1. Payload always at an aligned address; `block->size` is a multiple of 16 (after align/split).
2. Blocks of one zone do not overlap and cover the region after `t_zone` (accounting for headers).
3. `block->free` reflects real state; double free is detected before the list is corrupted again.
4. A user pointer is valid iff `find_block` finds it.
5. While `g_malloc_mutex` is held, the heap structure is not changed by other threads.
6. The single “eternal” TINY/SMALL zone of each type may stay empty — this is not a permanent mapping leak in the bug sense, but a cache; large is not cached that way.

---

## 16. Suggested reading order

1. This file, **§2** — big picture  
2. `includes/ft_malloc.h` + [`structures.md`](structures.md)  
3. `src/size.c` → `block.c` → `zone.c`  
4. `malloc.c` → `free.c` → `realloc.c`  
5. `show_alloc_mem*.c`, `debug.c`, `utils.c`  
6. [`mutex.md`](mutex.md), [`mmap-munmap.md`](mmap-munmap.md)  
7. `tests/run.sh` and the suites

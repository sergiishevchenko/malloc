# mmap and munmap

System calls through which `ft_malloc` obtains memory from the OS and returns it. No libc-`malloc`: only `mmap` / `munmap`.

---

## 1. Why the allocator needs them

The kernel does not hand out “32 bytes for `malloc(32)`”. It works with virtual memory **pages** (often 4096 bytes; on Apple Silicon commonly 16384).

Project scheme:

```
program            ft_malloc              kernel
   │                  │                    │
   │  malloc(32) ────►│                    │
   │                  │  mmap(many KB) ───►│  new region
   │                  │◄── pointer ────────│
   │                  │  carve into blocks │
   │◄── ptr ──────────│                    │
   │  free(ptr) ─────►│  coalesce …        │
   │                  │  munmap (if zone empty) ──►│
```

`mmap` — take a large chunk.  
`munmap` — give the chunk back whole.  
Fine carving — already zone/block logic in `zone.c` / `block.c`.

---

## 2. What mmap is

**mmap** (memory map) maps into the process address space:

- a file (file mapping), or
- anonymous memory (not tied to a file) — like a “raw” buffer from the OS.

On success it returns a pointer to the start of the region. After that it is ordinary memory: you can read/write, pass to functions, build structures on top (`t_zone`, `t_block`).

Header: `<sys/mman.h>`.

```c
void	*mmap(void *addr, size_t length, int prot, int flags, int fd, off_t offset);
```

| Argument | Meaning |
|----------|---------|
| `addr` | Desired address or `NULL` (“choose yourself”) |
| `length` | Region size in bytes |
| `prot` | Page access rights |
| `flags` | Mapping type and behavior |
| `fd` | File descriptor (for anon usually `-1`) |
| `offset` | Offset in the file (for anon — `0`) |

### Return value

| Result | Meaning |
|--------|---------|
| pointer | start of the region |
| `MAP_FAILED` | error (this is `((void *)-1)`, **do not** confuse with `NULL`) |

On error check `errno` (`ENOMEM`, `EINVAL`, …). In the project on `MAP_FAILED` no zone is created; `NULL` goes upward from `malloc`.

### prot — page protection

| Flag | Meaning |
|------|---------|
| `PROT_READ` | read |
| `PROT_WRITE` | write |
| `PROT_EXEC` | execute code |
| `PROT_NONE` | access forbidden |

In `ft_malloc`: `PROT_READ | PROT_WRITE` — heap data, not code.

### flags — how the mapping is set up

| Flag | Meaning |
|------|---------|
| `MAP_PRIVATE` | changes visible only to this process (copy-on-write for files) |
| `MAP_SHARED` | changes are shared (often with a file / other processes) |
| `MAP_ANON` / `MAP_ANONYMOUS` | memory not from a file |
| `MAP_FIXED` | hard at address `addr` (dangerous; not in the project) |

Anonymous + private — the standard way to get a “heap chunk from the kernel”.

The project header has macOS/Linux compatibility:

```c
#ifndef MAP_ANON
# define MAP_ANON MAP_ANONYMOUS
#endif
```

---

## 3. Call in this project

Both TINY/SMALL and LARGE use the same pattern:

```c
zone = (t_zone *)mmap(NULL, size, PROT_READ | PROT_WRITE,
		MAP_ANON | MAP_PRIVATE, -1, 0);
if (zone == MAP_FAILED)
	return (NULL);
```

Field-by-field:

| Parameter | Value in the project | Why |
|-----------|----------------------|-----|
| `addr` | `NULL` | the kernel chooses the address |
| `length` | zone size (page-multiple) | whole mapping for one `t_zone` |
| `prot` | read+write | store metadata and payload |
| `flags` | `MAP_ANON \| MAP_PRIVATE` | anonymous private memory |
| `fd` | `-1` | no file |
| `offset` | `0` | unused for anon |

The pointer is cast to `t_zone *` and the zone header is filled at the start of the region. Blocks follow in the same mapping.

### TINY / SMALL — `create_zone`

1. `zone_size_for(type)` computes size ≥ 100 slots of max payload + headers, rounded up to page size.
2. One `mmap` for the whole zone.
3. Inside — one large free block, then `split`.

### LARGE — `create_large_zone`

1. `total = sizeof(t_zone) + sizeof(t_block) + aligned_size`.
2. `total` is rounded up to a page.
3. One `mmap` for this request; the block is immediately used.

A large `malloc` ≈ almost a direct `mmap` (+ a thin zone/block wrapper).

---

## 4. Pages and length alignment

The kernel accounts for memory in pages. `length` may formally be non-multiple of page size — the kernel will round up — but in the project the zone size is **explicitly** a multiple of `get_page_size()`:

```c
total = ((total + page - 1) / page) * page;
```

So `zone->size` matches what is later passed to `munmap`, and there is no confusion “requested X, system gave Y”.

To learn the page size: `sysconf(_SC_PAGESIZE)` / on Apple — `getpagesize()` (`size.c`).

---

## 5. What munmap is

**munmap** removes a mapping: the region is no longer available to the process.

```c
int	munmap(void *addr, size_t length);
```

| Argument | Meaning |
|----------|---------|
| `addr` | address returned by `mmap` (start of the region) |
| `length` | size of the range being unmapped |

| Return | Meaning |
|--------|---------|
| `0` | success |
| `-1` | error (`errno`) |

After a successful `munmap` any access via old pointers in that range is a **segfault** (use-after-unmap). So before `munmap` the zone must be removed from `g_heap` lists, and nobody should hold pointers into it.

### Partial unmap

POSIX allows `munmap` not of the whole original region, but of a range inside it (with alignment caveats). `ft_malloc` does **not** do that: always `munmap(zone, zone->size)` — the whole zone mapping.

---

## 6. When the project calls munmap

Only from `try_unmap_zone` after `free` / coalesce:

```c
remove_zone(list, zone);
munmap(zone, zone->size);
```

Conditions:

1. The zone is **empty** — all blocks `free`.
2. For TINY/SMALL: this is **not** the only remaining zone of that type (the last one is kept as a cache).
3. For LARGE: an empty zone always goes to `munmap`.

Otherwise memory stays mapped but marked with free blocks — the next `malloc` can take it without a new syscall.

---

## 7. mmap vs brk/sbrk

Classic allocators grew the “program break” via `brk`/`sbrk` — one contiguous heap at the end of the data segment.

| | `brk`/`sbrk` | `mmap` |
|--|--------------|--------|
| Model | one growing edge | many independent regions |
| Return a hole in the middle | hard | `munmap` of a specific chunk |
| Large blocks | awkward | natural |
| Subject / this project | not used | required path |

`ft_malloc` deliberately uses only `mmap`/`munmap`: easier to return LARGE and empty zones to the OS.

---

## 8. Cost of the calls

`mmap` / `munmap` are **syscalls**, more expensive than user-space split/coalesce.

Therefore:

- TINY/SMALL map rarely and large (with room for ≥ 100 allocations);
- small `malloc`/`free` run inside an already mapped zone;
- LARGE maps/unmaps every time — acceptable; requests are rare and large;
- the last empty TINY/SMALL zone is not unmapped, so the kernel is not hit on every “alloc-then-free”.

---

## 9. Errors and edge cases

| Situation | What happens |
|-----------|--------------|
| Out of memory / limit | `mmap` → `MAP_FAILED` → `malloc` returns `NULL` |
| `munmap` with bad addr/length | `-1`, possible accounting corruption; in the project addr is always from its own `mmap`, length = `zone->size` |
| Double `munmap` | UB / error; after unmap the zone pointer must not be used |
| Write after unmap | SIGSEGV |
| Size overflow before mmap | `create_large_zone` checks against `SIZE_MAX` |

On `mmap` failure the project does not specially set `errno` for the `malloc` caller (behavior like many teaching allocators: just `NULL`).

---

## 10. Relation to virtual memory (brief)

`mmap` reserves **virtual** addresses. Physical pages are often given lazily on first write (demand paging). So “mapped 1 MB” ≠ immediately 1 MB of RAM — but limits (`RLIMIT_AS` etc.) and OS overcommit still affect `mmap` success and later page faults.

For understanding the allocator it is enough: a successful `mmap` gave a valid range `[addr, addr+length)`; `munmap` destroyed that range.

---

## 11. Where in the code

| File | Role |
|------|------|
| `src/zone.c` → `create_zone` | `mmap` for TINY/SMALL |
| `src/zone.c` → `create_large_zone` | `mmap` for LARGE |
| `src/zone.c` → `try_unmap_zone` | `munmap` of empty zones |
| `src/size.c` → `get_page_size` / `zone_size_for` | page size and mapping length |
| `includes/ft_malloc.h` | `#include <sys/mman.h>`, `MAP_ANON` |

Public `malloc`/`free` do not call the syscalls themselves — only through zone create/destroy.

---

## 12. Cheat sheet

```c
/* take */
ptr = mmap(NULL, len, PROT_READ | PROT_WRITE,
    MAP_ANON | MAP_PRIVATE, -1, 0);
if (ptr == MAP_FAILED) /* error */

/* give back */
munmap(ptr, len);   /* ptr — same address, len — same size */
```

In `ft_malloc`: one mapping = one `t_zone`; `mmap` when existing zones lack space (or immediately for LARGE); `munmap` when a zone is empty and is not held as the sole TINY/SMALL cache.

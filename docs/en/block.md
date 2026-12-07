# Block (`t_block`) in ft_malloc

Document about the block layout: what lives in memory, how the header relates to the user pointer, and how each function in `src/block.c` works.  
Related docs: [`structures.md`](structures.md), [`zone.md`](zone.md), [`debug.md`](debug.md), [`malloc.md`](malloc.md), [`free.md`](free.md), [`realloc.md`](realloc.md), [`how-it-works.md`](how-it-works.md).

---

## 0. One-picture map

```
                         ┌─────────────────────────────────────┐
                         │              g_heap                 │
                         │  tiny ──► small ──► large ──► debug │
                         └──────┬──────────┬──────────┬────────┘
                                │          │          │
                    ┌───────────▼──┐  ┌────▼────┐  ┌──▼──────┐
                    │  TINY zones  │  │  SMALL  │  │  LARGE  │
                    └───────┬──────┘  └────┬────┘  └────┬────┘
                            │              │            │
                            ▼              ▼            ▼
              ┌──────────────────────────────┐   one mmap = one zone
              │           t_zone             │
              │  size | type | blocks | next │
              └──────────────┬───────────────┘
                             │ blocks
                             ▼
        ┌──────────┐   next   ┌──────────┐   next   ┌──────────┐
        │ t_block A│ ───────► │ t_block B│ ───────► │ t_block C│
        │  header  │ ◄─────── │  header  │ ◄─────── │  header  │
        └────┬─────┘   prev   └────┬─────┘   prev   └────┬─────┘
             │                     │                     │
             ▼ payload             ▼                     ▼
        ┌─────────┐           ┌─────────┐           ┌─────────┐
        │  user   │           │  data   │           │  data   │
        │  data   │ ← malloc  │         │           │         │
        └─────────┘           └─────────┘           └─────────┘
```

```mermaid
flowchart TB
  subgraph HEAP["g_heap"]
    T[tiny]
    S[small]
    L[large]
  end
  T --> ZA[Zone A]
  T --> ZB[Zone B]
  ZA --> BA[Block A]
  BA --> BB[Block B]
  BA -.payload.-> PA["ptr = malloc(...)"]
```

---

## 1. Why a block is needed

The OS via `mmap` hands back a **large** chunk of memory (a zone). The allocator needs to carve it into smaller pieces for requests like `malloc(32)`, `malloc(64)`, etc.

```
OS (mmap)                         allocator                        program
─────────                         ─────────                        ───────
  one large page           →    cut into blocks         →     malloc(32)
  [======== ZONE ========]      [H|32][H|64][H|free…]         gets ptr
```

A **block** is the smallest accounting unit inside a zone:

- a metadata header (`t_block`) — size, free or not, neighbors;
- immediately after it — the **payload** (bytes the program sees).

The user never gets a pointer to the header. `malloc` returns the address **right after** `t_block`.

---

## 2. The `t_block` structure

```c
typedef struct s_block
{
	size_t			size;   /* payload size in bytes */
	size_t			free;   /* 1 = free, 0 = used */
	struct s_block	*next;  /* next block in the zone */
	struct s_block	*prev;  /* previous block in the zone */
}	t_block;
```

### Field layout inside the header (32 bytes on LP64)

```
 offset:  0        8        16       24       32
          ├────────┼────────┼────────┼────────┤
          │ size   │ free   │ next*  │ prev*  │
          │ 8 bytes│ 8 bytes│ 8 bytes│ 8 bytes│
          └────────┴────────┴────────┴────────┘
           sizeof(t_block) = 32
```

| Field  | Meaning |
|--------|---------|
| `size` | How many **data** bytes after the header (not including `t_block` itself). Already aligned to `ALIGNMENT` (16). |
| `free` | Occupancy flag. Type `size_t`, not `int`, so the structure alignment is more predictable. |
| `next` | Right neighbor in the doubly linked list of blocks in this zone. |
| `prev` | Left neighbor. Needed so leftward coalesce is O(1). |

```
Free:          free = 1     ████░░░░  (can be handed out)
Used:          free = 0     ████████  (user writes here)
```

---

## 3. Layout in memory

### 3.1. One block — zoomed in

```
address:   0x1000                         0x1020              0x1020+size
           ┌──────────────────────────────┬───────────────────┐
           │  t_block (header, 32 bytes)  │  payload          │
           │                              │                   │
           │  size=N                      │  program bytes    │
           │  free=0/1                    │                   │
           │  next ─────────────────┐     │                   │
           │  prev ──► ...          │     │                   │
           └────────────────────────┼─────┴───────────────────┘
           ↑                        │      ↑
         block                      │    ptr = block_to_ptr(block)
                                    │    ← this is what malloc returns
                                    ▼
                              next t_block
```

### 3.2. Several blocks in a zone (linear in RAM)

```
addresses grow ──────────────────────────────────────────────────────────►

┌─────────┬──────────┬─────────┬──────────┬─────────┬──────────┬────────┐
│ t_zone  │ header A │ pay A   │ header B │ pay B   │ header C │ pay C  │
│         │          │         │          │         │          │        │
└─────────┴──────────┴─────────┴──────────┴─────────┴──────────┴────────┘
     │         ▲                    ▲                    ▲
     │         │                    │                    │
     └─────────┘ zone->blocks       │                    │
                                    │                    │
          A.next ───────────────────┘                    │
          B.next ────────────────────────────────────────┘
          B.prev ──► A          C.prev ──► B
```

The same thing as a doubly linked list:

```
zone->blocks
     │
     ▼
  ┌─────┐   next    ┌─────┐   next    ┌─────┐
  │  A  │ ────────► │  B  │ ────────► │  C  │ ──► NULL
  │USED │ ◄──────── │FREE │ ◄──────── │USED │
  └─────┘   prev    └─────┘   prev    └─────┘
   size=32           size=64           size=16
```

Important:

- blocks sit **contiguously** in one `mmap` region;
- the `next`/`prev` list describes the same order as addresses;
- there is **no** gap between payload A and header B.

### 3.3. Zone at creation → after a couple of mallocs

```
CREATION (create_zone)
═══════════════════════════════════════════════════════════
[ t_zone ][████████████ FREE, size = almost the whole zone █████]
             one huge free block


AFTER malloc(32) + malloc(64)
═══════════════════════════════════════════════════════════
[ t_zone ][H|32 USED][H|64 USED][H|████ FREE remainder ████]
             ▲          ▲          ▲
          split #1   split #2   what is left
```

```mermaid
flowchart LR
  subgraph before["After create_zone"]
    Z1[t_zone] --- F1["one FREE block"]
  end
  subgraph after["After 2× malloc"]
    Z2[t_zone] --- U1[USED 32] --- U2[USED 64] --- F2[FREE tail]
  end
  before -->|"split_block"| after
```

---

## 4. Two pointers: `block` and `ptr`

```
        block_to_ptr (+ sizeof(t_block))
     ─────────────────────────────────────►

  block                               ptr
  0x1000                             0x1020
    │                                  │
    ▼                                  ▼
  ┌─────────────┬──────────────────────────┐
  │   header    │         payload          │
  └─────────────┴──────────────────────────┘

     ◄─────────────────────────────────────
        ptr_to_block (− sizeof(t_block))
```

| Name | Type | Points to | Who uses it |
|------|------|-----------|-------------|
| `block` | `t_block *` | the header | the allocator |
| `ptr` | `void *` | the payload | the program (`char *s = malloc(...)`) |

### 4.1. `block_to_ptr` — from header to data

```c
void	*block_to_ptr(t_block *block)
{
	return ((void *)(block + 1));
}
```

`block + 1` is **not** “plus one byte”. In C it means `+ sizeof(t_block)`.

```
     block                    block + 1
     0x1000                     0x1020
       │                          │
       ▼                          ▼
     ┌────────────┬── 32 bytes ──┼────────────────┐
     │  t_block   │              │    payload     │
     └────────────┴──────────────┴────────────────┘

     block + 1  =  0x1000 + 32  =  0x1020
```

| Step | Expression | Value |
|------|------------|-------|
| input | `block` | `0x1000` |
| addition | `block + 1` | `0x1020` |
| return | `(void *)…` | `0x1020` — handed to the user |

### 4.2. `ptr_to_block` — from data to header

```c
t_block	*ptr_to_block(void *ptr)
{
	return (((t_block *)ptr) - 1);
}
```

```
              ptr − 1                   ptr
              0x1000                   0x1020
                │                        │
                ▼                        ▼
              ┌────────────┬─────────────┴────────────────┐
              │  t_block   │           payload            │
              └────────────┴──────────────────────────────┘

              (t_block *)0x1020 - 1  =  0x1000
```

| Step | Expression | Value |
|------|------------|-------|
| input | `ptr` | `0x1020` |
| cast | `(t_block *)ptr` | same address, different type |
| subtraction | `… - 1` | `0x1000` |
| return | header | `0x1000` |

This is **not yet a check**. Any garbage `ptr` can be shifted by `-1`. Real validation is in `find_block`.

---

## 5. Block lifecycle

```
                    ┌──────────────┐
                    │ create_zone  │
                    │ 1 large      │
                    │ FREE block   │
                    └──────┬───────┘
                           │
              malloc       ▼
           ┌───────────────────────────────┐
           │ find_free_block               │
           │        ↓                      │
           │ split_block                   │
           │        ↓                      │
           │ free = 0                      │
           │        ↓                      │
           │ block_to_ptr  ──► hand out ptr│
           └───────────────┬───────────────┘
                           │
              free         ▼
           ┌───────────────────────────────┐
           │ find_block (validation)       │
           │        ↓                      │
           │ free = 1                      │
           │        ↓                      │
           │ coalesce_block                │
           │        ↓                      │
           │ try_unmap_zone?               │
           └───────────────┬───────────────┘
                           │
              realloc      ▼
           ┌───────────────────────────────┐
           │ shrink: split                 │
           │ grow: eat next                │
           │ else: malloc+copy+free        │
           └───────────────────────────────┘
```

```mermaid
stateDiagram-v2
  [*] --> FreeBig: create_zone
  FreeBig --> Used: malloc / split
  Used --> Free: free
  Free --> FreeBig: coalesce with neighbors
  Used --> Used: in-place realloc
  Used --> UsedNew: realloc via new malloc
  FreeBig --> [*]: munmap zone
  Free --> [*]: munmap zone
```

---

## 6. `block.c` functions one by one

Links inside the file:

```
                    ┌──────────────────┐
                    │  block_to_ptr    │◄──────────────┐
                    │  ptr_to_block    │               │
                    └────────┬─────────┘               │
                             │                         │
         ┌───────────────────┼───────────────────┐     │
         ▼                   ▼                   ▼     │
┌─────────────────┐  ┌──────────────┐  ┌──────────────────────┐
│ find_free_block │  │ split_block  │  │ coalesce_block       │
│ (first-fit)     │─►│ (carve)      │  │ (merge free)         │
└─────────────────┘  └──────────────┘  └──────────────────────┘

┌─────────────────┐  ┌──────────────────┐  ┌─────────────────┐
│ block_in_zone   │─►│ validate_in_zone │─►│ find_block      │
│ (in range?)     │  │ (3 checks)       │  │ (free/realloc)  │
└────────┬────────┘  └──────────────────┘  └─────────────────┘
         │
         └──────────► find_zone_for_block  (for munmap)
```

---

### 6.1. `find_free_block` — first-fit

```c
t_block	*find_free_block(t_zone *zone, size_t size);
```

Walks left to right, takes the **first** block with `free == 1` and `size >=` needed.

```
Request: size = 32

  BlockA          BlockB            BlockC
 ┌──────────┐   ┌──────────┐     ┌──────────┐
 │ USED 64  │──►│ FREE 128 │──►  │ FREE 16  │
 │ free=0   │   │ free=1   │     │ free=1   │
 └──────────┘   └────▲─────┘     └──────────┘
  skip               │             skip
  (used)             │             (16 < 32)
                     │
              RETURN THIS
              (first suitable)
```

Why not C? C has `size=16 < 32`. Strategy is **first-fit**, not best-fit.  
If nobody fits → `NULL` → `malloc` will create a new zone.

---

### 6.2. `split_block` — cut a large block

```c
t_block	*split_block(t_block *block, size_t size);
```

Condition “can split”:

```
block->size >= size + sizeof(t_block) + ALIGNMENT
              └─────┬─────┘ └───┬───┘ └───┬───┘
                 request    new       minimum
                            header    useful
                                      bytes
```

#### Before / after on a diagram

```
BEFORE:  split_block(block, 32),  block->size = 200
═══════════════════════════════════════════════════════════

0x1000                                              0x1000+32+200
  ┌────────┬──────────────────────────────────────────────┐
  │ header │██████████ FREE payload 200 ██████████████████│
  │ size=  │                                              │
  │  200   │                                              │
  └────────┴──────────────────────────────────────────────┘
  ↑ block


AFTER:
═══════════════════════════════════════════════════════════

0x1000        0x1020        0x1040
  ┌────────┬────────┬────────┬────────────────────────────┐
  │ header │ pay 32 │ header │████ FREE payload 136 ██████│
  │ size=  │        │ size=  │                            │
  │  32    │        │  136   │                            │
  └────────┴────────┴────────┴────────────────────────────┘
  ↑ block            ↑ new_block
  next ─────────────►│
                     prev ──► block
```

Numbers:

```
remaining = 200 - 32 - 32 = 136
new_block = (char *)block_to_ptr(block) + 32
          = 0x1020 + 32
          = 0x1040
```

Pointer list after split:

```
        next                    next
  block ─────► new_block ─────► (old block->next or NULL)
        ◄─────
        prev
```

After split, `malloc` sets `block->free = 0`. If space is too tight — leave the list alone.

```mermaid
flowchart LR
  A["FREE 200"] -->|"split(32)"| B["USED 32"]
  B --> C["FREE 136"]
```

---

### 6.3. `coalesce_block` — merge adjacent free blocks

```c
t_block	*coalesce_block(t_block *block);
```

Order: first **right** (`next`), then **left** (`prev`).

#### Merge right

```
BEFORE (just freed middle B):
══════════════════════════════════════════════════

  A USED 32        B FREE 64         C FREE 16
 ┌──────────┐    ┌──────────┐     ┌──────────┐
 │████████  │───►│░░░░░░░░  │────►│░░░░░░░░  │
 └──────────┘    └────▲─────┘     └──────────┘
                      │
                   block


after: B eats C
══════════════════════════════════════════════════

  size_B = 64 + sizeof(t_block) + 16 = 112

  A USED 32        B FREE 112
 ┌──────────┐    ┌────────────────────┐
 │████████  │───►│░░░░░░░░░░░░░░░░░░  │──► NULL
 └──────────┘    └────────────────────┘
```

#### Merge left

```
BEFORE:
══════════════════════════════════════════════════

  A FREE 32        B FREE 64         C USED 16
 ┌──────────┐    ┌──────────┐     ┌──────────┐
 │░░░░░░░░  │───►│░░░░░░░░  │────►│████████  │
 └──────────┘    └────▲─────┘     └──────────┘
                      │
                   block


after: A eats B
══════════════════════════════════════════════════

  size_A = 32 + sizeof(t_block) + 64 = 128

  A FREE 128                       C USED 16
 ┌────────────────────┐         ┌──────────┐
 │░░░░░░░░░░░░░░░░░░  │────────►│████████  │
 └────────────────────┘         └──────────┘
  ↑ return A
```

#### Full merge of both neighbors

```
  FREE     →   FREE(us)   →   FREE
    │             │             │
    └─────────────┴─────────────┘
                  ▼
            one large FREE
```

Without coalesce the heap turns into crumbs (external fragmentation).

---

### 6.4. `block_in_zone` — address inside mmap?

```c
int	block_in_zone(t_zone *zone, t_block *block);
```

```
zone @ 0x1000                    zone + zone->size
  │                                      │
  ▼                                      ▼
  ┌──────────────────────────────────────┐
  │############ ZONE MEMORY #############│
  │                                      │
  │   start ≤ addr < end  →  return 1    │
  │   otherwise           →  return 0    │
  └──────────────────────────────────────┘
         ▲
         │ addr = block
```

Range only, **not** the linked list.  
“Yes” ≠ “this is a real header”.

---

### 6.5. `find_zone_for_block` — who owns the block?

```
g_heap
  ├── tiny  ──► Zone1 ──► Zone2 ──► NULL     ◄─ i=0
  ├── small ──► Zone3 ──► NULL               ◄─ i=1
  └── large ──► Zone4 ──► NULL               ◄─ i=2
                  │
                  └── for each: block_in_zone?
                                  yes → return zone
```

```mermaid
flowchart TD
  Start[block] --> T{in tiny zones?}
  T -->|yes| RT[return zone]
  T -->|no| S{in small zones?}
  S -->|yes| RS[return zone]
  S -->|no| L{in large zones?}
  L -->|yes| RL[return zone]
  L -->|no| N[return NULL]
```

Needed after `free`, to know which zone to tentatively `munmap`.

---

### 6.6. `validate_in_zone` — three filters

```
                    ptr + block + zone
                            │
                            ▼
              ┌─────────────────────────┐
              │ 1. block_in_zone ?      │
              │    address in mmap zone │
              └───────────┬─────────────┘
                      no │ │ yes
                         ▼ ▼
              ┌─────────────────────────┐
              │ 2. block_to_ptr == ptr? │
              │    not mid-payload      │
              └───────────┬─────────────┘
                      no │ │ yes
                         ▼ ▼
              ┌─────────────────────────┐
              │ 3. in zone->blocks?     │
              │    real header          │
              └───────────┬─────────────┘
                      no │ │ yes
                         ▼ ▼
                      NULL   return block
```

What gets rejected:

```
  ✗ ptr from the stack / a foreign mmap
  ✗ ptr into the middle of payload:  [H|....X....]  X ≠ start
  ✗ random bytes that look like a header address
```

---

### 6.7. `find_block` — main validation entry

```c
t_block	*find_block(void *ptr);
```

```
ptr ──► NULL? ──yes──► return NULL
         │no
         ▼
   ptr_to_block  ──► candidate header
         │
         ▼
   ┌─────────────────────────────────────┐
   │ for i in {tiny, small, large}:      │
   │   for zone in list:                 │
   │     found = validate_in_zone(...)   │
   │     if found → return found         │
   └─────────────────────────────────────┘
         │
         ▼
   return NULL   (invalid free / realloc)
```

#### Success with numbers

```
ptr = 0x10010020

        ZoneA @ 0x10010000
        ┌─────────┬──────────┬────────────────┐
        │ t_zone  │ header   │ payload        │
        │         │ 0x1001…  │ 0x10010020     │
        └─────────┴──────────┴────────▲───────┘
                     ▲                │
                   block             ptr
```

| Step | Variable | Value |
|------|----------|-------|
| input | `ptr` | `0x10010020` |
| `ptr_to_block` | `block` | `0x10010000` |
| `i = 0` | TINY | ZoneA |
| `validate_in_zone` | `found` | `0x10010000` |
| return | | **success** |

#### Block in the second zone

```
tiny:  ZoneA ──► ZoneB ──► NULL
                ptr in ZoneB

  ZoneA: validate → NULL (miss)
  ZoneB: validate → block  → return
```

#### Garbage

```
find_block(0xDEADBEEF)
       │
       ▼
  block = 0xDEADBED0
       │
       ▼
  all zones: NULL ──► return NULL
```

---

## 7. Who calls whom from outside

### `malloc` (TINY/SMALL)

```
  alloc_in_zone(size)
         │
         ▼
  ┌──────────────────┐
  │ find_free_block  │──── NULL ──► create_zone + search again
  └────────┬─────────┘
           │ block
           ▼
  ┌──────────────────┐
  │ split_block      │
  └────────┬─────────┘
           ▼
     free = 0
           ▼
  ┌──────────────────┐
  │ block_to_ptr     │──► return ptr to user
  └──────────────────┘
```

### `free`

```
  free(ptr)
      │
      ▼
  find_block ──NULL──► invalid free
      │
      ▼
  free = 1
      │
      ▼
  find_zone_for_block
      │
      ▼
  coalesce_block
      │
      ▼
  try_unmap_zone   (zone.c)
```

### `realloc`

```
                 find_block(ptr)
                       │
         ┌─────────────┼─────────────────┐
         ▼             ▼                 ▼
   size smaller   room on the right   otherwise
   split          eat next            malloc
   same ptr       + split             + memcpy
                                      + free
```

---

## 8. Invariants (useful at defense)

1. Payload starts immediately after `t_block`: `ptr == (void *)(block + 1)`.
2. `block->size` is payload only, **without** the header size.
3. Neighboring blocks in the list are also neighbors in addresses (after split/coalesce).
4. `free`/`realloc` do **not** trust a raw `ptr - 1`: only the result of `find_block`.
5. Split does not create a remainder smaller than `sizeof(t_block) + ALIGNMENT`.
6. Coalesce is only called on a block already marked `free = 1`.

---

## 9. In one sentence

> `t_block` is the header in front of user data; `block.c` can convert addresses, find free blocks first-fit, split and merge blocks, and strictly check that a pointer from `free`/`realloc` belongs to our heap.

---

## 10. Function cheat sheet

| Function | Input | Output | Role |
|----------|-------|--------|------|
| `block_to_ptr` | `t_block *` | `void *` | header → payload |
| `ptr_to_block` | `void *` | `t_block *` | payload → header (no check) |
| `find_free_block` | zone, size | block / NULL | first-fit |
| `split_block` | block, size | same block | cut the tail into a new free |
| `coalesce_block` | free block | (possibly another) free block | merge neighbors |
| `block_in_zone` | zone, block | 0/1 | address in mmap range |
| `find_zone_for_block` | block | zone / NULL | owner for unmap |
| `validate_in_zone` | zone, block, ptr | block / NULL | triple check (static) |
| `find_block` | ptr | block / NULL | is the pointer legitimate |

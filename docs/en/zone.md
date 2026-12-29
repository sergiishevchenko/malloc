# Zone (`t_zone`) in ft_malloc

Document about zones: what a zone is, TINY/SMALL/LARGE, how size is computed, creation via `mmap`, lists, unmap.  
Code: `src/zone.c`, sizes — `src/size.c`.  
Related docs: [`structures.md`](structures.md), [`block.md`](block.md), [`mmap-munmap.md`](mmap-munmap.md), [`malloc.md`](malloc.md), [`free.md`](free.md), [`how-it-works.md`](how-it-works.md).

---

## 0. One-picture map

```
                         ┌─────────────────────────────────────┐
                         │              g_heap                 │
                         │  tiny ●    small ●    large ●       │
                         └────┬──────────┬──────────┬──────────┘
                              │          │          │
              ┌───────────────▼──┐  ┌────▼────┐  ┌──▼──────────┐
              │  TINY list       │  │ SMALL   │  │ LARGE list  │
              │  Zone ↔ Zone …   │  │ Zone …  │  │ Zone ↔ …    │
              └────────┬─────────┘  └────┬────┘  └──────┬──────┘
                       │                 │              │
                       ▼                 ▼              ▼
         one mmap = one t_zone                   usually 1 block
   ┌──────────────────────────────────────┐
   │ t_zone | t_block | payload | t_block…│
   └──────────────────────────────────────┘
```

```mermaid
flowchart TB
  subgraph HEAP["g_heap"]
    T[tiny]
    S[small]
    L[large]
  end
  T --> ZT1[TINY zone]
  T --> ZT2[TINY zone]
  S --> ZS1[SMALL zone]
  L --> ZL1["LARGE zone = 1 alloc"]
  ZT1 --> B["blocks: H|pay | H|pay | FREE…"]
```

---

## 1. Why a zone is needed

The kernel via `mmap` hands back **pages** (usually 4K), not “32 bytes”.  
A zone is one such region plus a `t_zone` header at the start.

| Level | Unit | Who creates it |
|-------|------|----------------|
| OS | pages | `mmap` / `munmap` |
| Allocator | **zone** | `create_zone` / `create_large_zone` |
| Allocator | block | `split` / `coalesce` inside the zone |
| Program | `void *` | `malloc` |

```
program            ft_malloc                 kernel
   │                  │                        │
   │ malloc(32) ─────►│ no room in TINY?       │
   │                  │ create_zone(TINY)      │
   │                  │ mmap(many KB) ────────►│
   │                  │◄── region ─────────────│
   │                  │ init 1 FREE block      │
   │                  │ split → hand out ptr   │
   │◄── ptr ──────────│                        │
```

---

## 2. The `t_zone` structure

```c
typedef struct s_zone
{
	size_t			size;    /* full size of the mmap region */
	t_zone_type		type;    /* TINY / SMALL / LARGE */
	t_block			*blocks; /* head of the block list */
	struct s_zone	*next;   /* next zone of the same type */
}	t_zone;
```

### Fields in memory

```
 zone @ 0x1000
 ┌────────┬────────┬──────────┬────────┐
 │ size   │ type   │ blocks*  │ next*  │  ← sizeof(t_zone)
 └────────┴────────┴────┬─────┴────────┘
                        │
                        ▼ usually zone + 1
                 ┌──────────┬─────────────┐
                 │ t_block  │  payload…   │
                 └──────────┴─────────────┘
```

| Field    | Meaning |
|----------|---------|
| `size`   | Entire mapping (zone header + all blocks), multiple of page size |
| `type`   | Which `g_heap` list the zone belongs to |
| `blocks` | First `t_block`; almost always `(t_block *)(zone + 1)` |
| `next`   | Next zone of the **same** type; list sorted by ascending address |

---

## 3. Three zone types

```
request size (after align)
─────────────────────────────────────────────────────────►
0          128              1024                    …
│◄ TINY ►│◄── SMALL ──►│◄────── LARGE ──────────────►│
 ZONE_TINY   ZONE_SMALL         ZONE_LARGE
 ≤ TINY_MAX  ≤ SMALL_MAX        > SMALL_MAX
```

| Type | Condition | Policy |
|------|-----------|--------|
| `ZONE_TINY` | `size ≤ 128` | Shared zone for ≥100 allocations of max size |
| `ZONE_SMALL` | `size ≤ 1024` | Same for medium |
| `ZONE_LARGE` | `size > 1024` | **Separate** `mmap` for each request |

Selection: `zone_type_for_size()` in `size.c`.

```mermaid
flowchart LR
  N[aligned size] --> A{≤ 128?}
  A -->|yes| T[TINY]
  A -->|no| B{≤ 1024?}
  B -->|yes| S[SMALL]
  B -->|no| L[LARGE]
```

---

## 4. Zone layout in RAM

### 4.1. TINY / SMALL

```
address grows ─────────────────────────────────────────────────────►

┌──────────┬─────────┬────────┬─────────┬────────┬─────────────────┐
│ t_zone   │ header  │ pay A  │ header  │ pay B  │ FREE remainder  │
│ header   │   A     │        │   B     │        │                 │
└──────────┴─────────┴────────┴─────────┴────────┴─────────────────┘
 ↑                    ↑
 zone                 zone->blocks (= zone + 1 at creation)

entire rectangle = zone->size bytes from mmap
```

At **creation** — one huge FREE:

```
[ t_zone ][████████████████ FREE, almost the whole zone ████████████████]
```

After a couple of `malloc`s:

```
[ t_zone ][H|USED][H|USED][████████ FREE tail ████████]
```

### 4.2. LARGE

```
┌──────────┬─────────┬──────────────────────────────┐
│ t_zone   │ header  │ payload (exactly for the     │
│          │ free=0  │ request, aligned) + padding  │
│          │ already │ up to a page multiple        │
│          │ used    │                              │
└──────────┴─────────┴──────────────────────────────┘
 one block for the whole zone; after free → almost always munmap
```

---

## 5. How zone size is computed (`zone_size_for`)

Only for TINY/SMALL (LARGE is computed by `create_large_zone` itself).

```c
slot   = sizeof(t_block) + max_payload;   // TINY: 32+128, SMALL: 32+1024
needed = sizeof(t_zone) + MIN_ALLOCATIONS * slot;  // ≥ 100 slots
return round_up(needed, page_size);
```

```
          sizeof(t_zone)
               │
               ▼
┌──────┬──── slot ────┬──── slot ────┬ ··· ×100 ··· ┐
│ zone │ H + max_pay  │ H + max_pay  │              │
└──────┴──────────────┴──────────────┴──────────────┘
 │◄──────────── needed ────────────────────────────►│
 │◄──────────── round up to page ──────────────────►│  = zone->size
```

Why ≥100: the design requires that a TINY/SMALL zone hold at least a hundred allocations of the maximum size for that type.

Rounding to page:

```
page = 4096
needed = 10000
total  = ((10000 + 4095) / 4096) * 4096 = 12288
```

---

## 6. `zone.c` functions one by one

```
creation:   init_zone_block ← create_zone
            create_large_zone  (own path)
list:       push_zone / remove_zone   (sorted by address)
release:    zone_is_empty → try_unmap_zone → munmap
sizes:      zone_size_for / zone_type_for_size  (size.c)
```

---

### 6.1. `init_zone_block` (static) — first FREE for the whole zone

```c
block = (t_block *)(zone + 1);
block->size = zone->size - sizeof(t_zone) - sizeof(t_block);
block->free = 1;
block->next = block->prev = NULL;
zone->blocks = block;
```

```
BEFORE init: [ t_zone |??????????????????????????????]
AFTER:       [ t_zone | header FREE |████ payload ████]
                        ↑
                   zone->blocks
                   size = zone->size - hdr_zone - hdr_block
```

Numeric example (`zone->size = 12288`, headers of 32 each):

```
block->size = 12288 - 32 - 32 = 12224
```

---

### 6.2. `create_zone` — TINY/SMALL

```
create_zone(ZONE_TINY)
       │
       ▼
 zone_size_for(TINY)  →  e.g. 12288
       │
       ▼
 mmap(NULL, 12288, READ|WRITE, ANON|PRIVATE, -1, 0)
       │
       ├─ MAP_FAILED → return NULL
       │
       ▼
 zone->size / type / next = …
 init_zone_block(zone)
 return zone
```

```
result:
┌─────────────────────────────────────────────┐
│ mmap region 12288 bytes                     │
│ ┌──────┬──────────────────────────────────┐ │
│ │ zone │ one FREE block of ~12224 payload │ │
│ └──────┴──────────────────────────────────┘ │
└─────────────────────────────────────────────┘
 not yet in g_heap — push_zone is done by malloc
```

---

### 6.3. `create_large_zone` — for a concrete size

```
size = align_size(size)
headers = sizeof(t_zone) + sizeof(t_block)
total = headers + size
total = round_up(total, page)

mmap(total)
block immediately:
  free = 0          ← already used
  size = aligned    ← exactly for the request (not “the whole page tail”)
```

```
requested 2000 → align 2000 (already multiple of 16)
headers = 64
raw total = 2064
page 4096 → total = 4096

┌────────┬────────┬────────────┬─────────────┐
│ t_zone │ t_block│ payload    │  padding    │
│        │ size=  │ 2000 bytes │ up to 4096  │
│        │ 2000   │ free=0     │ (not in size)│
└────────┴────────┴────────────┴─────────────┘
 │◄──────────── zone->size = 4096 ──────────►│
```

Page padding is **not** counted as a free block — LARGE always has one block. On `free` the zone is empty → `munmap` of the whole region.

Overflow guard: if `size > SIZE_MAX - headers - page` → `NULL`.

---

### 6.4. `push_zone` — insert by address

The zone list is **sorted ascending** by `(uintptr_t)zone`.  
Needed for stable `show_alloc_mem` and predictable traversal.

```
BEFORE: head → Zone@0x3000 → Zone@0x5000 → NULL
push Zone@0x4000

AFTER:  head → 0x3000 → 0x4000 → 0x5000 → NULL
```

Algorithm:

```
if list is empty OR zone < head:
    zone->next = head
    head = zone
else:
    walk while cur < zone
    insert between prev and cur
```

```
addresses:  0x3000      0x4000      0x5000
              │           │           │
            ZoneA  ──►  NEW   ──►  ZoneB
              │                       │
            prev                    cur
```

---

### 6.5. `remove_zone` — drop from the list

Ordinary removal from a singly linked list:

```
BEFORE: head → A → B → C → NULL
remove B

AFTER:  head → A → C → NULL
```

If removing the head: `*list = zone->next`.  
Does **not** free the memory itself — that is done by `munmap` in `try_unmap_zone`.

---

### 6.6. `zone_is_empty` — are all blocks free?

```
blocks → [USED] → [FREE] → …    → return 0 (not empty)
blocks → [FREE] → [FREE] → …    → return 1 (empty)
blocks == NULL                  → return 1
```

```
  ┌─────┐   ┌─────┐   ┌─────┐
  │FREE │──►│FREE │──►│FREE │──► NULL     zone_is_empty = 1
  └─────┘   └─────┘   └─────┘

  ┌─────┐   ┌─────┐
  │USED │──►│FREE │──► NULL               zone_is_empty = 0
  └─────┘   └─────┘
```

---

### 6.7. `try_unmap_zone` — return pages to the OS

```
try_unmap_zone(zone)
       │
       ▼
 pick list: tiny / small / large by zone->type
       │
       ▼
 zone_is_empty? ──no──► return (nothing)
       │yes
       ▼
 TINY/SMALL and this is the ONLY zone in the list?
       │
       ├─ yes ──► return (cache: keep the last zone)
       │
       └─ no / LARGE ──► remove_zone + munmap(zone, zone->size)
```

```
“Last TINY/SMALL stays alive” policy:

  tiny → ZoneA → NULL     and ZoneA empty
         ^^^^^^
         do not unmap — next malloc(32) without a new mmap

  tiny → ZoneA → ZoneB → NULL,  ZoneB empty
         unmap ZoneB OK

  large → any empty → always unmap
```

```mermaid
flowchart TD
  Start[try_unmap_zone] --> Empty{zone_is_empty?}
  Empty -->|no| Stop1[return]
  Empty -->|yes| Last{"TINY/SMALL and the only one?"}
  Last -->|yes| Stop2[keep as cache]
  Last -->|no| Unmap[remove_zone + munmap]
```

Why the cache: otherwise every small `malloc`+`free` would thrash `mmap`/`munmap`.

---

## 7. Who calls whom from outside

### `malloc` TINY/SMALL

```
alloc_in_zone
  │
  ├─ walk existing zones: find_free_block
  │     found → split → return
  │
  └─ not found:
        create_zone(type)
        push_zone(list, zone)
        find_free_block → split → return
```

### `malloc` LARGE

```
alloc_large
  create_large_zone(size)
  push_zone(&g_heap.large, zone)
  block_to_ptr(zone->blocks)
```

### `free`

```
find_block → coalesce → find_zone_for_block
                              │
                              ▼
                       try_unmap_zone
```

---

## 8. Zone vs block (cheat sheet)

| | Zone | Block |
|--|------|-------|
| Structure | `t_zone` | `t_block` |
| Where memory comes from | `mmap` | inside the zone |
| How many | few (lists) | many |
| Analogy | “arena” / chunk from OS | “cell” for one malloc |
| File | `zone.c` | `block.c` |

```
ZONE = container          BLOCK = contents
[======== mmap ========]
[ zone | block | block ]
         └─── we split and merge
```

---

## 9. Invariants

1. `zone->blocks` points inside `[zone, zone+zone->size)`.
2. The first block at TINY/SMALL creation is `(t_block *)(zone + 1)`.
3. The `tiny`/`small`/`large` lists are sorted by zone address.
4. LARGE: exactly one block, already `free = 0` at creation.
5. The last remaining TINY/SMALL zone is not `munmap`’d, even if empty.
6. `zone->size` is always a multiple of page size.

---

## 10. In one sentence

> A zone is one `mmap` region with a `t_zone` header; TINY/SMALL are carved into many blocks and reused, LARGE = one request / one mapping, and `try_unmap_zone` returns empty zones to the OS (except the last small one kept as a cache).

---

## 11. Function cheat sheet

| Function | Role |
|----------|------|
| `init_zone_block` | First FREE block over the whole usable area (static) |
| `create_zone` | `mmap` TINY/SMALL + init |
| `create_large_zone` | `mmap` for a concrete size, block already USED |
| `push_zone` | Insert into the list by address |
| `remove_zone` | Remove from the list (without munmap) |
| `zone_is_empty` | Are all blocks free? |
| `try_unmap_zone` | If empty (and not the only TINY/SMALL) → remove + munmap |
| `zone_size_for` | TINY/SMALL zone size (`size.c`) |
| `zone_type_for_size` | TINY/SMALL/LARGE by size (`size.c`) |

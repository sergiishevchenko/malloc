# Debugging (`debug`) in ft_malloc

Document about the bonus debug layer: env flags, scribble, verbose, abort, allocation history and stack.  
Code: `src/debug.c`, types — `t_debug` / `t_alloc_record` in `includes/ft_malloc.h`.  
Related docs: [`structures.md`](structures.md), [`malloc.md`](malloc.md), [`free.md`](free.md), [`mutex.md`](mutex.md), [`how-it-works.md`](how-it-works.md).

---

## 0. One-picture map

```
                        g_heap.debug  (t_debug)
 ┌──────────────────────────────────────────────────────────┐
 │ scribble │ abort │ verbose │ stack │ initialized         │
 │    0/1   │  0/1  │   0/1   │  0/1  │    0/1              │
 ├──────────────────────────────────────────────────────────┤
 │ history[64]  ← ring buffer of t_alloc_record             │
 │ history_index                                            │
 └──────────────────────────────────────────────────────────┘
         ▲              ▲               ▲
         │              │               │
   FT_MALLOC_*     malloc/free     show_alloc_mem_ex
   from getenv     call            prints history
                   debug_*
```

```mermaid
flowchart TB
  Env["getenv FT_MALLOC_*"] --> Init[debug_init]
  Init --> Flags[scribble / abort / verbose / stack]
  Malloc[malloc path] --> ScribA[debug_scribble_alloc]
  Malloc --> OnA[debug_on_alloc]
  Malloc --> VerbA[debug_verbose_alloc]
  Free[free path] --> OnF[debug_on_free]
  Free --> ScribF[debug_scribble_free]
  Free --> VerbF[debug_verbose_free]
  Free --> Abort[debug_abort]
  Show[show_alloc_mem_ex] --> Hist[debug_print_history]
```

---

## 1. Why this is needed

The base subject is `malloc`/`free`/`realloc`/`show_alloc_mem`.  
Debug is a **bonus**: catch heap bugs faster than “segfault somewhere later”.

| Feature | Catches / helps with |
|---------|----------------------|
| scribble | use-after-free, uninitialized reads |
| abort | invalid / double free fail immediately |
| verbose | call tracing on stderr |
| stack + history | “who allocated this ptr” |

By default everything is **off** (flags = 0) — zero cost on the hot path beyond cheap `if`s.

---

## 2. Structures

### 2.1. `t_debug`

```c
typedef struct s_debug
{
	int				scribble;
	int				abort_on_error;
	int				verbose;
	int				stack;
	int				initialized;
	t_alloc_record	history[HISTORY_SIZE];  /* 64 */
	size_t			history_index;
}	t_debug;
```

Lives as the field `g_heap.debug` — not a separate global.

```
g_heap
 ├── tiny / small / large
 └── debug  ← this one
       ├── flags
       └── history[0..63]
```

| Field | Meaning |
|-------|---------|
| `scribble` | fill memory with patterns |
| `abort_on_error` | `abort()` on invalid/double free |
| `verbose` | log malloc/free/realloc to fd 2 |
| `stack` | write/store history + return address |
| `initialized` | env already read (once) |
| `history[]` | ring of records |
| `history_index` | how many records total / where to write next |

### 2.2. `t_alloc_record`

```c
typedef struct s_alloc_record
{
	void	*ptr;
	size_t	size;
	void	*stack[STACK_DEPTH];  /* 8, we actually fill 1 */
	int		stack_depth;
	int		used;
}	t_alloc_record;
```

```
one record:
┌─────────┬────────┬──────────────────┬───────┬──────┐
│ ptr     │ size   │ stack[0..7]      │ depth │ used │
│ 0x1020  │ 32     │ ret addr         │ 1     │ 1/0  │
└─────────┴────────┴──────────────────┴───────┴──────┘
```

| Field | Meaning |
|-------|---------|
| `ptr` | pointer handed to the user |
| `size` | allocation size |
| `stack[]` | return addresses (currently we write `stack[0]`) |
| `stack_depth` | how many slots are filled |
| `used` | `1` = live allocation in history, `0` = slot free / freed |

---

## 3. Environment variables

Enabled **before** the program starts (or before the first malloc call):

```bash
export FT_MALLOC_SCRIBBLE=1
export FT_MALLOC_ABORT=1
export FT_MALLOC_VERBOSE=1
export FT_MALLOC_STACK=1

./your_test
# or
FT_MALLOC_VERBOSE=1 FT_MALLOC_SCRIBBLE=1 ./test
```

| Env | Field | “On” value |
|-----|-------|------------|
| `FT_MALLOC_SCRIBBLE` | `scribble` | first character `'1'` |
| `FT_MALLOC_ABORT` | `abort_on_error` | `'1'` |
| `FT_MALLOC_VERBOSE` | `verbose` | `'1'` |
| `FT_MALLOC_STACK` | `stack` | `'1'` |

Any other value / absence → flag `0`.

```
  getenv("FT_MALLOC_SCRIBBLE")
           │
           ├─ NULL          → 0
           ├─ "1..."        → 1
           └─ "0" / "yes"   → 0   (strictly first byte == '1')
```

---

## 4. `debug.c` functions one by one

```
debug_init          ← reads env once
    │
    ├── scribble ──► debug_scribble_alloc / _free
    ├── abort    ──► debug_abort
    ├── verbose  ──► debug_verbose_alloc / _free / _realloc
    └── stack    ──► debug_on_alloc / _on_free / _print_history
```

---

### 4.1. `debug_init` — once per process

```c
if (g_heap.debug.initialized)
    return;
g_heap.debug.initialized = 1;
/* getenv → flags */
ft_bzero(history);
history_index = 0;
```

```
first malloc/free/realloc/show_ex
         │
         ▼
   initialized == 0 ?
         │yes
         ▼
   read 4 env vars
   zero history[64]
   initialized = 1
         │
         ▼
   later calls → instant return
```

Called from `malloc_unlocked` / `free_unlocked` / `realloc_unlocked` / `show_alloc_mem_ex` **already under the mutex** — no race on `initialized`.

---

### 4.2. Scribble — fill with patterns

```
ALLOC:  memset(ptr, 0xAA, size)     “fresh” memory looks like AA AA AA…
FREE:   memset(ptr, 0x55, size)     after free — 55 55 55…
```

```
before malloc (garbage):  ?? ?? ?? ??
after scribble_alloc:     AA AA AA AA AA AA …
user writes "Hi":         48 69 AA AA …      (if not everything overwritten)
after free scribble:      55 55 55 55 55 …
```

**Why `0xAA`:** if you read memory before writing — you see a characteristic pattern, not “accidentally zeros”.  
**Why `0x55`:** use-after-free often keeps reading old data; after free it’s `55` — the bug surfaces faster.

```
debug_scribble_alloc(ptr, size)
  if (scribble && ptr && size)
      ft_memset(ptr, 0xAA, size);

debug_scribble_free(ptr, size)
  if (scribble && ptr && size)
      ft_memset(ptr, 0x55, size);
```

Where in the code:

```
malloc:  split → free=0 → block_to_ptr → scribble_alloc → on_alloc
free:    find_block → … → on_free → scribble_free → free=1 → coalesce
```

Order on free matters: history/`on_free` first, then fill — otherwise you can overwrite what the debugger still needs (here size is already in local logic via `block->size`).

---

### 4.3. `debug_abort` — hard stop

```c
if (!abort_on_error)
    return;
/* red text to stderr */
abort();
```

```
invalid free / double free / invalid realloc
              │
              ▼
     abort_on_error?
         │no → just return (operation cancelled)
         │yes
         ▼
     "ft_malloc: invalid free\n"  → stderr
     abort()  → process dies (core / signal)
```

Messages from the code:

| From | Text |
|------|------|
| `free` | `"invalid free"` |
| `free` | `"double free"` |
| `realloc` | `"invalid realloc"` |

Without `FT_MALLOC_ABORT=1` errors are **silently ignored** (the function returns) — convenient so you don’t kill the whole process, but you may miss the bug.

---

### 4.4. Verbose — log to stderr

Printed **after** the work, from the `malloc` / `free` / `realloc` wrappers (under the mutex, before unlock).

```
● malloc(32) = 0x10010020
● free(0x10010020)
● realloc(0x10010020, 64) = 0x10010020
```

Colors (if the terminal supports them):

```
malloc  — green
free    — red
realloc — yellow
size numbers — yellow
addresses — cyan
```

```
debug_verbose_alloc(ptr, size)
  if (!verbose) return;
  "● malloc(" + size + ") = " + hex(ptr) + "\n"

debug_verbose_free(ptr)
  "● free(" + hex(ptr) + ")\n"

debug_verbose_realloc(old, new, size)
  "● realloc(" + hex(old) + ", " + size + ") = " + hex(new) + "\n"
```

Handy for watching call order with `LD_PRELOAD` / tests.

---

### 4.5. Allocation history (ring)

Works **only** with `FT_MALLOC_STACK=1` (`debug.stack`).

#### Record: `debug_on_alloc`

```
history_index = 0
slot = history[ history_index % 64 ]

slot.ptr  = ptr
slot.size = size
slot.used = 1
slot.stack[0] = __builtin_return_address(0)   // who called us
slot.stack_depth = 1
history_index++
```

```
ring of 64 slots:

 index:  0   1   2  …  63  0   1  …
        [A] [B] [C] … [..][A'] …     ← on the 65th overwrites slot 0

 history_index always grows: 0,1,2,…,100,…
 slot index = history_index % HISTORY_SIZE
```

```
BEFORE (index=2):
  [rec0 used] [rec1 used] [rec2 empty] …

on_alloc(ptr=0xABC, 32):
  write into history[2]
  index → 3

AFTER:
  [rec0] [rec1] [rec2: 0xABC,32,used=1] [empty] …
```

`__builtin_return_address(0)` — return address of the current function (a rough “who is above on the stack”). A full 8-level backtrace is not unwound in the code — `STACK_DEPTH=8` is reserved, one slot is filled.

#### Clear: `debug_on_free`

Linear search over `history[0..63]`:

```
find record: used==1 && ptr==being freed
  → used = 0
  → return
```

```
history:  [ptr=A used] [ptr=B used] [ptr=C used]
free(B):
          [ptr=A used] [ptr=B used=0] [ptr=C used]
```

If the record was already evicted by the ring — we simply find nothing (history is incomplete; that is fine for a ring).

#### Print: `debug_print_history`

Called from `show_alloc_mem_ex`. Prints **live** (`used=1`) records from oldest to newest:

```
Alloc history (most recent last):
  0x10010020 : 32 bytes  ret=0x10400abc
  0x10010060 : 64 bytes  ret=0x10400b10
```

Index selection when the ring has wrapped:

```
if history_index ≤ 64:  print 0 .. index-1
if history_index > 64:  window of the last 64
  idx = (history_index - 64 + i) % 64
```

```
index=70, HISTORY=64
window = slots for allocations #6..#69
(first 6 already overwritten)
```

---

## 5. When what is called

### `malloc`

```
malloc(size)
  lock
  malloc_unlocked
    debug_init()
    … allocate …
    debug_scribble_alloc(ptr, size)   // if scribble
    debug_on_alloc(ptr, size)         // if stack
  debug_verbose_alloc(ptr, size)      // if verbose
  unlock
```

### `free`

```
free(ptr)
  lock
  debug_verbose_free(ptr)             // log before work
  free_unlocked
    debug_init()
    find_block → else debug_abort("invalid free")
    already free → debug_abort("double free")
    debug_on_free(ptr, size)          // if stack
    debug_scribble_free(ptr, size)    // if scribble
    free=1 → coalesce → try_unmap
  unlock
```

### `realloc`

```
realloc
  lock
  realloc_unlocked
    debug_init()
    … / debug_abort("invalid realloc")
  debug_verbose_realloc(old, new, size)
  unlock
```

### `show_alloc_mem_ex`

```
lock
  debug_init()
  … hexdump zones …
  debug_print_history()               // if stack
unlock
```

---

## 6. Typical debug scenarios

### Catch use-after-free

```bash
FT_MALLOC_SCRIBBLE=1 FT_MALLOC_ABORT=1 ./prog
```

```
char *p = malloc(16);
free(p);
p[0] = 'x';     // writing into 0x55 memory — not yet abort
                 // but if you later read it as a pointer/string —
                 // the 55 pattern reveals UAF in the debugger / sanitizer thinking
```

### See all calls

```bash
FT_MALLOC_VERBOSE=1 ./test 2> alloc.log
```

### Who held the pointer

```bash
FT_MALLOC_STACK=1 ./test
# in the program / test:
show_alloc_mem_ex();
```

### Everything at once

```bash
FT_MALLOC_SCRIBBLE=1 FT_MALLOC_ABORT=1 \
FT_MALLOC_VERBOSE=1 FT_MALLOC_STACK=1 ./test
```

---

## 7. Relation to the mutex

All `debug_*` on the working paths are called **under** `g_malloc_mutex`:

- `debug_init` safely sets `initialized`;
- history is not torn between threads;
- verbose lines are not interleaved mid-line (entirely under the lock).

`debug_abort` → `abort()` kills the process; releasing the mutex is not required.

Details: [`mutex.md`](mutex.md).

---

## 8. Invariants

1. Env is read once; changing variables at runtime is not picked up.
2. Scribble/verbose/abort/history do **not** affect heap correctness — only observability.
3. History is written only when `stack=1`; otherwise `on_alloc`/`on_free` are no-ops.
4. Ring of 64: old records are lost; that is expected.
5. `used=0` after free; overwriting a slot with a new alloc also erases the old one.
6. With flags off the hot path is almost empty: a couple of `if (flag)`.

---

## 9. In one sentence

> Debug is an optional layer on top of the heap: env enables scribble patterns, abort on bad frees, a verbose log, and a ring allocation history with stack for `show_alloc_mem_ex`.

---

## 10. Function cheat sheet

| Function | Env | Role |
|----------|-----|------|
| `debug_init` | all | Read flags once, zero history |
| `debug_scribble_alloc` | SCRIBBLE | `memset(ptr, 0xAA, size)` |
| `debug_scribble_free` | SCRIBBLE | `memset(ptr, 0x55, size)` |
| `debug_abort` | ABORT | Message + `abort()` |
| `debug_verbose_alloc` | VERBOSE | Log malloc |
| `debug_verbose_free` | VERBOSE | Log free |
| `debug_verbose_realloc` | VERBOSE | Log realloc |
| `debug_on_alloc` | STACK | Write into history + return address |
| `debug_on_free` | STACK | Mark record `used=0` |
| `debug_print_history` | STACK | Print live records (from show_ex) |

# Mutex in ft_malloc

A document on allocator thread safety: why `g_malloc_mutex` is needed, what access serialization means, how the `lock` / `*_unlocked` / `unlock` pattern works, what is protected, and what the limitations are.

---

## 1. Why it is needed

The whole heap lives in one global state:

```c
t_heap            g_heap;           // zone lists + debug
pthread_mutex_t   g_malloc_mutex;   // lock on that state
```

Without synchronization two threads can simultaneously:

- carve the same free block;
- rewrite zone or block `next`/`prev`;
- one does `munmap` while the other still reads that zone;
- corrupt the ring debug history.

Result — list corruption, double free “out of nowhere”, segfault, silent data damage. The mutex ensures that **at any moment only one thread modifies (or fully reads) the heap**.

---

## 2. What a mutex is

**Mutex** (mutual exclusion) — a synchronization primitive that guarantees: a code region (critical section) is executed by no more than one thread at a time.

The idea is like a lock on a door:

- there is one key;
- you enter — lock behind you;
- others wait outside;
- you leave — hand the key to the next person.

### 2.1. What “lock” means

The word **lock** in multithreading is used in two senses — important not to confuse them.

#### Lock as an action (verb)

**To lock / take a lock** — call an operation like `pthread_mutex_lock` and become the only one currently allowed to run the critical section.

**To unlock** — call `pthread_mutex_unlock` and give up that right.

In the allocator code:

```c
pthread_mutex_lock(&g_malloc_mutex);    /* take the lock */
/* … work with g_heap … */
pthread_mutex_unlock(&g_malloc_mutex);  /* release the lock */
```

People also say: “the thread holds the lock”, “code under the lock”, “move work out from under the lock”.

#### Lock as an object (noun)

**Lock** — the mutual-exclusion mechanism itself (the latch). A mutex is one kind of lock.

In everyday programmer speech “lock” and “mutex” are often near-synonyms:

| Phrase | What is meant |
|--------|---------------|
| “take the lock” | call `lock` on the mutex |
| “global lock” | one shared mutex on a resource (like `g_malloc_mutex`) |
| “under the lock” | inside the critical section while the mutex is held |
| “without a lock” | access to shared state without synchronization → race risk |

More strictly: **mutex** is a concrete POSIX object (`pthread_mutex_t`), **lock** is a broader word (both the operation and “latch” as an abstraction). Spinlock, rwlock, file `flock` are locks too, but not a mutex in the narrow sense.

#### Locked / unlocked

| Term | Meaning |
|------|---------|
| **locked** | the latch is taken; there is an owner |
| **unlocked** | the latch is free; the next `lock` can succeed immediately |
| **`*_unlocked` in the project** | functions that **do not take** the mutex themselves, because the caller is already locked |

The name `malloc_unlocked` does not mean “heap without protection”. It means: “run only when the lock is already held”.

#### Why you need a lock instead of “just a variable”

It may seem: “I’ll set a flag `busy = 1`”. That is not enough:

1. Checking the flag and writing must be **atomic** as one whole — otherwise two threads both see `busy == 0` and enter.
2. You need correct **memory visibility** across cores (barriers) — otherwise another CPU may see stale `t_block` fields.
3. You need to **sleep** waiters and wake them on unlock — otherwise either spin at 100% CPU, or complex hand-rolled code.

`pthread_mutex_lock` / `unlock` package atomicity, barriers, and waiting. Your “lock” in the project is using this ready-made latch around the heap.

#### A lock does not protect data by itself

A lock is a door. Data is a room. If one thread enters through the door and another climbs through the window (reads `g_heap` without `lock`), there is no protection.

So “there is a mutex in the project” ≠ “everything is thread-safe”. Only paths that **actually** lock before touching shared state are safe.

### 2.2. Basic cycle

```
thread                   mutex
  │                        │
  │  lock ────────────────►│  free? → take, enter
  │                        │  busy? → sleep in waiter queue
  │  … critical section    │
  │  unlock ──────────────►│  release, wake one waiter
```

1. `pthread_mutex_lock(&m)` — attempt to take the latch. If free, the thread becomes the **owner** and continues. If busy — the thread **blocks** (usually the kernel takes it off the CPU until the latch is released).
2. While the owner is inside the section, any other `lock` on the same object waits.
3. `pthread_mutex_unlock(&m)` — the owner releases the latch. The scheduler wakes one waiter (which one depends on OS/policy; do not rely on “strict FIFO”).

The mutex itself **does not know** which data you protect. It only provides serialization. Safety appears only if **all** code that reads/writes shared data takes **the same** mutex under the same rules.

### 2.3. Critical section

A critical section is the code between `lock` and `unlock` where shared state is touched.

Rules for a good section:

- as **short** as possible (less time other threads wait);
- no unnecessary work (heavy I/O, long computation, user callbacks — a bad idea under the lock);
- no attempt to take **the same** non-recursive mutex again;
- always release on every exit path (your sections are linear: lock → work → unlock).

Example in the allocator: from `pthread_mutex_lock` in `malloc` to `unlock` is the critical section over `g_heap`.

### 2.4. Ownership

A POSIX mutex has a notion of owner:

- a specific thread takes the latch;
- `unlock` must be done by **the same** thread;
- unlock by another thread — undefined behavior / error.

Consequence: you cannot “hand off” mutex ownership to another thread manually. The only pattern is lock → work → unlock in one thread.

### 2.5. What happens while waiting

When `lock` cannot succeed immediately, the thread usually **sleeps** (blocking wait):

- it does not spin at 100% CPU (unlike a crude spinlock);
- the kernel switches the CPU to other threads;
- after `unlock` the sleeping thread may be woken and contend for the latch again.

Sometimes implementations briefly “spin” before sleeping — a glibc/kernel detail that does not affect your code’s logic: from the outside it is still “called lock → eventually returned as owner”.

### 2.6. States (logically)

| State | Meaning |
|-------|---------|
| Unlocked | Nobody owns it; the next `lock` succeeds immediately |
| Locked, empty queue | One owner, nobody waiting |
| Locked, waiters present | Owner is working; others sleep on this mutex |

There is no separate API to “inspect the queue” in ordinary code — only lock/unlock/(sometimes trylock).

### 2.7. `lock` vs `trylock` vs `timedlock`

| Function | Behavior |
|----------|----------|
| `pthread_mutex_lock` | Wait until the lock can be taken |
| `pthread_mutex_trylock` | If busy — return an error immediately (`EBUSY`), do not wait |
| `pthread_mutex_timedlock` | Wait until a deadline, otherwise error |

In `ft_malloc` only ordinary `lock` is used: it is simpler for the allocator to wait than to tell the caller “heap busy, try later”.

### 2.8. Mutex kinds (attributes)

Via `pthread_mutexattr_settype` you can choose the type. The difference matters:

| Type | Repeated `lock` by the same thread | Typical use |
|------|-------------------------------------|-------------|
| **Normal** (default, as with `PTHREAD_MUTEX_INITIALIZER`) | Deadlock | Simple schemes, like yours |
| **Error-checking** | Returns an error | Debugging lock logic |
| **Recursive** | Allowed, nesting counter | When the API is inevitably reentrant |

In the project — **normal / non-recursive**. That is why `*_unlocked` exist: instead of a recursive mutex, an explicit internal API without a second `lock` was chosen.

There are also notions like robust mutex (recovery after owner death) — not used for a teaching allocator.

### 2.9. Mutex and other primitives

| Primitive | Main idea | How it differs from a mutex |
|-----------|-----------|-----------------------------|
| Mutex | One owner, mutual exclusion | — |
| Spinlock | Same exclusion, but active spinning | Burns CPU; worse on long sections |
| Semaphore | Permission counter (often > 1) | No strict “owner” like a mutex |
| RW-lock | Many readers or one writer | More complex; you have one writer-style heap scenario |
| Condvar | “Wait for an event”, always paired with a mutex | Does not protect data by itself |

For a global heap the classic choice is one mutex (or a pool of arena mutexes). Condvar is not needed here: threads do not “wait until memory appears” via a signal — they either take the lock and work, or `mmap` fails and `NULL` is returned.

### 2.10. Data race and the mutex’s role

**Data race** — concurrent access to the same memory from different threads, at least one a write, without happens-before synchronization.

A mutex creates happens-before:

- everything thread A did with the data **before** `unlock`,
- is visible to thread B **after** its successful `lock` on the same mutex.

Without that the compiler and CPU may reorder reads/writes, and another thread may see a half-updated `t_block` or a `next` pointer into nowhere.

Important: a mutex protects only what you **agreed** to protect. Two different mutexes on the same data = a race. In the project the contract is simple: shared heap structures ↔ only `g_malloc_mutex`.

### 2.11. Common mistakes (in general and in allocators)

| Mistake | Symptom |
|---------|---------|
| Forgot `lock` on one path | Rare heap corruption under load |
| Forgot `unlock` | All threads hang forever on the next `malloc` |
| Double `lock` (non-recursive) | Deadlock |
| `unlock` by the wrong thread | UB / crash |
| Different ordering of multiple mutexes | Classic deadlock A→B vs B→A (with one lock you do not have this problem) |
| Long work under the lock | System is “alive”, but allocations look stalled |

### 2.12. What this project uses

- library: POSIX Threads (`<pthread.h>`);
- type: `pthread_mutex_t`;
- object: global `g_malloc_mutex`;
- initialization: `PTHREAD_MUTEX_INITIALIZER` (default / non-recursive);
- operations: `pthread_mutex_lock` / `pthread_mutex_unlock` at public API boundaries.

This is not “thread magic”, but an explicit contract: any code that touches `g_heap` and heap zones enters through one lock and leaves through `unlock` (or runs as `*_unlocked` already inside someone else’s section).

---

## 3. Serialization

Here **serialization** is not JSON and not writing to disk. In multithreading it means: operations that *could* run in parallel are forced into a **queue** and run **one at a time**.

A mutex is exactly the tool for serializing access to a shared resource.

### 3.1. Parallelism vs serialization

| Mode | What happens |
|------|--------------|
| **In parallel** | Two threads truly work at the same time on different data / on different cores |
| **Concurrently** | Threads “live at once”, but may take turns sharing the CPU |
| **Serialized** | At the critical point only one thread is active at a time |

Example without a lock (dangerous):

```
time →
thread A:  find_free → split ──────────► mark used
thread B:       find_free → split ──► mark used
              overlapping / list corruption
```

With `g_malloc_mutex` (serialized):

```
time →
thread A:  [lock … malloc_unlocked … unlock]
thread B:       waits …………… [lock … free_unlocked … unlock]
```

From the outside the program is multithreaded: UI, workers, `test_threads` — everything runs.  
**Inside the heap** `malloc` / `free` / `realloc` / `show_*` operations are lined up in one sequence.

### 3.2. What exactly is serialized in ft_malloc

Not “the whole process” and not “all program code”, only critical sections under `g_malloc_mutex`:

- changing zone and block lists;
- zone `mmap` / `munmap`;
- reading the heap for a dump;
- updating debug history tied to these operations.

Threads **can** run in parallel:

- compute in their buffers after `malloc` already returned a pointer;
- work with different payloads;
- do anything that does not re-enter the allocator.

Serialization starts at `pthread_mutex_lock` and ends at `pthread_mutex_unlock`.

### 3.3. Why state this separately

“Took the mutex” and “serialized access” are one idea from two angles:

| Formulation | Emphasis |
|-------------|----------|
| Mutual exclusion | *nobody else* enters while I am inside |
| Serialization | heap operations go *strictly in order* |

Eliminating races = a consequence of serialization: until A fully finished split/coalesce, B has not started its path over the same pointers.

The order between A and B is **not** guaranteed in advance (who took the lock first depends on the scheduler). What is guaranteed: their critical sections **do not overlap in time**. The result looks as if one thread services the heap, even if a hundred are outside.

### 3.4. Total order of heap operations

If you write down all lock/unlock pairs on one mutex, you get a linear history:

```
… → op_i (thread X) → op_{i+1} (thread Y) → op_{i+2} (thread X) → …
```

Each `op` is entirely one `malloc` / `free` / `realloc` / `show_*` (from the heap’s point of view).

This is convenient when debugging:

- “between two frees another malloc could not squeeze in” — it could, but only *entirely before or after*, not in the middle of coalesce;
- a race “saw a half-stitched `next`” disappears with a correct lock.

### 3.5. Cost of serialization

Serialization fixes correctness and **cuts parallelism** on that path.

```
4 threads × a million malloc
        │
        ▼
   one g_malloc_mutex
        │
        ▼
   effectively a queue of 4 million critical sections
```

Therefore:

- the shorter the section, the less threads idle waiting for the lock;
- a heavy `show_alloc_mem_ex` with hexdump serializes the heap for a long time — other `malloc`s wait;
- scalable allocators weaken serialization: several arenas, per-thread caches, fine locks — less than one global queue.

In this project **strict** serialization of the whole heap with one mutex was chosen deliberately: simpler and safer for teaching code.

### 3.6. Serialization and `*_unlocked`

Internal calls do not break serialization:

```
realloc:
  lock          ← start of serialized region
    malloc_unlocked
    free_unlocked
  unlock        ← end
```

From the outside this is **one** operation in the shared heap queue, even if there are two steps inside. Another thread cannot squeeze between “allocated the new block” and “freed the old” — an important property for `realloc`.

If the internal path took the lock again (and it somehow were a recursive mutex), serialization vs other threads would formally remain, but the model would get more complex. With non-recursive + unlocked the serialized region is one, explicit and continuous.

### 3.7. Do not confuse with data serialization

| Access serialization (this section) | Data serialization |
|-------------------------------------|--------------------|
| Ordering of thread execution | Turning an object into bytes (JSON, protobuf, `write`) |
| Mutex, lock, operation queue | Formats, parsers, networks, files |
| Goal — heap safety | Goal — store/transmit a structure |

In text about the mutex and allocator, almost always the **first** meaning is intended.

---

## 4. Declaration and initialization

In `malloc.c`:

```c
pthread_mutex_t	g_malloc_mutex = PTHREAD_MUTEX_INITIALIZER;
```

In the header:

```c
extern pthread_mutex_t	g_malloc_mutex;
```

`PTHREAD_MUTEX_INITIALIZER` — static initialization for a mutex with default attributes (ordinary, non-recursive). Suitable for a global with process lifetime: no explicit `pthread_mutex_init` in `main` is needed.

Build: the `Makefile` has `-pthread` (both compilation and linking with pthreads).

---

## 5. Public API / unlocked pattern

Almost all entry points look the same:

```c
void	*malloc(size_t size)
{
	void	*ptr;

	pthread_mutex_lock(&g_malloc_mutex);
	ptr = malloc_unlocked(size);
	debug_verbose_alloc(ptr, size);
	pthread_mutex_unlock(&g_malloc_mutex);
	return (ptr);
}
```

Same for `free`, `realloc`, `show_alloc_mem`, `show_alloc_mem_ex`.

| Layer | Who calls | Locking |
|-------|-----------|---------|
| `malloc` / `free` / `realloc` / `show_*` | user, other libraries | do lock/unlock themselves |
| `malloc_unlocked` / `free_unlocked` / `realloc_unlocked` | only allocator code, already under the lock | do **not** take the mutex |

### Why you cannot simply call `malloc` from `realloc`

`realloc` often does: new allocate → copy → free old. If it called public `malloc`/`free`, they would take `g_malloc_mutex` again.

Ordinary (non-recursive) mutex: **the same thread waiting on itself on a second `lock` → deadlock**.

So the internal path:

```c
realloc_unlocked(...)
{
	...
	new_ptr = malloc_unlocked(size);
	...
	free_unlocked(ptr);
	...
}
```

The lock once on entry to `realloc`, inside only unlocked functions.

Project invariant:

> `*_unlocked` may be called only if the current thread already holds `g_malloc_mutex`.

---

## 6. What the lock protects

Under the mutex is all shared allocator state:

| Object | Operations |
|--------|------------|
| `g_heap.tiny` / `small` / `large` | walk, `push_zone`, `remove_zone` |
| blocks inside zones | split, coalesce, change `free`, first-fit |
| zone `mmap` / `munmap` | creating and destroying heap mappings |
| `g_heap.debug` | `debug_init`, history, flags (read/write) |
| dump | consistent snapshot of lists in `show_alloc_mem*` |

While a thread is in the critical section, another thread will not start a parallel `malloc`/`free`/`realloc`/`show_*`.

What the mutex does **not** protect by itself:

- user data in the payload (the program’s responsibility);
- races like “thread A still writes the buffer, thread B already did `free`” — an application bug, not the allocator’s;
- libc calls that do not go through your `malloc` (if preload is incomplete).

---

## 7. Where exactly the lock stands

| File | Function | Critical section |
|------|----------|------------------|
| `malloc.c` | `malloc` | `malloc_unlocked` + verbose |
| `free.c` | `free` | verbose + `free_unlocked` |
| `realloc.c` | `realloc` | `realloc_unlocked` + verbose |
| `show_alloc_mem.c` | `show_alloc_mem` | walk zones and print used blocks |
| `show_alloc_mem_ex.c` | `show_alloc_mem_ex` | extended dump + history |

The verbose log is also inside the lock: it reads/formats state tied to the operation just performed, and does not let another thread interleave heap output mid-way (this does not fully remove races on stdout vs the application’s `printf`, but relative to its own `ft_put*` under the lock the sequence of heap operations is preserved).

---

## 8. Why the dump also locks

`show_alloc_mem` only reads lists, but without the lock:

- another thread may split a block between two reads;
- you may walk a `next` that already became garbage after coalesce/`munmap`.

So the dump is also a critical section: either a full consistent snapshot, or a risk of crashing while debugging.

Downside: a long hexdump in `show_alloc_mem_ex` **holds** the mutex → other threads do not allocate meanwhile. Acceptable for a teaching allocator; high-performance ones usually do not do this.

---

## 9. Model: one big lock

The project chose a **coarse-grained** approach: one mutex for the whole heap.

### Pros

- simple to implement and explain;
- no lock ordering among several locks → easier to avoid deadlock;
- correct for TINY/SMALL/LARGE and debug at once;
- passes `tests/test_threads.c` well.

### Cons

- threads **serialize** on every allocation: CPU parallelism does not speed up the allocator itself;
- a long operation (large `realloc` with copy, fat dump) blocks everyone.

More complex allocators use per-arena / per-size-class locks or lock-free free-lists. Here deliberately one `g_malloc_mutex`.

---

## 10. Mutex type and re-entry

`PTHREAD_MUTEX_INITIALIZER` gives a **non-recursive** mutex:

- a second `lock` by the same thread → deadlock (or an error for the error-checking type; here — hang);
- therefore the unlocked scheme is mandatory;
- `unlock` must be done by the same thread that did `lock` (exactly once per successful lock on the normal path).

There is currently no `pthread_mutex_trylock` and no early `unlock` mid-path: sections are short and structured (enter → work → leave).

---

## 11. Interaction with `debug_init`

`debug_init` writes into `g_heap.debug` and sets `initialized = 1`. It is called from unlocked paths and from `show_alloc_mem_ex` already **under** the mutex.

A race “two threads initialize debug for the first time at once” is impossible: both cannot enter the API in parallel without the lock. Even the check `if (initialized) return` is safe in this model.

`debug_abort` → `abort()` ends the process; the mutex need not be released then — the whole process dies. This is intentional behavior with `FT_MALLOC_ABORT=1`, not a “recovery” path.

---

## 12. Call diagram

```
thread A: malloc ──► lock ──► malloc_unlocked ──► unlock
thread B: free   ──► lock (waits for A) ──► … ──► unlock

realloc (one thread):
  lock
    realloc_unlocked
      ├─ malloc_unlocked     // no second lock
      └─ free_unlocked       // no second lock
  unlock
```

```
MUST NOT:
  lock
    realloc
      malloc → lock   // deadlock on a non-recursive mutex
```

---

## 13. Relation to tests

`tests/test_threads.c` and part of `test_bonuses.c` create several `pthread_create`s and hammer allocate/free at once. If you remove the mutex or forget lock on one path, the test often crashes or starts “flapping” with flaky errors.

This is not a formal proof of correctness, but a smoke test specifically for the global lock.

---

## 14. Practical rules for allocator code

1. Any new public API that touches `g_heap` must take `g_malloc_mutex`.
2. Any helper that changes zones/blocks must either be called only under the lock, or itself lock in a documented way (current convention: helpers without lock, callers with lock).
3. Do not call public `malloc`/`free`/`realloc` from code that already holds the mutex — only `*_unlocked`.
4. Do not hold the lock while calling unknown user code (callbacks etc.): you do not have that, and it should stay that way.
5. Print via your own `ft_put*`, not libc `printf`, on the hot path under preload — fewer chances to recurse into someone else’s/your malloc; the lock is still needed for heap structures.

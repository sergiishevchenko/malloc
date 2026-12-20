# ft_malloc

Thread-safe custom memory allocator.  
Implements `malloc`, `free`, `realloc`, and `show_alloc_mem` using `mmap` / `munmap` only — no libc allocator underneath.

## Features

- **TINY / SMALL / LARGE** zone strategy (`≤128`, `≤1024`, otherwise large)
- Page-aligned zones sized for at least **100** allocations of the max slot
- **16-byte** payload alignment
- First-fit search, block **split**, free-list **coalesce**
- Large allocations get a dedicated mapping and are unmapped on free
- Empty TINY/SMALL zones are returned to the OS (the last zone of each type is kept)
- Global **mutex** for thread safety
- Bonus helpers: `show_alloc_mem_ex`, scribble, verbose logs, allocation history, abort-on-error

## Architecture

```mermaid
flowchart LR
    H["<b>g_heap</b><br/>global state"]

    subgraph TINY ["TINY zones (≤ 128 B)"]
        direction LR
        TZ1["t_zone #1"] --> TZ2["t_zone #2"] --> TZN["…"]
    end

    subgraph SMALL ["SMALL zones (129–1024 B)"]
        direction LR
        SZ1["t_zone #1"] --> SZ2["t_zone #2"] --> SZN["…"]
    end

    subgraph LARGE ["LARGE zones (> 1024 B)"]
        direction LR
        LZ1["t_zone #1"] --> LZ2["t_zone #2"] --> LZN["…"]
    end

    H -->|tiny| TZ1
    H -->|small| SZ1
    H -->|large| LZ1

    classDef heap fill:#1e293b,stroke:#38bdf8,stroke-width:2px,color:#f8fafc
    classDef tiny fill:#064e3b,stroke:#34d399,stroke-width:1.5px,color:#ecfdf5
    classDef small fill:#1e3a8a,stroke:#60a5fa,stroke-width:1.5px,color:#eff6ff
    classDef large fill:#581c87,stroke:#c084fc,stroke-width:1.5px,color:#faf5ff

    class H heap
    class TZ1,TZ2,TZN tiny
    class SZ1,SZ2,SZN small
    class LZ1,LZ2,LZN large
```

Each zone begins with a `t_zone` header followed by a doubly linked list of `t_block` entries. Each allocation is a `t_block` header plus payload — the program never sees the header:

```mermaid
flowchart LR
    subgraph ZONE ["mmap() zone memory layout"]
        direction LR
        ZH["<b>t_zone</b><br/>header"]
        B1["<b>t_block</b><br/>header<br/><i>free = 0</i>"]
        P1["<b>payload</b><br/><i>ptr returned by malloc</i>"]
        B2["<b>t_block</b><br/>header<br/><i>free = 1</i>"]
        P2["<b>free space</b><br/><i>available for split</i>"]

        ZH --> B1
        B1 -- "block_to_ptr (+32 B)" --> P1
        P1 -- "ptr_to_block (-32 B)" --> B1
        P1 -. "next / prev" .-> B2
        B2 --- P2
    end

    classDef zhdr fill:#312e81,stroke:#818cf8,stroke-width:2px,color:#eef2ff
    classDef bhdr fill:#7c2d12,stroke:#fb923c,stroke-width:2px,color:#fff7ed
    classDef used fill:#065f46,stroke:#34d399,stroke-width:2px,color:#ecfdf5
    classDef free fill:#334155,stroke:#94a3b8,stroke-width:1.5px,stroke-dasharray:4 4,color:#e2e8f0

    class ZH zhdr
    class B1,B2 bhdr
    class P1 used
    class P2 free
```

`block_to_ptr` moves forward by `sizeof(t_block)`.  
`ptr_to_block` moves back the same distance. `free` / `realloc` then check that this candidate really belongs to a zone.

<table width="100%" style="width:100%;table-layout:fixed">
  <colgroup>
    <col width="30%" style="width:30%">
    <col width="70%" style="width:70%">
  </colgroup>
  <thead>
    <tr>
      <th align="left">Path</th>
      <th align="left">Role</th>
    </tr>
  </thead>
  <tbody>
    <tr><td><code>src/malloc.c</code></td><td>Public <code>malloc</code>, zone dispatch</td></tr>
    <tr><td><code>src/free.c</code></td><td>Public <code>free</code>, invalid / double-free checks</td></tr>
    <tr><td><code>src/realloc.c</code></td><td>Shrink / grow in place / move</td></tr>
    <tr><td><code>src/zone.c</code></td><td><code>mmap</code> zones, push/remove, <code>munmap</code></td></tr>
    <tr><td><code>src/block.c</code></td><td>Pointer conversion, split, coalesce, pointer checks</td></tr>
    <tr><td><code>src/size.c</code></td><td>Alignment, page size, zone size</td></tr>
    <tr><td><code>src/show_alloc_mem*.c</code></td><td>Mandatory + extended dump</td></tr>
    <tr><td><code>src/debug.c</code></td><td>Env-driven debug hooks</td></tr>
    <tr><td><code>src/utils.c</code></td><td>Hex / decimal / color output</td></tr>
  </tbody>
</table>

## Zones

```mermaid
flowchart TB
    REQ["<b>malloc(size)</b>"]

    T["🟢 <b>TINY</b><br/>1 – 128 B<br/>page-rounded <code>t_zone + 100 × (t_block + 128)</code>"]
    S["🔵 <b>SMALL</b><br/>129 – 1024 B<br/>page-rounded <code>t_zone + 100 × (t_block + 1024)</code>"]
    L["🟣 <b>LARGE</b><br/>&gt; 1024 B<br/>one mapping per allocation"]

    REQ -->|"≤ 128 B"| T
    REQ -->|"129 – 1024 B"| S
    REQ -->|"&gt; 1024 B"| L

    classDef req fill:#1e293b,stroke:#38bdf8,stroke-width:2px,color:#f8fafc
    classDef tiny fill:#064e3b,stroke:#34d399,stroke-width:2px,color:#ecfdf5
    classDef small fill:#1e3a8a,stroke:#60a5fa,stroke-width:2px,color:#eff6ff
    classDef large fill:#581c87,stroke:#c084fc,stroke-width:2px,color:#faf5ff

    class REQ req
    class T tiny
    class S small
    class L large
```

<table width="100%" style="width:100%;table-layout:fixed">
  <colgroup>
    <col width="20%" style="width:20%">
    <col width="25%" style="width:25%">
    <col width="55%" style="width:55%">
  </colgroup>
  <thead>
    <tr>
      <th align="left">Category</th>
      <th align="left">Payload</th>
      <th align="left">Zone size</th>
    </tr>
  </thead>
  <tbody>
    <tr>
      <td>🟢 <b>TINY</b></td>
      <td>1 – 128 B</td>
      <td>page-rounded <code>t_zone + 100 × (t_block + 128)</code></td>
    </tr>
    <tr>
      <td>🔵 <b>SMALL</b></td>
      <td>129 – 1024 B</td>
      <td>page-rounded <code>t_zone + 100 × (t_block + 1024)</code></td>
    </tr>
    <tr>
      <td>🟣 <b>LARGE</b></td>
      <td>&gt; 1024 B</td>
      <td>one mapping per allocation</td>
    </tr>
  </tbody>
</table>

On a typical 64-bit machine with 4096-byte pages that is **16384** bytes for TINY and **106496** for SMALL.

## Build

```sh
make        # libft_malloc_<hosttype>.so + symlink libft_malloc.so
make test   # build + run tests/run.sh
make clean
make fclean
make re
```

`HOSTTYPE` defaults to `uname -m`_`uname -s` (e.g. `aarch64_Linux`, `arm64_Darwin`).

## Usage

Link against the shared library, or preload it over the system allocator:

```sh
# Linux
LD_PRELOAD=./libft_malloc.so ls

# macOS
DYLD_LIBRARY_PATH=. \
DYLD_INSERT_LIBRARIES=./libft_malloc.so \
DYLD_FORCE_FLAT_NAMESPACE=1 \
ls
```

Exported symbols:

```c
void	*malloc(size_t size);
void	free(void *ptr);
void	*realloc(void *ptr, size_t size);
void	show_alloc_mem(void);
void	show_alloc_mem_ex(void);	/* bonus */
```

`show_alloc_mem` prints used blocks only (zones + ranges):

![show_alloc_mem](docs/images/show_alloc_mem.png)

`show_alloc_mem_ex` also shows free blocks, mapped zone size, and a hex dump of the payload:

![show_alloc_mem_ex](docs/images/show_alloc_mem_ex.png)

With `FT_MALLOC_STACK=1` the extended dump ends with a short allocation history:

![show_alloc_mem_ex + STACK](docs/images/show_alloc_mem_ex_stack.png)

## Tests

```sh
make test
# or
./tests/run.sh
```

Runs:

<table width="100%" style="width:100%;table-layout:fixed">
  <colgroup>
    <col width="30%" style="width:30%">
    <col width="70%" style="width:70%">
  </colgroup>
  <thead>
    <tr>
      <th align="left">Suite</th>
      <th align="left">Covers</th>
    </tr>
  </thead>
  <tbody>
    <tr><td><code>test_audit</code></td><td>Mandatory part: zones, alignment, API, <code>show_alloc_mem</code></td></tr>
    <tr><td><code>test_bonuses</code></td><td>Bonus part: threads, defragmentation, <code>show_alloc_mem_ex</code>, debug env</td></tr>
    <tr><td><code>test_coverage</code></td><td>Internal helpers, invalid / double free, realloc paths, zone reclaim</td></tr>
    <tr><td><code>test0</code>–<code>test6</code></td><td>Page-reclaim / realloc / dump correction cases</td></tr>
    <tr><td>preload <code>ls</code></td><td>Real-world smoke test</td></tr>
  </tbody>
</table>

`test0.c`–`test6.c` are the classic 42 malloc correction cases. Local copies came from public mirrors:

- https://github.com/0x050f/malloc (`tests/`)
- https://github.com/gbersac/malloc-42 (`test/`)

Verbose log (slot reuse visible after free):

![FT_MALLOC_VERBOSE](docs/images/verbose.png)

## Debug environment

Set to `1` to enable:

<table width="100%" style="width:100%;table-layout:fixed">
  <colgroup>
    <col width="30%" style="width:30%">
    <col width="70%" style="width:70%">
  </colgroup>
  <thead>
    <tr>
      <th align="left">Variable</th>
      <th align="left">Effect</th>
    </tr>
  </thead>
  <tbody>
    <tr><td><code>FT_MALLOC_SCRIBBLE</code></td><td>Fill on alloc (<code>0xAA</code>) and free (<code>0x55</code>)</td></tr>
    <tr><td><code>FT_MALLOC_VERBOSE</code></td><td>Log malloc / free / realloc</td></tr>
    <tr><td><code>FT_MALLOC_ABORT</code></td><td><code>abort()</code> on invalid / double free</td></tr>
    <tr><td><code>FT_MALLOC_STACK</code></td><td>Record short backtraces in history</td></tr>
    <tr><td><code>FT_MALLOC_NOCOLOR</code></td><td>Disable ANSI colors in tests / dump</td></tr>
  </tbody>
</table>

Example:

```sh
FT_MALLOC_VERBOSE=1 FT_MALLOC_SCRIBBLE=1 ./tests/test2
```

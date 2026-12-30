# Shared library in ft_malloc

What a shared library is, how the project builds one, and how it replaces the system `malloc`.  
Code: `Makefile`, `libft/Makefile`, `run_linux.sh`, `tests/run.sh`.  
Related docs: [`how-it-works.md`](how-it-works.md), [`debug.md`](debug.md), [`mutex.md`](mutex.md).

---

## 1. What a shared library is

A **library** is a collection of compiled functions that different programs can use.

A **shared library** (also called a dynamic library) is attached to a program when it starts. On Linux these are `.so` (shared object) files in ELF format. The system `malloc` lives in such a library: `libc.so.6`.

It is called shared because one file serves many processes. The library code is loaded into physical memory once, and every process reads that common copy. Writable data is private to each process: two programs running with `libft_malloc.so` have two independent `g_heap` instances.

### Static vs shared

The project uses both kinds:

| | Static `libft.a` | Shared `libft_malloc.so` |
|---|---|---|
| Contents | Archive of `.o` object files | Loadable ELF file |
| Built with | `ar rcs` | `cc -shared` |
| Attached | At build time | When the program starts |
| Where the code ends up | Copied into the output file | Stays in a separate file |
| File needed at runtime | No | Yes |
| Can be injected into an existing program | No | Yes, with `LD_PRELOAD` |

### Why this project needs one

The subject requires that our `malloc` can be used with existing programs without modifying or recompiling them. Only a shared library makes that possible, because the choice of which `malloc` to call is made at startup.

---

## 2. How the library is built

```text
libft/*.c ──cc -c -fPIC──► libft/*.o ──ar rcs──► libft/libft.a ─┐
                                                                ├─cc -shared──► libft_malloc_<HOSTTYPE>.so
src/*.c   ──cc -c -fPIC──► src/*.o ─────────────────────────────┘                        ▲
                                                                                         │
                                                                       libft_malloc.so (symlink)
```

### Compilation and linking

The build has two stages:

1. **Compilation** (`cc -c`) turns each `.c` file into an `.o` object file. It holds machine code and a list of the symbols the file defines and the ones it needs from elsewhere.
2. **Linking** combines all `.o` files into one and connects the calls between them. For example, `malloc.o` calls `create_zone`, whose code is in `zone.o`.

Linking is done by **`ld`**. It is rarely called directly: `cc` runs `ld` itself and adds the required startup objects and libc.

```make
$(NAME): $(OBJS) $(LIBFT)
	@$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LIBFT) $(LIBS)
```

### Flags

| Flag | Stage | Purpose |
|------|-------|---------|
| `-Wall -Wextra -Werror` | Compilation | Enable warnings and treat them as errors |
| `-fPIC` | Compilation | Generate position-independent code |
| `-Iincludes -Ilibft` | Compilation | Directories to search for headers |
| `-c` | Compilation | Compile only, do not link |
| `-shared` | Linking | Produce a shared library |
| `-pthread` | Linking | Enable thread support for the mutex |

Since glibc 2.34 the pthread functions live inside libc, so a separate `libpthread.so` may be absent from the dependency list.

### `-fPIC`

PIC stands for Position-Independent Code. The address where the library will be loaded is unknown at build time and differs between processes. With `-fPIC`, code reaches data through offsets relative to the current instruction, and reads addresses that are only known at runtime from auxiliary tables:

- **GOT** (Global Offset Table) holds addresses of global data and external symbols;
- **PLT** (Procedure Linkage Table) holds stubs for function calls. Calls to `mmap` and `write`, for example, go through it.

The loader fills in the tables and leaves the machine code untouched. That is why one copy of the code works for every process.

Without `-fPIC`, linking with `-shared` on Linux x86_64 usually fails with a hint to `recompile with -fPIC`.

### `-shared`

Tells the linker to produce a shared library. It needs no `main` function, and its public symbols go into the dynamic symbol table, where other programs can find them.

### How `libft` gets into the `.so`

`libft.a` is linked into the library statically. The linker pulls only the object files it needs from the archive: `ft_bzero`, `ft_memcpy`, `ft_memset`, `ft_putchar_fd`, `ft_putstr_fd`. `libft` functions that call `malloc` themselves (such as `ft_strdup`) stay out.

This code becomes part of the `.so`, so `libft` is compiled with `-fPIC` as well:

```make
$(LIBFT):
	@$(MAKE) -s -C $(LIBFT_DIR) CC_FLAGS="-Wall -Wextra -Werror -fPIC"
```

Argument order matters when linking: `$(LIBFT)` comes after `$(OBJS)`. The linker reads inputs from left to right and pulls from an archive whatever earlier inputs asked for.

Once the library is built, `libft.a` is not needed at runtime.

### Makefile rules

| Rule | What it does |
|------|--------------|
| `all` | Builds the library and creates the symlink |
| `clean` | Removes `.o` files of the project and `libft` |
| `fclean` | `clean` plus `libft.a`, every `libft_malloc*.so`, and test binaries |
| `re` | `fclean`, then `all` |
| `test` | `all`, then `tests/run.sh` |

Each `.o` depends on its `.c` and on `includes/ft_malloc.h`, so running `make` again without changes rebuilds nothing.

---

## 3. Library name and symlink

```make
ifeq ($(HOSTTYPE),)
HOSTTYPE := $(shell uname -m)_$(shell uname -s)
endif

NAME		= libft_malloc_$(HOSTTYPE).so
LINK_NAME	= libft_malloc.so
```

A compiled library only runs on its own architecture and OS. The name `libft_malloc_$HOSTTYPE.so` records which platform it was built for. If `HOSTTYPE` is set in the environment, its value is used. Otherwise it is built from the architecture (`uname -m`) and the OS (`uname -s`), for example `x86_64_Linux`.

The **symbolic link** `libft_malloc.so` provides a fixed, platform-independent name:

```make
$(LINK_NAME): $(NAME)
	@ln -sf $(NAME) $(LINK_NAME)
```

```text
libft_malloc.so -> libft_malloc_x86_64_Linux.so
```

The `lib` prefix and `.so` suffix are required by the `-lft_malloc` flag: the linker expands it to `libft_malloc.so`.

`fclean` removes files matching `libft_malloc*.so`, so builds made with a different `HOSTTYPE` are cleaned up too.

---

## 4. Symbols

A **symbol** is the name of a function or global variable in a compiled file. The linker and the loader use symbols to connect the parts of a program.

```sh
nm -g libft_malloc.so
```

| Type | Meaning | Example |
|------|---------|---------|
| `T` | Public function defined here | `malloc` |
| `t` | Local (`static`) function, visible only without `-g` | `alloc_large` |
| `U` | Needed from elsewhere, resolved at runtime | `mmap@GLIBC_2.17` |
| `B`, `D` | Global variable | `g_heap`, `g_malloc_mutex` |
| `w` | Weak runtime symbol that may be absent | `__gmon_start__` |

The `@GLIBC_2.17` suffix is the glibc symbol version. It depends on the platform.

### What the library exports

- Mandatory: `malloc`, `free`, `realloc`, `show_alloc_mem`.
- Bonus: `show_alloc_mem_ex`.
- Internal non-`static` functions (`malloc_unlocked`, `find_block`, `create_zone`, and others) and the globals `g_heap`, `g_malloc_mutex`. `test_audit` and `test_coverage` use them directly.

### What the library takes from libc

| Symbols | Purpose |
|---------|---------|
| `mmap`, `munmap` | Obtain and release memory |
| `sysconf` | Get the page size |
| `write` | Text output |
| `pthread_mutex_lock`, `pthread_mutex_unlock` | Thread safety |
| `getenv`, `abort` | Debug modes |
| `isatty` | Enable colors only in a terminal |

---

## 5. What happens at startup

1. The kernel loads the executable and hands control to the **dynamic loader** `ld.so` (`/lib64/ld-linux-x86-64.so.2` on x86_64).
2. The loader reads the program's dependency list (`NEEDED` entries) and locates each `.so`.
3. It maps the libraries into the process address space with `mmap`.
4. It **resolves symbols**: for each external name it finds a definition and writes the address into the tables.
5. It runs library constructors.
6. It passes control to the program, and `main` starts.

`ld` and `ld.so` are different programs. `ld` links files at build time, `ld.so` attaches libraries at runtime.

### The `malloc_boot` constructor

```c
__attribute__((constructor)) static void	malloc_boot(void)
{
	debug_init();
}
```

A function marked `constructor` runs automatically when the library is loaded, before `main`. It reads the `FT_MALLOC_*` environment variables once. The constructor's address is stored in the `.init_array` section.

`g_heap` and `g_malloc_mutex` are statically initialized, so they are usable even before the constructor runs.

---

## 6. How to use the library

### Option 1: link at build time

```sh
gcc -o test4 tests/test4.c -L. -lft_malloc
```

- `-L.` searches the current directory for libraries **at build time**;
- `-lft_malloc` links `libft_malloc.so`.

The binary records `NEEDED: libft_malloc.so` ahead of `libc.so.6`, so `malloc` calls go to our library. This option is required for `show_alloc_mem`, since libc has no such function.

`-L.` is not saved in the binary. The loader does not search the current directory by default, so running `./test4` fails:

```text
./test4: error while loading shared libraries: libft_malloc.so: cannot open shared object file: No such file or directory
```

Solutions:

```sh
LD_LIBRARY_PATH=. ./test4
./run_linux.sh ./test4
gcc -o test4 tests/test4.c -L. -lft_malloc -Wl,-rpath,"$PWD"
```

`-Wl,` passes the following argument to the linker. `-rpath` stores a search directory inside the binary (a `RUNPATH` or `RPATH` entry). This is how `tests/run.sh` builds the tests.

If a file path is passed directly, that path is recorded in `NEEDED`, because our library has no `SONAME`:

| Linked with | Recorded in `NEEDED` | Runs when |
|-------------|----------------------|-----------|
| `-L. -lft_malloc` | `libft_malloc.so` | `LD_LIBRARY_PATH` or `-rpath` is used |
| `/abs/path/libft_malloc.so` | `/abs/path/libft_malloc.so` | The file stays at that path |
| `./libft_malloc.so` | `./libft_malloc.so` | Started from the library's directory |

### Option 2: `LD_PRELOAD`

```sh
LD_PRELOAD=./libft_malloc.so ls
```

`LD_PRELOAD` asks the loader to load the given library before the others. No rebuild is needed.

The loader searches for a symbol in order and takes the **first** definition it finds:

```text
program → LD_PRELOAD libraries → regular dependencies (libc)
```

Our `malloc` is found before the system one, so every call reaches us. This technique is called **interposition**. It works because the function names and signatures match the system ones.

In `LD_PRELOAD=./libft_malloc.so` the path contains a `/`, so the loader opens the file directly. A bare file name requires `LD_LIBRARY_PATH`.

### `run_linux.sh`

```sh
#!/bin/sh
export LD_LIBRARY_PATH=.
export LD_PRELOAD=libft_malloc.so
$@
```

The script sets both variables and runs the given command. `LD_LIBRARY_PATH=.` points to the current directory, so run it from the project root. Child processes inherit the variables: in `./run_linux.sh /usr/bin/time -v ./test1` the library is loaded into both `time` and `test1`.

### What the tests use

| Tests | Build | Run |
|-------|-------|-----|
| `test_audit`, `test_bonuses`, `test_coverage` | Absolute path to the `.so` plus `-rpath` | Directly |
| `test0`–`test2` | Without the library | Directly to measure the system `malloc`, through `run_linux.sh` for ours |
| `test3`–`test5` | `-L. -lft_malloc` plus `-rpath` | Through `run_linux.sh` |

---

## 7. Pitfalls of replacing `malloc`

**Allocators cannot be mixed.** Our library and glibc keep separate heaps. Memory allocated by one cannot be properly freed by the other. That is why `malloc`, `free`, and `realloc` are replaced together.

**Not every allocation function is replaced.** The library defines only three. `calloc`, `reallocarray`, `posix_memalign`, `aligned_alloc`, `strdup`, and others stay in glibc and may allocate from the system heap. When such a pointer reaches us:

- `free` does not find the block and silently does nothing, leaking the memory;
- `realloc` returns `NULL`;
- with `FT_MALLOC_ABORT=1` the program terminates with `invalid free`.

As a result, some system tools may misbehave under `LD_PRELOAD`. In one run, GNU grep 3.11 failed with `memory exhausted` after calling `realloc` on a pointer from the system heap. `ls` and `cat` worked normally in the same environment. This does not affect `test0`–`test5`, which only use the three implemented functions.

**The allocator must not allocate internally.** Calling `malloc` from inside `malloc` would try to lock `g_malloc_mutex` again and block the thread forever. Output therefore goes through `write` and `libft` functions, avoiding `printf`, which may allocate memory itself.

**When `LD_PRELOAD` has no effect:**

- the program is statically linked (`ldd` reports `not a dynamic executable`);
- the program is setuid, such as `sudo`: the loader ignores these variables for security;
- the library is not found. The loader prints a warning and runs the program with the system `malloc`:

```text
ERROR: ld.so: object 'libft_malloc.so' from LD_PRELOAD cannot be preloaded (cannot open shared object file): ignored.
```

---

## 8. Useful commands

| Command | What it shows |
|---------|---------------|
| `ls -l libft_malloc*.so` | Library files and the symlink target |
| `file -L libft_malloc.so` | File type and architecture |
| `ldd libft_malloc.so` | Dependencies of the library |
| `ldd ./test3` | Whether the program finds our library |
| `nm -g libft_malloc.so` | External symbols |
| `nm -D --defined-only libft_malloc.so` | Exported dynamic symbols |
| `nm -D --undefined-only libft_malloc.so` | Symbols needed from elsewhere |
| `readelf -d ./test3` | `NEEDED` and `RUNPATH` entries |
| `LD_DEBUG=libs ./test3` | Where the loader looks for libraries |

To confirm the replacement works:

```sh
FT_MALLOC_VERBOSE=1 LD_PRELOAD=./libft_malloc.so ls 2>&1 | head
```

Lines like `● malloc(...) = 0x...` mean our allocator is being called. `tests/run.sh` checks it the same way.

---

## 9. Common errors

| Message | Cause | Fix |
|---------|-------|-----|
| `cannot find -lft_malloc` | The linker did not find the library | Run `make`, add `-L.` |
| `cannot open shared object file` | The loader did not find the library | Run through `run_linux.sh` from the root, or add `-rpath` |
| `cannot be preloaded ... ignored` | Wrong path in `LD_PRELOAD` | Check the path and the current directory |
| `recompile with -fPIC` | An object file was built without `-fPIC` | `make re` |
| `undefined reference to show_alloc_mem` | The library was not given at build time | Add `-L. -lft_malloc` at the end of the command |
| `wrong ELF class` or `file in wrong format` | The library was built for another architecture | `make re` on the current machine |

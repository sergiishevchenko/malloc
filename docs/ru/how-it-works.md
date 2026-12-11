# Как работает проект

Подробное описание устройства `ft_malloc`: общая картина, слои, потоки данных, затем разбор по подсистемам.  
Смежные доки: [`structures.md`](structures.md), [`block.md`](block.md), [`zone.md`](zone.md), [`debug.md`](debug.md), [`malloc.md`](malloc.md), [`free.md`](free.md), [`realloc.md`](realloc.md), [`mutex.md`](mutex.md), [`mmap-munmap.md`](mmap-munmap.md).

---

## 1. Задача проекта

Нужно заменить системный аллокатор своей shared-библиотекой:

| Функция | Обязательность |
|---------|----------------|
| `malloc` | да |
| `free` | да |
| `realloc` | да |
| `show_alloc_mem` | да |
| `show_alloc_mem_ex` | бонус |
| потокобезопасность | бонус |
| отладка (scribble, verbose, history) | бонус |

Память у ОС берётся только через **`mmap` / `munmap`**, не через libc `malloc`.

Результат сборки — `libft_malloc_<HOSTTYPE>.so` и симлинк `libft_malloc.so`. Программы либо линкуются с ним, либо подменяют аллокатор через `LD_PRELOAD` / `DYLD_INSERT_LIBRARIES`.

---

## 2. Как проект работает в целом

### 2.1. Одна фраза

`ft_malloc` — это **менеджер кучи в user space**: программа просит «дай N байт» / «забери указатель» / «измени размер», а библиотека сама ходит в ядро за крупными кусками (`mmap`), режет их на блоки, учитывает занятость, склеивает дыры и иногда отдаёт страницы обратно (`munmap`).

Системный `malloc` из libc делает по сути то же самое (сложнее и быстрее). Этот проект — учебная, читаемая версия той же идеи.

### 2.2. Где что живёт во время работы

```
┌─────────────────────────────────────────────────────────────┐
│  процесс (ls, тест, твоя программа)                         │
│                                                             │
│   код приложения ──вызов──► malloc / free / realloc         │
│                                │                            │
│                                ▼                            │
│   ┌─────────────────────────────────────────────────────┐   │
│   │  libft_malloc.so                                    │   │
│   │                                                     │   │
│   │  g_malloc_mutex  ← сериализация потоков             │   │
│   │  g_heap                                             │   │
│   │    ├── tiny  → [zone] → [zone] → …                  │   │
│   │    ├── small → [zone] → …                           │   │
│   │    ├── large → [zone] → …                           │   │
│   │    └── debug (флаги, history)                       │   │
│   │                                                     │   │
│   │  каждая zone = один регион mmap                     │   │
│   │    [t_zone][t_block|payload][t_block|payload]…      │   │
│   └─────────────────────────────────────────────────────┘   │
│                                │                            │
│                         mmap / munmap                       │
│                                ▼                            │
│                         ядро ОС (страницы RAM)              │
└─────────────────────────────────────────────────────────────┘
```

Важно разделить три уровня:

| Уровень | Кто | Что делает |
|---------|-----|------------|
| Приложение | твой C-код, `ls`, тесты | зовёт `malloc(32)` и получает `void *` |
| Аллокатор | `libft_malloc.so` | учёт блоков, политика TINY/SMALL/LARGE, мьютекс |
| Ядро | `mmap`/`munmap` | выдаёт/забирает целые регионы виртуальной памяти |

Приложение **не** знает про зоны и `t_block`. Ядро **не** знает про «блок на 32 байта». Вся «мелочёвка» — между ними, в `.so`.

### 2.3. Жизненный цикл запроса (вид сверху)

Любой публичный вход устроен одинаково:

1. **Войти под мьютекс** — в кучу одновременно только один поток.
2. **Сделать работу** в `*_unlocked` (поиск/нарезка/склейка/mmap).
3. **Опционально залогировать** (verbose).
4. **Выйти из мьютекса** и вернуть результат приложению.

```
приложение                аллокатор                         ОС
    │                         │                              │
    │  malloc(n) ────────────►│ lock                         │
    │                         │ классифицировать n           │
    │                         │ есть free-блок? ──да──► split│
    │                         │        │ нет                 │
    │                         │        ▼                     │
    │                         │   mmap(зона) ───────────────►│
    │                         │◄────── регион ───────────────│
    │                         │ split / пометить занятым     │
    │◄──── ptr ───────────────│ unlock                       │
```

`free` — зеркало: найти блок → пометить free → coalesce → иногда `munmap`.  
`realloc` — либо ужать/расширить на месте, либо «новый malloc + копирование + free».

### 2.4. Главная идея дизайна: зоны и блоки

Память устроена в два этажа метаданных:

1. **Зона (`t_zone`)** — один непрерывный `mmap`. Это «склад» одного класса размеров (или один LARGE-запрос).
2. **Блок (`t_block`)** — ячейка внутри склада: сколько байт payload, свободен ли, соседи слева/справа.

```
зона (mmap):
┌──────────┬────────────┬───────────┬────────────┬───────────┐
│ t_zone   │ t_block    │ payload   │ t_block    │ payload   │
│ header   │ (занят)    │ ← user    │ (free)     │           │
└──────────┴────────────┴───────────┴────────────┴───────────┘
```

Пользовательский указатель — **не** на `t_block`, а на байт сразу после заголовка блока.  
`free` по этому указателю восстанавливает заголовок (`ptr - sizeof(t_block)`) и проверяет, что блок настоящий.

Три списка зон в `g_heap` (TINY / SMALL / LARGE) — чтобы быстро решить, *где* искать место под новый размер, и чтобы LARGE можно было независимо отдавать ОС.

### 2.5. Политика размеров (зачем три класса)

| Запрос после align | Класс | Стратегия |
|--------------------|-------|-----------|
| ≤ 128 | TINY | общая большая зона, много мелких блоков |
| ≤ 1024 | SMALL | то же, но крупнее слоты |
| > 1024 | LARGE | отдельный mmap на каждый запрос |

Смысл:

- мелкие alloc’и очень частые → нельзя делать `mmap` на каждый;
- крупные редкие и большие → проще отдать целый регион и при `free` сразу `munmap`;
- пороги и «≥ 100 аллокаций на зону» — компромисс между числом syscall’ов и внутренним расходом памяти.

Выравнивание 16 байт — чтобы указатель подходил под любые обычные типы (и чтобы нарезка блоков была предсказуемой).

### 2.6. Как подсистемы связаны

Проект читается как конвейер слоёв (снизу вверх):

```
size.c          «сколько байт / какой класс / размер зоны»
     ▲
block.c         «нарезка, поиск free, coalesce, find_block»
     ▲
zone.c          «mmap/munmap, списки зон»
     ▲
malloc/free/realloc.c   «публичная политика + мьютекс»
     ▲
show_*/debug/utils      «наблюдаемость»
```

- `malloc` не вызывает `mmap` напрямую — он просит `create_zone` / `create_large_zone`.
- `free` не вызывает `munmap` напрямую — только `try_unmap_zone`, если зона пуста.
- `realloc` не дублирует логику allocate/free — зовёт `malloc_unlocked` / `free_unlocked`.
- `show_alloc_mem` не меняет кучу — только читает те же списки под тем же мьютексом.

Глобалы (`g_heap`, `g_malloc_mutex`) живут в `malloc.c` и видны остальным через `ft_malloc.h`.

### 2.6.1. Полная карта функций и взаимодействий

Ниже — все функции проекта: кто кого зовёт и зачем. Сначала общая схема по слоям, потом отдельные пути (`malloc` / `free` / `realloc` / show), в конце — таблица-справочник.

#### Общая схема (все модули)

```mermaid
flowchart TB
  subgraph APP["приложение"]
    U["malloc / free / realloc / show_alloc_mem*"]
  end

  subgraph API["публичный API + мьютекс"]
    M["malloc"]
    F["free"]
    R["realloc"]
    S["show_alloc_mem"]
    SX["show_alloc_mem_ex"]
    MU["malloc_unlocked"]
    FU["free_unlocked"]
    RU["realloc_unlocked"]
  end

  subgraph SIZE["size.c — размеры"]
    AS["align_size\nвыровнять size под 16"]
    PS["get_page_size\nразмер страницы ОС"]
    ZT["zone_type_for_size\nTINY/SMALL/LARGE"]
    ZS["zone_size_for\nсколько mmap для TINY/SMALL"]
  end

  subgraph ZONE["zone.c — зоны / mmap"]
    CZ["create_zone\nmmap + один FREE-блок"]
    CL["create_large_zone\nmmap под один LARGE"]
    IZ["init_zone_block\nпервый FREE на всю зону"]
    PZ["push_zone\nвставить зону по адресу"]
    RZ["remove_zone\nубрать из списка"]
    ZE["zone_is_empty\nвсе блоки free?"]
    TU["try_unmap_zone\nпустую зону → munmap"]
  end

  subgraph BLOCK["block.c — блоки"]
    B2P["block_to_ptr\nheader → payload"]
    P2B["ptr_to_block\npayload → header"]
    FFB["find_free_block\nfirst-fit в зоне"]
    SB["split_block\nотрезать нужный size"]
    CB["coalesce_block\nсклеить соседние free"]
    BIZ["block_in_zone\nадрес внутри mmap?"]
    VIZ["validate_in_zone\nтройная проверка ptr"]
    FB["find_block\nлегальный ли ptr"]
    FZ["find_zone_for_block\nкакая зона владеет"]
  end

  subgraph DBG["debug.c — отладка"]
    DI["debug_init"]
    DSA["debug_scribble_alloc"]
    DSF["debug_scribble_free"]
    DOA["debug_on_alloc"]
    DOF["debug_on_free"]
    DVA["debug_verbose_alloc"]
    DVF["debug_verbose_free"]
    DVR["debug_verbose_realloc"]
    DA["debug_abort"]
    DPH["debug_print_history"]
  end

  subgraph SHOW["show + utils"]
    SZ["show_zone / show_zone_list"]
    SZX["show_zone_ex / show_list_ex"]
    UT["ft_put* / hexdump_mem / zone_color"]
  end

  U --> M & F & R & S & SX
  M --> MU
  F --> FU
  R --> RU
  M -.-> DVA
  F -.-> DVF
  R -.-> DVR

  MU --> DI & ZT & AS
  MU -->|TINY/SMALL| AI["alloc_in_zone"]
  MU -->|LARGE| AL["alloc_large"]
  AI --> FFB & SB & B2P & CZ & PZ & DSA & DOA
  AL --> CL & PZ & B2P & DSA & DOA
  CZ --> ZS & IZ
  CL --> AS & PS

  FU --> DI & FB & DA & DOF & DSF & FZ & CB & TU
  FB --> P2B & VIZ
  VIZ --> BIZ & B2P
  FZ --> BIZ
  TU --> ZE & RZ

  RU --> DI & FB & DA & AS & SB & MU & FU

  S --> SZ --> B2P & UT
  SX --> DI & SZX & DPH
  SZX --> B2P & UT
  DPH --> UT
  DSA & DSF & DVA & DVF & DVR & DA --> UT
```

Стрелка `A → B` = `A` вызывает `B`. Пунктир — verbose-лог вокруг unlocked-работы.

#### Путь `malloc` (кто кого дергает)

```
приложение
    │
    ▼
malloc ──lock──► malloc_unlocked ──unlock──► debug_verbose_alloc
                      │
          ┌───────────┼────────────────┐
          ▼           ▼                ▼
     debug_init  zone_type_for_size  align_size
                      │
           ┌──────────┴──────────┐
           ▼                     ▼
     alloc_in_zone          alloc_large
           │                     │
           ├─ find_free_block    ├─ create_large_zone
           │      │              │      ├─ align_size
           │      │ нет          │      └─ get_page_size
           │      ▼              ├─ push_zone
           │ create_zone         ├─ block_to_ptr
           │  ├─ zone_size_for   ├─ debug_scribble_alloc
           │  ├─ mmap            └─ debug_on_alloc
           │  └─ init_zone_block
           ├─ push_zone
           ├─ split_block ──► block_to_ptr / align_size
           ├─ block_to_ptr
           ├─ debug_scribble_alloc
           └─ debug_on_alloc
```

```mermaid
sequenceDiagram
  participant App as приложение
  participant M as malloc
  participant MU as malloc_unlocked
  participant Z as zone/block
  participant OS as ОС mmap

  App->>M: malloc(n)
  M->>M: lock
  M->>MU: malloc_unlocked(n)
  MU->>MU: debug_init / align / type
  alt TINY/SMALL и есть free
    MU->>Z: find_free_block + split_block
    Z-->>MU: block
  else нужна новая зона
    MU->>Z: create_zone / create_large_zone
    Z->>OS: mmap
    OS-->>Z: регион
    MU->>Z: push_zone + split
  end
  MU->>Z: block_to_ptr
  MU-->>M: ptr
  M->>M: debug_verbose_alloc + unlock
  M-->>App: ptr
```

#### Путь `free`

```
приложение
    │
    ▼
free ──► debug_verbose_free ──► free_unlocked
                                      │
                    ┌─────────────────┼──────────────────┐
                    ▼                 ▼                  ▼
               debug_init        find_block          (если ок)
                    │                 │
                    │         ptr_to_block
                    │         validate_in_zone
                    │           ├─ block_in_zone
                    │           └─ block_to_ptr
                    │                 │
                    │            NULL? ──► debug_abort("invalid free")
                    │            free? ──► debug_abort("double free")
                    ▼
              debug_on_free
              debug_scribble_free
              block->free = 1
              find_zone_for_block ──► block_in_zone
              coalesce_block
              try_unmap_zone
                    ├─ zone_is_empty?
                    ├─ remove_zone
                    └─ munmap
```

```mermaid
sequenceDiagram
  participant App as приложение
  participant F as free
  participant FU as free_unlocked
  participant B as block.c
  participant Z as zone.c
  participant OS as ОС munmap

  App->>F: free(ptr)
  F->>F: lock + verbose
  F->>FU: free_unlocked(ptr)
  FU->>B: find_block(ptr)
  alt ptr невалиден / double free
    FU->>FU: debug_abort
  else ок
    FU->>FU: scribble + free=1
    FU->>B: find_zone_for_block + coalesce_block
    FU->>Z: try_unmap_zone
    opt зона пустая и не единственная TINY/SMALL
      Z->>OS: munmap
    end
  end
  F->>F: unlock
```

#### Путь `realloc`

```
realloc ──lock──► realloc_unlocked ──► debug_verbose_realloc + unlock
                         │
         ptr==NULL ──────► malloc_unlocked
         size==0 ────────► free_unlocked → NULL
                         │
                    find_block ──NULL──► debug_abort
                         │
         size ≤ block ───► split_block → тот же ptr
                         │
         next free хватает ► «съесть» next + split_block
                         │
         иначе ──────────► malloc_unlocked
                            memcpy
                            free_unlocked
```

#### Путь `show_alloc_mem` / `show_alloc_mem_ex`

```
show_alloc_mem                    show_alloc_mem_ex
    │                                 │
    ├─ lock                           ├─ lock
    ├─ show_zone_list(tiny/small/large)
    │     └─ show_zone                ├─ debug_init
    │           ├─ zone_color         ├─ show_list_ex
    │           ├─ block_to_ptr       │     └─ show_zone_ex
    │           └─ ft_puthex/ulong    │           ├─ block_to_ptr
    ├─ Total                          │           ├─ hexdump_mem
    └─ unlock                         │           └─ ft_put*
                                      ├─ debug_print_history
                                      └─ unlock
```

#### Слои снизу вверх (ASCII)

```
┌──────────────────────────────────────────────────────────────────────────┐
│ ПРИЛОЖЕНИЕ                                                               │
│   malloc  free  realloc  show_alloc_mem  show_alloc_mem_ex               │
└───────────────────────────────┬──────────────────────────────────────────┘
                                │ lock / unlock (g_malloc_mutex)
┌───────────────────────────────▼──────────────────────────────────────────┐
│ ПОЛИТИКА  malloc_unlocked · free_unlocked · realloc_unlocked             │
│           alloc_in_zone · alloc_large · zone_list_for                    │
└───────┬─────────────────────────┬───────────────────────────┬────────────┘
        │                         │                           │
┌───────▼────────┐    ┌───────────▼──────────┐    ┌───────────▼────────────┐
│ block.c        │    │ zone.c               │    │ size.c                 │
│ find/split/    │    │ create/push/unmap    │    │ align / type /         │
│ coalesce/      │◄──►│ init_zone_block      │◄──►│ zone_size / page       │
│ validate       │    │                      │    │                        │
└───────┬────────┘    └───────────┬──────────┘    └────────────────────────┘
        │                         │
        │                    mmap / munmap
        │                         ▼
┌───────▼──────────────────────────────────────────────────────────────────┐
│ debug.c + utils.c + show_*                                               │
│ scribble · verbose · abort · history · ft_put* · hexdump                 │
└──────────────────────────────────────────────────────────────────────────┘
```

#### Таблица всех функций

| Функция | Файл | Кратко | Кто вызывает | Кого вызывает |
|---------|------|--------|--------------|---------------|
| `malloc` | malloc.c | публичный вход, мьютекс | приложение | `malloc_unlocked`, `debug_verbose_alloc` |
| `malloc_unlocked` | malloc.c | выделить без lock | `malloc`, `realloc_unlocked` | `debug_init`, `align_size`, `zone_type_for_size`, `alloc_in_zone` / `alloc_large` |
| `alloc_in_zone` | malloc.c | TINY/SMALL: найти/создать зону, split | `malloc_unlocked` | `zone_list_for`, `align_size`, `find_free_block`, `split_block`, `create_zone`, `push_zone`, `block_to_ptr`, scribble/on_alloc |
| `alloc_large` | malloc.c | LARGE: отдельный mmap | `malloc_unlocked` | `create_large_zone`, `push_zone`, `block_to_ptr`, scribble/on_alloc |
| `zone_list_for` | malloc.c | указатель на tiny/small/large | `alloc_in_zone` | — |
| `free` | free.c | публичный вход, мьютекс | приложение | `debug_verbose_free`, `free_unlocked` |
| `free_unlocked` | free.c | освободить без lock | `free`, `realloc_unlocked` | `debug_init`, `find_block`, `debug_abort`, `debug_on_free`, `debug_scribble_free`, `find_zone_for_block`, `coalesce_block`, `try_unmap_zone` |
| `realloc` | realloc.c | публичный вход, мьютекс | приложение | `realloc_unlocked`, `debug_verbose_realloc` |
| `realloc_unlocked` | realloc.c | ужать / вырастить / перенести | `realloc` | `debug_init`, `malloc_unlocked`, `free_unlocked`, `find_block`, `debug_abort`, `align_size`, `split_block` |
| `block_to_ptr` | block.c | header → payload | malloc/show/validate/split | — |
| `ptr_to_block` | block.c | payload → header (без проверки) | `find_block` | — |
| `find_free_block` | block.c | first-fit free ≥ size | `alloc_in_zone` | — |
| `split_block` | block.c | отрезать size, хвост → новый free | malloc/realloc | `align_size`, `block_to_ptr` |
| `coalesce_block` | block.c | склеить free-соседей | `free_unlocked` | — |
| `block_in_zone` | block.c | адрес блока в диапазоне зоны? | `validate_in_zone`, `find_zone_for_block` | — |
| `validate_in_zone` | block.c | диапазон + ptr совпал + есть в списке | `find_block` | `block_in_zone`, `block_to_ptr` |
| `find_block` | block.c | легитимный ли user-ptr | free/realloc | `ptr_to_block`, `validate_in_zone` |
| `find_zone_for_block` | block.c | какая зона владеет блоком | `free_unlocked` | `block_in_zone` |
| `init_zone_block` | zone.c | первый FREE на всю зону | `create_zone` | — |
| `create_zone` | zone.c | mmap TINY/SMALL | `alloc_in_zone` | `zone_size_for`, `mmap`, `init_zone_block` |
| `create_large_zone` | zone.c | mmap под один LARGE | `alloc_large` | `align_size`, `get_page_size`, `mmap` |
| `push_zone` | zone.c | вставить зону в список по адресу | alloc_* | — |
| `remove_zone` | zone.c | убрать зону из списка | `try_unmap_zone` | — |
| `zone_is_empty` | zone.c | все блоки free? | `try_unmap_zone` | — |
| `try_unmap_zone` | zone.c | пустую зону вернуть ОС | `free_unlocked` | `zone_is_empty`, `remove_zone`, `munmap` |
| `align_size` | size.c | округлить вверх до 16 | malloc/realloc/split/large | — |
| `get_page_size` | size.c | page size ОС | `zone_size_for`, `create_large_zone` | — |
| `zone_type_for_size` | size.c | TINY/SMALL/LARGE | `malloc_unlocked` | — |
| `zone_size_for` | size.c | размер TINY/SMALL зоны | `create_zone` | `get_page_size` |
| `debug_init` | debug.c | один раз прочитать env | unlocked/show_ex | `getenv` |
| `debug_scribble_alloc` | debug.c | залить 0xAA | alloc_* | `ft_memset` |
| `debug_scribble_free` | debug.c | залить 0x55 | `free_unlocked` | `ft_memset` |
| `debug_on_alloc` | debug.c | запись в history | alloc_* | — |
| `debug_on_free` | debug.c | used=0 в history | `free_unlocked` | — |
| `debug_abort` | debug.c | сообщение + abort | free/realloc | `ft_put*` |
| `debug_verbose_*` | debug.c | лог операции в stderr | публичные API | `ft_put*` |
| `debug_print_history` | debug.c | печать живых записей | `show_alloc_mem_ex` | `ft_put*` |
| `show_alloc_mem` | show_alloc_mem.c | дамп занятых блоков | приложение | `show_zone_list` |
| `show_zone_list` | show_alloc_mem.c | обойти список зон | `show_alloc_mem` | `show_zone` |
| `show_zone` | show_alloc_mem.c | печать used-блоков зоны | `show_zone_list` | `block_to_ptr`, `zone_color`, `ft_put*` |
| `show_alloc_mem_ex` | show_alloc_mem_ex.c | дамп + free + hexdump + history | приложение | `debug_init`, `show_list_ex`, `debug_print_history` |
| `show_list_ex` | show_alloc_mem_ex.c | обойти список зон (ex) | `show_alloc_mem_ex` | `show_zone_ex` |
| `show_zone_ex` | show_alloc_mem_ex.c | used/free + hexdump | `show_list_ex` | `block_to_ptr`, `hexdump_mem`, `ft_put*` |
| `ft_putstr` / `ft_puthex` / `ft_putulong` | utils.c | печать в stdout | show/debug | — |
| `ft_put*_fd` / `ft_putstyle*` | utils.c | печать/цвет в fd | debug verbose/abort | `ft_color_enabled` |
| `zone_color` | utils.c | цвет метки TINY/SMALL/LARGE | show_* | — |
| `hexdump_mem` | utils.c | hexdump куска памяти | `show_zone_ex` | `ft_put*` |
| `ft_color_enabled` | utils.c | isatty → можно ли ANSI | `ft_putstyle_fd` | — |
| `hex_digit` | utils.c | nibble → символ | `ft_puthex_fd`, `hexdump_mem` | — |

#### Как читать эту карту на защите

1. Сверху всегда публичный API + мьютекс.  
2. Реальная работа — в `*_unlocked`.  
3. Память у ОС берут только `create_zone` / `create_large_zone`; отдают — только `try_unmap_zone`.  
4. Валидация указателя — только через `find_block` (не голый `ptr - 1`).  
5. Debug и show **не** меняют структуру кучи (кроме abort, который убивает процесс).

### 2.7. Потоки: что параллельно, что нет

Снаружи процесс может быть многопоточным.  
Внутри аллокатора все операции над кучей **сериализованы** одним `g_malloc_mutex`:

- два `malloc` не режут один блок одновременно;
- `realloc` целиком (включая внутренний malloc+free) — одна критическая секция;
- дамп не бежит по списку, который параллельно перешивают.

Цена: аллокации стоят в очереди друг за другом. Для учебного аллокатора это нормальный обмен сложности на корректность. Подробнее — [`mutex.md`](mutex.md).

### 2.8. Как библиотека попадает в чужой процесс

Сборка даёт `.so` с экспортируемыми символами `malloc`, `free`, `realloc`, …

Два способа использования:

1. **Линковка** — тест явно линкуется с `libft_malloc.so` (`tests/run.sh`).
2. **Preload** — динамический загрузчик подсовывает твою `.so` *раньше* libc; `ls` думает, что зовёт обычный `malloc`, а попадает в твой.

Пока символы совпадают по имени и ABI (`void *malloc(size_t)` и т.д.), подмена прозрачна. Состояние кучи при этом **твоё** (`g_heap`), не куча glibc — поэтому смешивать «часть alloc в libc, free в ft_malloc» нельзя: отсюда и идея preload всего аллокатора целиком.

### 2.9. Что происходит от старта процесса до первого malloc

1. Загрузчик мапит `.so` в процесс.
2. `g_heap = {0}` — списки зон пустые, debug не инициализирован.
3. `g_malloc_mutex` уже готов (`PTHREAD_MUTEX_INITIALIZER`).
4. Первый `malloc`:
   - lock;
   - `debug_init()` читает env (один раз);
   - зон ещё нет → `mmap` новой TINY/SMALL/LARGE зоны;
   - нарезка блока → return;
   - unlock.
5. Дальнейшие мелкие alloc’и часто обходятся **без** нового `mmap`: first-fit по уже существующим зонам.

То есть куча «вырастает по требованию», а не резервируется при старте.

### 2.10. Что происходит при free «до нуля»

- Блоки помечаются свободными и сливаются (coalesce), но mapping TINY/SMALL может остаться — особенно последняя зона типа (кэш).
- LARGE при полном free обычно сразу `munmap`.
- Процесс после многих alloc/free не обязан вернуться к нулю виртуальной памяти: кэш одной зоны — ожидаемое поведение, не обязательно утечка логики аллокатора.

### 2.11. Ментальная модель для отладки

Когда что-то ломается, полезно задавать вопросы по слоям:

1. **Указатель валидный?** `find_block` его находит? (invalid / double free)
2. **Класс размера верный?** не уехал ли запрос в LARGE из-за align?
3. **Зона ещё замаплена?** не use-after-unmap?
4. **Списки целы?** после split/coalesce `prev`/`next` согласованы?
5. **Гонка?** забытый lock на новом публичном пути?
6. **Preload?** точно вызывается твоя `.so`, а не libc?

`FT_MALLOC_SCRIBBLE` / `VERBOSE` / `ABORT` и `show_alloc_mem_ex` как раз помогают отвечать на эти вопросы без отладчика.

### 2.12. Чего проект сознательно не делает

Чтобы не ждать от кода лишнего:

- нет per-thread arena и lock-free структур — один глобальный мьютекс;
- нет binning’а в стиле glibc (много корзин точных размеров) — линейный first-fit по зоне;
- нет `calloc` / `posix_memalign` как отдельных экспортов (если не добавлены отдельно);
- нет возврата «дырки посередине» зоны через частичный `munmap` — только зона целиком;
- печать дампа своим кодом, а не `printf`, чтобы при preload меньше ловить рекурсию в чужой malloc.

Это всё ещё полноценный аллокатор по контракту API, но с простой внутренней политикой.

---

## 3. Карта файлов

```
includes/ft_malloc.h   — типы, константы, прототипы
src/
  size.c               — align, page size, классификация TINY/SMALL/LARGE
  block.c              — split, find, coalesce, валидация указателя
  zone.c               — mmap зон, списки, munmap
  malloc.c             — g_heap, мьютекс, публичный malloc
  free.c               — публичный free
  realloc.c            — публичный realloc
  show_alloc_mem.c     — дамп занятых блоков
  show_alloc_mem_ex.c  — расширенный дамп + free-блоки + hexdump
  debug.c              — env-флаги, история, scribble, abort
  utils.c              — печать hex/чисел/цветов
libft/                 — ft_memcpy, ft_memset, ft_putstr_fd, …
tests/                 — юнит-сьюты + run.sh
```

Публичные функции берут `g_malloc_mutex` и зовут `*_unlocked`. Внутренние пути (`realloc` → `malloc`/`free`) не лочат повторно — иначе был бы deadlock.

---

## 4. Модель памяти

### Три класса

После выравнивания размер попадает в один из классов:

| Класс | Payload | Где живёт |
|-------|---------|-----------|
| TINY  | ≤ 128 байт | общие зоны ≥ 100 слотов |
| SMALL | ≤ 1024 байт | общие зоны ≥ 100 слотов |
| LARGE | > 1024 байт | отдельный `mmap` на каждый запрос |

Пороги: `TINY_MAX`, `SMALL_MAX`. Минимум слотов: `MIN_ALLOCATIONS` (100). Выравнивание payload: `ALIGNMENT` (16).

### Иерархия

```
g_heap
  tiny  → zone → zone → …
  small → zone → zone → …
  large → zone → zone → …

один zone (один mmap):
  [ t_zone ][ t_block | payload ][ t_block | payload ]…
```

- Список зон одного типа — односвязный, **отсортирован по адресу** (`push_zone`).
- Список блоков внутри зоны — **двусвязный** (`prev`/`next`), блоки лежат подряд в том же mapping’е.
- Указатель пользователю = адрес сразу после заголовка блока: `block + 1`.

### Зачем зоны

`mmap` дорогой. TINY/SMALL заранее берут большую страницу(ы) и режут её на блоки. LARGE не кладут в общую кучу: большой кусок после `free` сразу возвращают ОС.

---

## 5. Жизненный цикл зоны

### Создание TINY/SMALL — `create_zone`

1. `zone_size_for(type)` считает нужный байтовый размер:
   - слот = `sizeof(t_block) + max_payload`;
   - нужно = `sizeof(t_zone) + 100 * slot`;
   - округление вверх до page size.
2. `mmap(MAP_ANON | MAP_PRIVATE)`.
3. Заполняется заголовок `t_zone`.
4. `init_zone_block`: сразу за зоной один **свободный** блок на всю оставшуюся площадь.

Дальше `malloc` режет этот блок через `split_block`.

### Создание LARGE — `create_large_zone`

1. Выровнять запрошенный size.
2. `total = sizeof(t_zone) + sizeof(t_block) + size`, вверх до страницы.
3. `mmap`.
4. Один блок, сразу **занятый** (`free = 0`).

### Удаление — `try_unmap_zone`

Вызывается из `free` после coalesce:

1. Если в зоне есть хоть один занятый блок — ничего не делать.
2. TINY/SMALL: если это **единственная** зона этого типа — **оставить** (кэш под следующие alloc).
3. Иначе выкинуть из списка и `munmap`.
4. LARGE: пустая зона всегда unmap.

---

## 6. Операции над блоками

### Выравнивание — `align_size` (`size.c`)

```
aligned = (size + 15) & ~15
```

`size == 0` → `ALIGNMENT`. При переполнении `size_t` → `0` (сигнал ошибки наверх).

### Split — `split_block`

Если в блоке хватает места на:

- нужный payload, **и**
- ещё один `t_block`, **и**
- минимальный хвост `ALIGNMENT`,

то хвост становится новым свободным блоком справа. Иначе блок отдаётся целиком (внутренняя фрагментация).

### First-fit — `find_free_block`

Линейный обход `zone->blocks`: первый с `free && size >= need`.

### Coalesce — `coalesce_block` (в `block.c`)

При `free`:

1. если справа свободный — поглотить его;
2. если слева свободный — поглотить текущий влево и вернуть левый блок.

Так дыры сливаются, и следующий `malloc` снова может взять крупный кусок.

### Поиск по указателю — `find_block`

Нельзя слепо сделать `ptr - sizeof(t_block)`:

1. кандидат = `ptr_to_block(ptr)`;
2. обойти TINY/SMALL/LARGE;
3. проверить, что адрес кандидата внутри mapping зоны;
4. что `block_to_ptr(candidate) == ptr`;
5. что блок реально есть в списке зоны.

Иначе invalid free/realloc ловятся явно.

---

## 7. Путь `malloc`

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
      обход существующих зон, find_free_block
      если нашли: split → free=0 → return
      иначе: create_zone → push → split → return
  verbose log
  unlock
```

Ключевые детали:

- `malloc(0)` внутри становится запросом на 1 байт → после align минимум 16.
- Зоны вставляются в список по возрастанию адреса — удобно для предсказуемого дампа.
- После allocate: scribble `0xAA` (если включено) и запись в history.

---

## 8. Путь `free`

```
free(ptr)
  lock
  free_unlocked
    NULL → return
    find_block → нет? abort("invalid free")
    уже free? abort("double free")
    history + scribble 0x55
    free = 1
    coalesce_block
    try_unmap_zone
  unlock
```

`free(NULL)` безопасен. После успешного free старый указатель использовать нельзя (при scribble память залита `0x55` — проще ловить use-after-free).

---

## 9. Путь `realloc`

```
realloc(ptr, size)
  lock
  realloc_unlocked
    ptr == NULL     → malloc_unlocked(size)
    size == 0       → free_unlocked(ptr); NULL
    find_block      → нет? abort / NULL
    aligned <= old  → split; same ptr          // ужать
    next free хватает → слить next; split; same ptr  // вырасти на месте
    иначе → malloc; memcpy(min); free; new ptr // перенос
  unlock
```

При неудачном переносе (`malloc` вернул `NULL`) старый блок **не** трогается — стандартное требование.

In-place рост смотрит только на **правого** соседа: слияние с левым сдвинуло бы payload.

---

## 10. Потоки

Один глобальный `pthread_mutex_t g_malloc_mutex`:

- любая публичная операция с кучей под ним;
- `show_alloc_mem*` тоже лочат — дамп консистентен;
- внутри `*_unlocked` повторный lock запрещён по задумке.

Это простая и корректная модель (один большой lock), не самая параллельная: потоки сериализуются на каждой аллокации.

---

## 11. Отладка (`debug.c`)

`debug_init()` читает env один раз:

| Переменная | Эффект |
|------------|--------|
| `FT_MALLOC_SCRIBBLE=1` | alloc → `0xAA`, free → `0x55` |
| `FT_MALLOC_VERBOSE=1` | лог malloc/free/realloc |
| `FT_MALLOC_ABORT=1` | `abort()` на invalid/double free |
| `FT_MALLOC_STACK=1` | короткие backtrace в history |
| `FT_MALLOC_NOCOLOR=1` | без ANSI (тесты / вывод) |

История — кольцо из 64 `t_alloc_record`. Печать: `debug_print_history` / часть `show_alloc_mem_ex`.

---

## 12. Дамп памяти

### `show_alloc_mem`

Для каждой зоны TINY → SMALL → LARGE печатает только **занятые** блоки:

```
TINY : 0x...
0xA - 0xB : N bytes
Total : T bytes
```

Формат: тип зоны, адрес зоны, диапазоны занятых блоков и итоговый Total.

### `show_alloc_mem_ex`

Бонус: размер mapping’а зоны, пометка `[free]` / `[used]`, hexdump содержимого, при необходимости история.

Вывод идёт через свои `ft_put*` / цвета из `utils.c`, не через `printf` аллокатора (чтобы не рекурсивно звать `malloc` из libc при preload — в проекте печать своя/libft).

---

## 13. Сборка и подмена

```sh
make          # .so + symlink
make test     # ./tests/run.sh
```

`HOSTTYPE` = `uname -m`_`uname -s`. Флаги: `-fPIC -shared -pthread`, линковка с `libft.a`.

Preload (смысл теста «как настоящий malloc»):

```sh
# Linux
LD_PRELOAD=./libft_malloc.so ls

# macOS
DYLD_INSERT_LIBRARIES=./libft_malloc.so DYLD_FORCE_FLAT_NAMESPACE=1 ls
```

Динамический линкер резолвит символы `malloc`/`free`/`realloc` в вашу библиотеку раньше системной.

---

## 14. Сквозной пример

```c
char *a = malloc(32);   // TINY
char *b = malloc(200);  // SMALL
char *c = malloc(4096); // LARGE
free(a);
b = realloc(b, 50);     // ужать на месте (split)
free(b);
free(c);                // munmap large-зоны
show_alloc_mem();
```

Что происходит внутри (упрощённо):

1. Первый TINY: нет зон → `mmap` большой TINY-зоны → один free-блок → split под 32 (align 32) → занятый + хвост free.
2. SMALL: отдельный список/зона по тому же принципу.
3. LARGE: свой `mmap`, один occupied block.
4. `free(a)` → free=1 → coalesce с хвостом, если он ещё free → возможно один большой free снова.
5. `realloc(b, 50)` → aligned ≤ old → split, тот же указатель.
6. `free(c)` → зона пуста → `munmap`.

---

## 15. Инварианты (на что опирается код)

1. Payload всегда с выровненного адреса; `block->size` кратен 16 (после align/split).
2. Блоки одной зоны не пересекаются и покрывают область после `t_zone` (с учётом заголовков).
3. `block->free` отражает реальное состояние; double free детектится до повторной порчи списка.
4. Указатель пользователя валиден iff `find_block` его находит.
5. Пока удерживается `g_malloc_mutex`, структура кучи не меняется из других потоков.
6. Единственная «вечная» TINY/SMALL зона каждого типа может оставаться пустой — это не утечка mapping’а навсегда в смысле бага, а кэш; large так не кэшируется.

---

## 16. Порядок чтения кода

1. Этот файл, **§2** — общая картина  
2. `includes/ft_malloc.h` + [`structures.md`](structures.md)  
3. `src/size.c` → `block.c` → `zone.c`  
4. `malloc.c` → `free.c` → `realloc.c`  
5. `show_alloc_mem*.c`, `debug.c`, `utils.c`  
6. [`mutex.md`](mutex.md), [`mmap-munmap.md`](mmap-munmap.md)  
7. `tests/run.sh` и сьюты

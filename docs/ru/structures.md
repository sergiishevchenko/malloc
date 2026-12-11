# Структуры проекта

Все типы объявлены в `includes/ft_malloc.h`. Ниже — зачем каждый нужен, как выглядит в памяти и на одном сквозном примере.

Смежные доки: [`block.md`](block.md), [`zone.md`](zone.md), [`debug.md`](debug.md), [`how-it-works.md`](how-it-works.md).

---

## Общая картина

```
g_heap
  |
  +-- tiny  --> [t_zone] --> [t_zone] --> ...
  |                |
  |                +-- blocks --> [t_block] <-> [t_block] <-> ...
  |                                  |
  |                                  +-- сразу после header: payload (ptr юзера)
  |
  +-- small --> [t_zone] --> ...
  +-- large --> [t_zone] --> ...
  +-- debug
         |
         +-- history[64]  (t_alloc_record)
```

Память зоны — один непрерывный `mmap`: сначала `t_zone`, потом блоки подряд.

### Сквозной пример

В примерах ниже: `sizeof(t_zone) = 32`, `sizeof(t_block) = 32` (типичный LP64).

```c
char *a = malloc(32);    /* TINY  */
char *b = malloc(64);    /* TINY  */
char *c = malloc(2000);  /* LARGE */
```

После этого куча выглядит так:

```
g_heap.tiny  --> ZoneT @ 0x1000
g_heap.small --> NULL
g_heap.large --> ZoneL @ 0x5000

ZoneT (mmap 0x1000 .. 0x1000+zone_size):
  [ t_zone | BlockA USED 32 | BlockB USED 64 | BlockC FREE ... ]

ZoneL (mmap 0x5000 .. 0x5000+4096):
  [ t_zone | BlockL USED 2000 | padding ]
```

Адреса payload:

```
a = 0x1040     (header A @ 0x1020)
b = 0x1080     (header B @ 0x1060)
c = 0x5040     (header L @ 0x5020)
```

Как считаются адреса в ZoneT:

```
0x1000  t_zone          32 байта
0x1020  header A        32 байта
0x1040  payload A       32 байта   <-- a
0x1060  header B        32 байта
0x1080  payload B       64 байта   <-- b
0x10C0  header C        32 байта
0x10E0  payload C       FREE хвост
```

---

## `t_zone_type` (enum)

```c
typedef enum e_zone_type
{
	ZONE_TINY = 0,
	ZONE_SMALL = 1,
	ZONE_LARGE = 2
}	t_zone_type;
```

```
size (после align)
|
0 -------- 128 -------- 1024 -------- ...
|  TINY=0  |  SMALL=1   |    LARGE=2
```

| Значение | Условие | Смысл |
|----------|---------|--------|
| `ZONE_TINY` | `size <= 128` | общие зоны, много мелких блоков |
| `ZONE_SMALL` | `size <= 1024` | общие зоны, средние блоки |
| `ZONE_LARGE` | `size > 1024` | отдельный mmap на запрос |

В примере: `a`/`b` → TINY, `c` → LARGE.

---

## `t_block`

```c
typedef struct s_block
{
	size_t			size;
	size_t			free;
	struct s_block	*next;
	struct s_block	*prev;
}	t_block;
```

Юзер **не** видит header: `malloc` возвращает `(void *)(block + 1)`.

### Поля в памяти (32 байта)

```
+--------+--------+--------+--------+
| size   | free   | next*  | prev*  |
| 8 байт | 8 байт | 8 байт | 8 байт |
+--------+--------+--------+--------+
0        8        16       24       32
```

| Поле | Смысл |
|------|--------|
| `size` | размер **payload** (без header), кратен 16 |
| `free` | `0` = занят, `1` = свободен |
| `next` | следующий блок в зоне |
| `prev` | предыдущий блок |

### Header + payload

```
0x1020                0x1040                0x1060
|                     |                     |
+---------------------+---------------------+
| header A            | payload A (32)      |
| size=32 free=0      | <-- сюда указывает a|
| next=0x1060         |                     |
| prev=NULL           |                     |
+---------------------+---------------------+
```

### Три блока после `malloc(32)` + `malloc(64)`

Список:

```
blocks --> BlockA --> BlockB --> BlockC --> NULL
             |          |          |
           USED 32    USED 64    FREE хвост
             |          |
             a          b
```

Значения полей:

```
BlockA @ 0x1020
  size = 32
  free = 0
  next = 0x1060   (BlockB)
  prev = NULL

BlockB @ 0x1060
  size = 64
  free = 0
  next = 0x10C0   (BlockC)
  prev = 0x1020   (BlockA)

BlockC @ 0x10C0
  size = (остаток зоны)
  free = 1
  next = NULL
  prev = 0x1060   (BlockB)
```

Линейно в RAM:

```
[t_zone][A hdr|A pay][B hdr|B pay....][C hdr|C free........]
         ^            ^
       blocks       A->next
```

### Инварианты

- `ptr_to_block(ptr) = (t_block *)ptr - 1`
- при `free` блок не удаляется из памяти — меняется `free` (+ coalesce/split)
- `find_block` проверяет, что header реально есть в списке зоны

---

## `t_zone`

```c
typedef struct s_zone
{
	size_t			size;
	t_zone_type		type;
	t_block			*blocks;
	struct s_zone	*next;
}	t_zone;
```

Один `mmap`-регион. TINY/SMALL — много блоков; LARGE — обычно один.

### Поля

```
+----------+----------+----------+----------+
| size     | type     | blocks*  | next*    |
+----------+----------+----------+----------+
     |          |          |          |
     |          |          |          +--> следующая зона того же типа
     |          |          +--> первый t_block (обычно zone+1)
     |          +--> TINY / SMALL / LARGE
     +--> полный размер mmap (кратен page)
```

### Пример: ZoneT после двух мелких malloc

```
ZoneT @ 0x1000
  size   = 12288          (пример: округлено до page)
  type   = ZONE_TINY (0)
  blocks = 0x1020         (BlockA)
  next   = NULL

  содержимое mmap:
  +--------+------------------+------------------+------------------+
  | t_zone | A USED 32        | B USED 64        | C FREE ...       |
  +--------+------------------+------------------+------------------+
  0x1000   0x1020             0x1060             0x10C0
```

### Пример: ZoneL после `malloc(2000)`

```
ZoneL @ 0x5000
  size   = 4096           (headers + 2000, вверх до page)
  type   = ZONE_LARGE (2)
  blocks = 0x5020
  next   = NULL

  +--------+---------------------------+----------+
  | t_zone | BlockL USED size=2000     | padding  |
  |        | free=0 next=NULL prev=NULL|          |
  +--------+---------------------------+----------+
  0x5000   0x5020                      ...     0x6000

  c = 0x5040  (payload сразу после header)
```

| | TINY/SMALL | LARGE |
|--|------------|-------|
| старт | один большой FREE, потом split | блок сразу USED |
| блоков | много | обычно 1 |
| после полного free | последнюю зону можно оставить как кэш | почти всегда munmap |

---

## `t_alloc_record`

```c
typedef struct s_alloc_record
{
	void	*ptr;
	size_t	size;
	void	*stack[STACK_DEPTH];
	int		stack_depth;
	int		used;
}	t_alloc_record;
```

Одна запись истории (бонус, `FT_MALLOC_STACK=1`). На выдачу памяти не влияет.

### Поля

```
+--------+--------+---------------+-------+------+
| ptr    | size   | stack[0..7]   | depth | used |
+--------+--------+---------------+-------+------+
```

| Поле | Смысл |
|------|--------|
| `ptr` | указатель юзеру |
| `size` | размер |
| `stack[]` | до 8 return-адресов |
| `stack_depth` | сколько слотов заполнено |
| `used` | `1` = живая, `0` = пусто/freed |

### Пример после трёх malloc

```
history[0]  ptr=0x1040  size=32    used=1  stack[0]=...
history[1]  ptr=0x1080  size=64    used=1  stack[0]=...
history[2]  ptr=0x5040  size=2000  used=1  stack[0]=...
history[3..63]  used=0

history_index = 3
```

После `free(a)` → `history[0].used = 0`.

---

## `t_debug`

```c
typedef struct s_debug
{
	int				scribble;
	int				abort_on_error;
	int				verbose;
	int				stack;
	int				initialized;
	t_alloc_record	history[HISTORY_SIZE];
	size_t			history_index;
}	t_debug;
```

Живёт в `g_heap.debug`. Читается один раз в `debug_init()` из env.

### Вид структуры

```
t_debug
  scribble        = 0/1     FT_MALLOC_SCRIBBLE
  abort_on_error  = 0/1     FT_MALLOC_ABORT
  verbose         = 0/1     FT_MALLOC_VERBOSE
  stack           = 0/1     FT_MALLOC_STACK
  initialized     = 0/1     env уже прочитан
  history[64]               кольцо t_alloc_record
  history_index             куда писать дальше
```

### Пример: всё включено

```bash
FT_MALLOC_SCRIBBLE=1 FT_MALLOC_ABORT=1 \
FT_MALLOC_VERBOSE=1 FT_MALLOC_STACK=1 ./prog
```

```
scribble=1        alloc -> 0xAA, free -> 0x55
abort_on_error=1  invalid/double free -> abort()
verbose=1         лог в stderr
stack=1           пишем history[]
initialized=1
history_index=N
```

Подробнее: [`debug.md`](debug.md).

---

## `t_heap`

```c
typedef struct s_heap
{
	t_zone	*tiny;
	t_zone	*small;
	t_zone	*large;
	t_debug	debug;
}	t_heap;
```

Единственный глобал:

```c
extern t_heap            g_heap;
extern pthread_mutex_t   g_malloc_mutex;
```

### После трёх malloc из примера

```
g_heap
  tiny  -----> ZoneT @ 0x1000 -----> NULL
                 |
                 +--> A(32) --> B(64) --> C(FREE)

  small -----> NULL

  large -----> ZoneL @ 0x5000 -----> NULL
                 |
                 +--> L(2000 USED)

  debug
    flags + history[64] + history_index
```

| Поле | Смысл |
|------|--------|
| `tiny` | голова списка TINY-зон |
| `small` | голова списка SMALL-зон |
| `large` | голова списка LARGE-зон |
| `debug` | флаги и история |

Публичные `malloc` / `free` / `realloc` / `show_alloc_mem*` — под `g_malloc_mutex`.

---

## Связь типов

```
t_heap
  +--> t_zone --> t_zone --> ...
  |       |
  |       +--> t_block <-> t_block <-> ...
  |              (в t_zone.type лежит t_zone_type)
  |
  +--> t_debug
         |
         +--> t_alloc_record[64]
```

| Тип | Где живёт | Время жизни |
|-----|-----------|-------------|
| `t_heap` | `g_heap` | весь процесс |
| `t_zone` | списки `g_heap` | mmap → munmap |
| `t_block` | байты внутри зоны | пока жива зона |
| `t_debug` | `g_heap.debug` | весь процесс |
| `t_alloc_record` | `debug.history[]` | слоты переиспользуются |
| `t_zone_type` | `zone->type` | — |

---

## Размеры и выравнивание

- `t_block` обычно 32 байта (LP64)
- payload кратен 16 (`ALIGNMENT`)
- `t_zone` в начале page-aligned mmap

```c
block_to_ptr(block)  ->  (void *)(block + 1)
ptr_to_block(ptr)    ->  (t_block *)ptr - 1
первый блок зоны     ->  (t_block *)(zone + 1)
```

---

## Рядом, но не typedef

| Имя | Роль |
|-----|------|
| `pthread_mutex_t g_malloc_mutex` | сериализация кучи |
| `ALIGNMENT`, `TINY_MAX`, … | политика размеров |
| `C_*` макросы | цвета в show/debug |

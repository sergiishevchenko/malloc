# Флоу проекта: шаг за шагом

Разбор состоит из 6 частей:

1. [Общая идея и структуры данных](#часть-1-общая-идея-и-структуры-данных)
2. [Как работает `malloc()`](#часть-2-как-работает-malloc)
3. [Как работает `free()`](#часть-3-как-работает-free)
4. [Как работает `realloc()`](#часть-4-как-работает-realloc)
5. [Потокобезопасность и визуализация](#часть-5-потокобезопасность-и-визуализация)
6. [Отладочные бонусы](#часть-6-отладочные-бонусы)

## Общая схема работы

```mermaid
flowchart TD
    subgraph API ["Публичный API + Потокобезопасность"]
        direction LR
        M["<b>malloc(size)</b>"]
        F["<b>free(ptr)</b>"]
        R["<b>realloc(ptr, size)</b>"]
        S["<b>show_alloc_mem(_ex)</b>"]
    end

    LOCK["<b>pthread_mutex_lock(&g_malloc_mutex)</b><br/>+ debug_init() (env: SCRIBBLE, ABORT, VERBOSE, STACK)"]

    M --> LOCK
    F --> LOCK
    R --> LOCK
    S --> LOCK

    subgraph MALLOC ["1. malloc_unlocked(size)"]
        direction TB
        MA["size == 0 → 1<br/><b>align_size()</b> до 16 B"]
        MCAT{"Категория?<br/><b>zone_type_for_size()</b>"}
        ML["<b>LARGE (&gt; 1024 B)</b><br/>create_large_zone()<br/>отдельный mmap()"]
        MFind["<b>TINY (≤ 128) / SMALL (≤ 1024)</b><br/>find_free_block() (First-Fit)"]
        MNew["Нет места → <b>create_zone()</b><br/>mmap() под ≥ 100 блоков + push_zone()"]
        MClaim["<b>claim_block()</b><br/>split_block() + free=0<br/>scribble(0xAA) + history<br/>→ <b>block_to_ptr()</b>"]

        MA --> MCAT
        MCAT -->|LARGE| ML --> MClaim
        MCAT -->|TINY / SMALL| MFind
        MFind -->|найден| MClaim
        MFind -->|нет| MNew --> MClaim
    end

    subgraph FREE ["2. free_unlocked(ptr)"]
        direction TB
        FN{"ptr == NULL?"}
        FVal{"<b>find_block()</b><br/>валиден и занят?"}
        FAbort["<b>debug_abort()</b><br/>invalid / double free"]
        FMark["scribble(0x55) + history<br/><b>block->free = 1</b>"]
        FCoal["<b>coalesce_block()</b><br/>склейка с соседями ← и →"]
        FUnmap["<b>try_unmap_zone()</b><br/>пустая зона → munmap()<br/><i>(последняя TINY/SMALL остаётся)</i>"]

        FN -->|да| FEnd["return"]
        FN -->|нет| FVal
        FVal -->|нет| FAbort
        FVal -->|да| FMark --> FCoal --> FUnmap
    end

    subgraph REALLOC ["3. realloc_unlocked(ptr, size)"]
        direction TB
        RChk{"ptr == NULL / size == 0?"}
        RVal{"<b>find_block()</b><br/>валиден?"}
        RShrink["<b>aligned ≤ block->size</b><br/>split_block() → тот же ptr"]
        RGrow["<b>Сосед справа free и хватает</b><br/>поглотить + split_block() → тот же ptr"]
        RMove["<b>Перенос</b><br/>malloc_unlocked() + memcpy()<br/>+ free_unlocked() → новый ptr"]

        RChk -->|ptr == NULL| MA
        RChk -->|size == 0| FVal
        RChk -->|обычный| RVal
        RVal -->|нет| FAbort
        RVal -->|уменьшение| RShrink
        RVal -->|расширение| RGrow
        RVal -->|нет места| RMove
    end

    subgraph STATE ["Общее состояние и вывод"]
        direction LR
        HEAP["<b>g_heap</b><br/>tiny / small / large зоны<br/><i>отсортированы по адресу</i>"]
        SHOW["<b>show_alloc_mem(_ex)</b><br/>обход зон, hexdump, history"]
        DBG["<b>debug_verbose_*()</b><br/>лог в stderr"]
    end

    LOCK -->|malloc| MA
    LOCK -->|free| FN
    LOCK -->|realloc| RChk
    LOCK -->|show| SHOW

    MClaim -.-> HEAP
    FUnmap -.-> HEAP
    SHOW -.-> HEAP

    UNLOCK["<b>pthread_mutex_unlock(&g_malloc_mutex)</b>"]
    MClaim --> DBG --> UNLOCK
    FUnmap --> DBG
    RShrink --> DBG
    RGrow --> DBG
    RMove --> DBG
    SHOW --> UNLOCK

    classDef api fill:#1e293b,stroke:#38bdf8,stroke-width:2px,color:#f8fafc
    classDef lock fill:#312e81,stroke:#818cf8,stroke-width:2px,color:#eef2ff
    classDef malloc fill:#064e3b,stroke:#34d399,stroke-width:1.5px,color:#ecfdf5
    classDef free fill:#7f1d1d,stroke:#f87171,stroke-width:1.5px,color:#fef2f2
    classDef realloc fill:#78350f,stroke:#fbbf24,stroke-width:1.5px,color:#fffbeb
    classDef state fill:#3b0764,stroke:#c084fc,stroke-width:1.5px,color:#faf5ff
    classDef err fill:#991b1b,stroke:#ef4444,stroke-width:2px,color:#ffffff

    class M,F,R,S api
    class LOCK,UNLOCK lock
    class MA,MCAT,ML,MFind,MNew,MClaim malloc
    class FN,FVal,FMark,FCoal,FUnmap,FEnd free
    class RChk,RVal,RShrink,RGrow,RMove realloc
    class HEAP,SHOW,DBG state
    class FAbort err
```

---

## Часть 1. Общая идея и структуры данных

```mermaid
flowchart LR
    H["<b>g_heap</b><br/>глобальная куча"]
    T["<b>TINY</b> ≤ 128 B<br/>зоны ≥ 100 слотов"]
    S["<b>SMALL</b> ≤ 1024 B<br/>зоны ≥ 100 слотов"]
    L["<b>LARGE</b> &gt; 1024 B<br/>1 блок = 1 mmap"]

    subgraph MEM ["Устройство зоны в памяти (mmap)"]
        direction LR
        Z["<b>t_zone</b><br/>32 B"]
        B1["<b>t_block</b><br/>32 B, free=0"]
        D1["<b>данные</b><br/>ptr = block + 1"]
        B2["<b>t_block</b><br/>32 B, free=1"]
        D2["<b>свободно</b>"]

        Z --> B1
        B1 -- "block_to_ptr (+32)" --> D1
        D1 -- "ptr_to_block (-32)" --> B1
        D1 -. "next / prev" .-> B2 --- D2
    end

    H --> T --> MEM
    H --> S
    H --> L

    classDef heap fill:#1e293b,stroke:#38bdf8,stroke-width:2px,color:#f8fafc
    classDef tiny fill:#064e3b,stroke:#34d399,stroke-width:1.5px,color:#ecfdf5
    classDef small fill:#1e3a8a,stroke:#60a5fa,stroke-width:1.5px,color:#eff6ff
    classDef large fill:#581c87,stroke:#c084fc,stroke-width:1.5px,color:#faf5ff
    classDef hdr fill:#7c2d12,stroke:#fb923c,stroke-width:1.5px,color:#fff7ed
    classDef free fill:#334155,stroke:#94a3b8,stroke-width:1.5px,stroke-dasharray:4 4,color:#e2e8f0

    class H heap
    class T,D1 tiny
    class S small
    class L,Z large
    class B1,B2 hdr
    class D2 free
```

### Зачем вообще своя «куча»

Просить память у ОС на каждый `malloc` дорого: системный вызов `mmap` медленный и всегда выдаёт память целыми страницами (обычно 4 КБ, на macOS ARM 16 КБ). Поэтому аллокатор делает так:

1. Просит у ОС сразу **большой кусок памяти** через `mmap`. Такой кусок называется **зоной** (`t_zone`).
2. Режет зону на более мелкие куски, **блоки** (`t_block`), и раздаёт их пользователю.

### Три категории размеров

```c
# define ALIGNMENT			16
# define TINY_MAX			128
# define SMALL_MAX			1024
# define MIN_ALLOCATIONS	100
```

- **TINY**: запросы до `128` байт. Зона создаётся сразу минимум под 100 таких блоков.
- **SMALL**: запросы от `129` до `1024` байт. Тоже минимум под 100 блоков.
- **LARGE**: всё, что больше `1024` байт. Под каждый такой запрос делается отдельный `mmap`, округлённый до размера страницы.

### Что такое фрагментация и зачем категории

**Фрагментация** — это когда свободная память есть, но она разбита на мелкие дырки, и большой кусок в них не помещается. Как на парковке: между машинами много пустых мест по 2 метра, а автобус поставить некуда, хотя свободного места суммарно хватает.

Если класть маленькие и большие запросы в одну общую кучу, после серии `malloc` и `free` в ней останется много мелких свободных кусков среди занятых, и крупный запрос не найдёт места. Разделение по категориям помогает:

- маленькие блоки не «засоряют» места, нужные крупным;
- крупные блоки при `free` целиком возвращаются ОС через `munmap`;
- внутри одной категории блоки похожего размера, поэтому поиск быстрее.

Полностью фрагментацию это не убирает: внутри зоны дырки всё равно появляются. Их склеивает `coalesce_block` (см. часть 3).

### Структуры данных

**Глобальная «куча» `g_heap`** хранит головы трёх списков зон и настройки отладки:

```c
typedef struct s_heap
{
	t_zone	*tiny;
	t_zone	*small;
	t_zone	*large;
	t_debug	debug;
}	t_heap;
```

**Заголовок зоны `t_zone`** лежит в самом начале памяти, полученной от `mmap`:

```c
typedef struct s_zone
{
	size_t			size;
	t_zone_type		type;
	t_block			*blocks;
	struct s_zone	*next;
}	t_zone;
```

- `size`: общий размер зоны в байтах (нужен для `munmap`).
- `type`: `ZONE_TINY`, `ZONE_SMALL` или `ZONE_LARGE`.
- `blocks`: первый блок внутри зоны.
- `next`: следующая зона того же типа. Список отсортирован по адресам.

**Заголовок блока `t_block`** лежит прямо перед данными пользователя:

```c
typedef struct s_block
{
	size_t			size;
	size_t			free;
	struct s_block	*next;
	struct s_block	*prev;
}	t_block;
```

- `size`: размер полезной памяти блока, **без** самого заголовка.
- `free`: `1`, если блок свободен, `0`, если занят.
- `next` / `prev`: двусвязный список блоков внутри зоны. Через них быстро находятся левый и правый соседи.

### Как это выглядит в памяти

```text
[ t_zone ][ t_block ][ ... данные ... ][ t_block ][ ... данные ... ]
^         ^          ^
zone      zone + 1   то, что возвращает malloc()
```

Указатель, который получает пользователь, указывает **сразу после** `t_block`. Когда пользователь передаёт его в `free(ptr)`, аллокатор отступает назад на `sizeof(t_block)` и читает метаданные:

```c
void	*block_to_ptr(t_block *block)
{
	return ((void *)(block + 1));
}

t_block	*ptr_to_block(void *ptr)
{
	return (((t_block *)ptr) - 1);
}
```

---

## Часть 2. Как работает `malloc()`

```mermaid
flowchart TD
    S1["<b>Шаг 1.</b> pthread_mutex_lock + debug_init()<br/>size == 0 → 1, align_size() до 16 B"]
    OV{"Переполнение<br/>aligned == 0?"}
    RET0["return NULL"]
    S2{"<b>Шаг 2.</b> Категория?<br/>zone_type_for_size()"}
    L1["<b>LARGE (&gt; 1024 B)</b><br/>create_large_zone() → mmap()<br/>push_zone(&g_heap.large)"]
    S3{"<b>Шаг 3.</b> First-Fit:<br/>find_free_block() нашёл блок?"}
    S4["<b>Шаг 4.</b> create_zone() → mmap()<br/>init_zone_block() + push_zone()"]
    S5["<b>Шаг 5.</b> claim_block():<br/>split_block() если остаток ≥ 48 B<br/>block->free = 0, scribble(0xAA), history"]
    OUT["debug_verbose_alloc()<br/>pthread_mutex_unlock()<br/>→ <b>return block_to_ptr(block)</b>"]

    S1 --> OV
    OV -->|да| RET0
    OV -->|нет| S2
    S2 -->|LARGE| L1 --> S5
    S2 -->|TINY / SMALL| S3
    S3 -->|да| S5
    S3 -->|нет| S4 --> S5
    S5 --> OUT

    classDef step fill:#064e3b,stroke:#34d399,stroke-width:1.5px,color:#ecfdf5
    classDef dec fill:#1e3a8a,stroke:#60a5fa,stroke-width:1.5px,color:#eff6ff
    classDef mmap fill:#581c87,stroke:#c084fc,stroke-width:1.5px,color:#faf5ff
    classDef err fill:#991b1b,stroke:#f87171,stroke-width:1.5px,color:#fef2f2
    classDef ret fill:#1e293b,stroke:#38bdf8,stroke-width:2px,color:#f8fafc

    class S1,S5 step
    class OV,S2,S3 dec
    class L1,S4 mmap
    class RET0 err
    class OUT ret
```

### Шаг 1. Мьютекс и подготовка размера

Внешняя функция берёт мьютекс, чтобы два потока не сломали списки одновременно, и вызывает `malloc_unlocked()`:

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

```c
void	*malloc_unlocked(size_t size)
{
	t_zone_type	type;
	size_t		aligned;

	debug_init();
	if (size == 0)
		size = 1;
	aligned = align_size(size);
	if (aligned == 0)
		return (NULL);
	type = zone_type_for_size(aligned);
	if (type == ZONE_LARGE)
		return (alloc_large(aligned));
	return (alloc_in_zone(aligned, type));
}
```

- `malloc(0)` превращается в `malloc(1)`, а после выравнивания в 16 байт. Так пользователь получает валидный уникальный указатель.
- Размер выравнивается вверх до кратного **16** (`ALIGNMENT`). Процессор быстрее и безопаснее читает данные по выровненным адресам.
- `aligned == 0` означает переполнение `size_t` (кто-то передал почти `SIZE_MAX`).

```c
size_t	align_size(size_t size)
{
	if (size == 0)
		return (ALIGNMENT);
	if (size > SIZE_MAX - (ALIGNMENT - 1))
		return (0);
	return ((size + (ALIGNMENT - 1)) & ~(size_t)(ALIGNMENT - 1));
}
```

### Шаг 2. Выбор категории

```c
t_zone_type	zone_type_for_size(size_t size)
{
	if (size <= TINY_MAX)
		return (ZONE_TINY);
	if (size <= SMALL_MAX)
		return (ZONE_SMALL);
	return (ZONE_LARGE);
}
```

- `aligned > 1024`: `alloc_large()`, отдельный `mmap` под один блок.
- иначе: `alloc_in_zone()`.

### Шаг 3. Поиск свободного блока (First-Fit)

`alloc_in_zone()` проходит по всем зонам нужного типа и берёт **первый подходящий** свободный блок:

```c
static void	*alloc_in_zone(size_t size, t_zone_type type)
{
	t_zone	**list;
	t_zone	*zone;
	t_block	*block;

	list = zone_list_for(type);
	zone = *list;
	while (zone)
	{
		block = find_free_block(zone, size);
		if (block)
			return (claim_block(block, size));
		zone = zone->next;
	}
	zone = create_zone(type);
	if (!zone)
		return (NULL);
	push_zone(list, zone);
	block = find_free_block(zone, size);
	if (!block)
		return (NULL);
	return (claim_block(block, size));
}
```

Если места нет ни в одной зоне, создаётся новая (`create_zone`) и вставляется в список по адресу (`push_zone`).

### Шаг 4. Создание зоны через `mmap`

Размер зоны считается так, чтобы влезло минимум 100 блоков максимального размера, и округляется вверх до страницы:

```c
size_t	zone_size_for(t_zone_type type)
{
	...
	slot = sizeof(t_block) + max_payload;
	needed = sizeof(t_zone) + (MIN_ALLOCATIONS * slot);
	return (((needed + page - 1) / page) * page);
}
```

```c
t_zone	*create_zone(t_zone_type type)
{
	t_zone	*zone;
	size_t	size;

	size = zone_size_for(type);
	zone = (t_zone *)mmap(NULL, size, PROT_READ | PROT_WRITE,
			MAP_ANON | MAP_PRIVATE, -1, 0);
	if (zone == MAP_FAILED)
		return (NULL);
	zone->size = size;
	zone->type = type;
	zone->next = NULL;
	init_zone_block(zone);
	return (zone);
}
```

`init_zone_block()` создаёт в новой зоне **один большой свободный блок** на всё оставшееся место:

```text
[ t_zone ][ t_block (free=1, size = вся оставшаяся зона) ............ ]
```

Для LARGE всё проще: `create_large_zone()` делает `mmap` размером `заголовки + size`, округлённым до страницы, и сразу помечает единственный блок занятым.

### Шаг 5. Разрезание блока (`split_block`) и выдача указателя

Если свободный блок на 16 000 байт, а попросили 32, отдавать всё расточительно. `claim_block()` режет блок, помечает его занятым и возвращает адрес данных:

```c
static void	*claim_block(t_block *block, size_t size)
{
	void	*ptr;

	split_block(block, size);
	block->free = 0;
	ptr = block_to_ptr(block);
	debug_scribble_alloc(ptr, size);
	debug_on_alloc(ptr, size);
	return (ptr);
}
```

```c
t_block	*split_block(t_block *block, size_t size)
{
	t_block	*new_block;
	size_t	remaining;

	if (!block)
		return (NULL);
	size = align_size(size);
	if (block->size < size + sizeof(t_block) + ALIGNMENT)
		return (block);
	remaining = block->size - size - sizeof(t_block);
	new_block = (t_block *)((char *)block_to_ptr(block) + size);
	new_block->size = remaining;
	new_block->free = 1;
	new_block->next = block->next;
	new_block->prev = block;
	if (block->next)
		block->next->prev = new_block;
	block->next = new_block;
	block->size = size;
	return (block);
}
```

1. Если остатка не хватит на новый заголовок плюс 16 байт, блок **не режется** и отдаётся целиком.
2. Иначе сразу после `size` байт кладётся новый свободный заголовок и встраивается в список.

```text
Было:  [ t_zone ][ t_block (16000, free=1) ............................ ]
Стало: [ t_zone ][ t_block (32, free=0) ][ 32B ][ t_block (15936, free=1) ... ]
                                         ^
                                         возвращаем пользователю
```

---

## Часть 3. Как работает `free()`

```mermaid
flowchart TD
    S1["<b>Шаг 1.</b> pthread_mutex_lock()<br/>debug_verbose_free() + debug_init()"]
    S2{"<b>Шаг 2.</b> ptr == NULL?"}
    END0["return (ничего не делаем)"]
    S3{"<b>Шаг 3.</b> find_block(ptr)<br/>адрес в зоне + есть в списке?"}
    DF{"block->free == 1?<br/>(double free)"}
    ERR["<b>debug_abort()</b><br/>тихий выход или abort()"]
    S4["<b>Шаг 4.</b> debug_on_free() + scribble(0x55)<br/>block->free = 1<br/><b>coalesce_block()</b> (склейка ← и →)"]
    S5{"<b>Шаг 5.</b> try_unmap_zone():<br/>зона пуста и не последняя TINY/SMALL?"}
    UNMAP["remove_zone() + <b>munmap()</b>"]
    KEEP["Оставить зону про запас"]
    OUT["<b>pthread_mutex_unlock()</b>"]

    S1 --> S2
    S2 -->|да| END0 --> OUT
    S2 -->|нет| S3
    S3 -->|нет| ERR --> OUT
    S3 -->|да| DF
    DF -->|да| ERR
    DF -->|нет| S4 --> S5
    S5 -->|да| UNMAP --> OUT
    S5 -->|нет| KEEP --> OUT

    classDef step fill:#7f1d1d,stroke:#f87171,stroke-width:1.5px,color:#fef2f2
    classDef dec fill:#1e3a8a,stroke:#60a5fa,stroke-width:1.5px,color:#eff6ff
    classDef err fill:#991b1b,stroke:#ef4444,stroke-width:2px,color:#ffffff
    classDef ok fill:#064e3b,stroke:#34d399,stroke-width:1.5px,color:#ecfdf5
    classDef lock fill:#1e293b,stroke:#38bdf8,stroke-width:2px,color:#f8fafc

    class S1,S4,UNMAP step
    class S2,S3,DF,S5 dec
    class ERR err
    class END0,KEEP ok
    class OUT lock
```

У `free(ptr)` три задачи: проверить, что указатель настоящий, пометить блок свободным и склеить его с соседями. Если зона опустела, её можно вернуть ОС.

### Шаг 1. Мьютекс и вход

```c
void	free(void *ptr)
{
	pthread_mutex_lock(&g_malloc_mutex);
	debug_verbose_free(ptr);
	free_unlocked(ptr);
	pthread_mutex_unlock(&g_malloc_mutex);
}
```

### Шаг 2. Проверки

```c
void	free_unlocked(void *ptr)
{
	t_block	*block;
	t_zone	*zone;

	debug_init();
	if (!ptr)
		return ;
	block = find_block(ptr, &zone);
	if (!block)
	{
		debug_abort("invalid free");
		return ;
	}
	if (block->free)
	{
		debug_abort("double free");
		return ;
	}
	debug_on_free(ptr);
	debug_scribble_free(ptr, block->size);
	block->free = 1;
	coalesce_block(block);
	if (zone)
		try_unmap_zone(zone);
}
```

1. `free(NULL)` ничего не делает, так требует стандарт C.
2. `find_block` проверяет, что указатель выдан нашим `malloc`.
3. Если блок уже свободен, это двойной `free`.

При ошибке вызывается `debug_abort()`. По умолчанию она **молча выходит**, а программа падает через `abort()` только при `FT_MALLOC_ABORT=1`.

### Шаг 3. Как `find_block` проверяет указатель

Сначала получается предполагаемый заголовок (`ptr_to_block`), а потом он проверяется в два этапа:

```c
static t_block	*validate_in_zone(t_zone *zone, t_block *block, void *ptr)
{
	t_block	*cur;

	if (!block_in_zone(zone, block) || block_to_ptr(block) != ptr)
		return (NULL);
	cur = zone->blocks;
	while (cur)
	{
		if (cur == block)
			return (block);
		cur = cur->next;
	}
	return (NULL);
}
```

1. Адрес попадает в диапазон памяти зоны.
2. Такой блок действительно есть в списке блоков зоны.

Второй пункт ловит указатели в середину блока, например `free(ptr + 5)`. `find_block` перебирает все три списка и все зоны: медленнее, зато безопасно.

### Шаг 4. Склейка соседей (`coalesce_block`)

```c
t_block	*coalesce_block(t_block *block)
{
	if (!block)
		return (NULL);
	if (block->next && block->next->free)
	{
		block->size += sizeof(t_block) + block->next->size;
		block->next = block->next->next;
		if (block->next)
			block->next->prev = block;
	}
	if (block->prev && block->prev->free)
	{
		block->prev->size += sizeof(t_block) + block->size;
		block->prev->next = block->next;
		if (block->next)
			block->next->prev = block->prev;
		block = block->prev;
	}
	return (block);
}
```

- **Сосед справа свободен**: текущий блок поглощает его. Размер растёт на размер соседа **плюс его заголовок**.
- **Сосед слева свободен**: левый поглощает текущий.

Блоки A, B, C по 32 байта, A и C свободны, освобождаем B:

```text
До:     [hdr A 32 free][hdr B 32 used][hdr C 32 free]
B+C:    [hdr A 32 free][hdr B 32+32+32 free ........]
A+B:    [hdr A 32+32+(32+32+32) free ...............]
```

### Шаг 5. Возврат памяти ОС (`try_unmap_zone`)

```c
void	try_unmap_zone(t_zone *zone)
{
	t_zone	**list;

	if (!zone)
		return ;
	list = zone_list_for(zone->type);
	if (!zone_is_empty(zone))
		return ;
	if (zone->type != ZONE_LARGE && *list == zone && zone->next == NULL)
		return ;
	remove_zone(list, zone);
	munmap(zone, zone->size);
}
```

- Есть хоть один занятый блок: ничего не делаем.
- **LARGE**: после `free` зона всегда пуста и сразу уходит через `munmap`.
- **TINY/SMALL**: пустая зона удаляется, **кроме последней своего типа**. Иначе цикл `malloc(10); free(p);` делал бы `mmap` + `munmap` на каждой итерации.

---

## Часть 4. Как работает `realloc()`

```mermaid
flowchart TD
    S0["pthread_mutex_lock() + debug_init()"]
    S1{"<b>Шаг 1.</b> Особые входы?"}
    RNULL["malloc_unlocked(size)"]
    RZERO["free_unlocked(ptr) → return NULL"]
    VAL{"find_block(ptr) валиден<br/>и нет переполнения align_size?"}
    ERR["debug_abort / return NULL<br/><i>старый блок цел</i>"]
    S2{"<b>Шаг 2.</b> aligned ≤ block->size?<br/>(уменьшение / тот же размер)"}
    SHRINK["split_block(block, aligned)<br/>→ <b>return ptr</b> (без копирования)"]
    S3{"<b>Шаг 3.</b> Справа свободный сосед<br/>и вместе ≥ aligned?"}
    GROW["Поглотить соседа + split_block()<br/>→ <b>return ptr</b> (без копирования)"]
    S4["<b>Шаг 4.</b> Перенос:<br/>new_ptr = malloc_unlocked(size)<br/>ft_memcpy(new_ptr, ptr, min)<br/>free_unlocked(ptr) → <b>return new_ptr</b>"]
    OUT["debug_verbose_realloc() + pthread_mutex_unlock()"]

    S0 --> S1
    S1 -->|ptr == NULL| RNULL --> OUT
    S1 -->|size == 0| RZERO --> OUT
    S1 -->|обычный| VAL
    VAL -->|нет| ERR --> OUT
    VAL -->|да| S2
    S2 -->|да| SHRINK --> OUT
    S2 -->|нет| S3
    S3 -->|да| GROW --> OUT
    S3 -->|нет| S4 --> OUT

    classDef step fill:#78350f,stroke:#fbbf24,stroke-width:1.5px,color:#fffbeb
    classDef dec fill:#1e3a8a,stroke:#60a5fa,stroke-width:1.5px,color:#eff6ff
    classDef fast fill:#064e3b,stroke:#34d399,stroke-width:1.5px,color:#ecfdf5
    classDef err fill:#991b1b,stroke:#ef4444,stroke-width:1.5px,color:#ffffff
    classDef lock fill:#1e293b,stroke:#38bdf8,stroke-width:2px,color:#f8fafc

    class S0,OUT lock
    class S1,VAL,S2,S3 dec
    class SHRINK,GROW fast
    class RNULL,RZERO,S4 step
    class ERR err
```

`realloc(ptr, size)` меняет размер уже выделенного блока. Главная идея: **по возможности не копировать данные**.

```c
void	*realloc_unlocked(void *ptr, size_t size)
{
	t_block	*block;
	void	*new_ptr;
	size_t	aligned;
	size_t	copy;

	debug_init();
	if (!ptr)
		return (malloc_unlocked(size));
	if (size == 0)
	{
		free_unlocked(ptr);
		return (NULL);
	}
	block = find_block(ptr, NULL);
	if (!block)
	{
		debug_abort("invalid realloc");
		return (NULL);
	}
	aligned = align_size(size);
	if (aligned == 0)
		return (NULL);
	if (aligned <= block->size)
	{
		split_block(block, aligned);
		return (ptr);
	}
	if (block->next && block->next->free
		&& block->size + sizeof(t_block) + block->next->size >= aligned)
	{
		block->size += sizeof(t_block) + block->next->size;
		block->next = block->next->next;
		if (block->next)
			block->next->prev = block;
		split_block(block, aligned);
		return (ptr);
	}
	new_ptr = malloc_unlocked(size);
	if (!new_ptr)
		return (NULL);
	copy = block->size < size ? block->size : size;
	ft_memcpy(new_ptr, ptr, copy);
	free_unlocked(ptr);
	return (new_ptr);
}
```

### Шаг 1. Особые входы

- `ptr == NULL`: это просто `malloc(size)`.
- `size == 0`: это `free(ptr)`, возвращается `NULL`.
- Невалидный `ptr`: `debug_abort("invalid realloc")`, возвращается `NULL`.

Внутри вызываются `malloc_unlocked` / `free_unlocked`, а не `malloc` / `free`: мьютекс уже захвачен, и повторный `lock` привёл бы к взаимной блокировке.

### Шаг 2. Уменьшение (или тот же размер)

Если новый размер помещается в текущий блок, данные остаются на месте, а лишний хвост отрезается в отдельный свободный блок:

```text
До:    [hdr 256 used][ 256B ..................... ]
После: [hdr 64 used][ 64B ][hdr 160 free][ ..... ]
```

160 = 256 − 64 − 32, где 32 — размер заголовка `t_block` на 64-битной системе.

### Шаг 3. Расширение на месте

Если справа свободный сосед и вместе их хватает, текущий блок поглощает соседа, а лишнее снова отрезается. Данные **не копируются**, указатель тот же.

```text
До:    [hdr 32 used][ 32B ][hdr 200 free][ ...... ]
После: [hdr 64 used][ 64B ....... ][hdr ... free]
```

### Шаг 4. Перенос

Если места рядом нет:

1. `malloc_unlocked(size)` выделяет новый блок;
2. `ft_memcpy` копирует `min(старый размер, новый размер)` байт;
3. старый блок освобождается.

Если новый `malloc` не удался, возвращается `NULL`, а **старый блок остаётся целым**. Это требование стандарта: пользователь не теряет данные.

---

## Часть 5. Потокобезопасность и визуализация

```mermaid
flowchart LR
    subgraph THREADS ["Потоки программы"]
        T1["Поток 1: realloc()"]
        T2["Поток 2: show_alloc_mem_ex()"]
    end

    MTX["<b>g_malloc_mutex</b><br/>1 поток за раз"]

    subgraph INSIDE ["Внутри критической секции"]
        direction TB
        UNL["realloc_unlocked()<br/>→ malloc_unlocked() / free_unlocked()<br/><i>без повторного lock (нет deadlock)</i>"]
        DUMP["show_alloc_mem(): занятые + Total<br/>show_alloc_mem_ex(): все блоки + hexdump 64B + history"]
    end

    T1 --> MTX
    T2 --> MTX
    MTX --> UNL
    MTX --> DUMP

    classDef th fill:#1e3a8a,stroke:#60a5fa,stroke-width:1.5px,color:#eff6ff
    classDef mtx fill:#312e81,stroke:#818cf8,stroke-width:2px,color:#eef2ff
    classDef body fill:#3b0764,stroke:#c084fc,stroke-width:1.5px,color:#faf5ff

    class T1,T2 th
    class MTX mtx
    class UNL,DUMP body
```

### Мьютекс

В проекте один глобальный мьютекс:

```c
pthread_mutex_t	g_malloc_mutex = PTHREAD_MUTEX_INITIALIZER;
```

Каждая публичная функция (`malloc`, `free`, `realloc`, `show_alloc_mem`, `show_alloc_mem_ex`) берёт его в начале и отпускает в конце. Без этого два потока могли бы одновременно менять `next` / `prev` одного списка и сломать кучу.

Внутренние функции с суффиксом `_unlocked` мьютекс **не трогают**. Они вызываются, когда мьютекс уже захвачен (например, `realloc` → `malloc_unlocked`). Подробнее: [`mutex.md`](mutex.md).

### `show_alloc_mem()`

Печатает все **занятые** блоки по зонам и итоговую сумму:

```c
void	show_alloc_mem(void)
{
	size_t	total;

	pthread_mutex_lock(&g_malloc_mutex);
	total = 0;
	total += show_zone_list(g_heap.tiny, "TINY");
	total += show_zone_list(g_heap.small, "SMALL");
	total += show_zone_list(g_heap.large, "LARGE");
	print_alloc_total(total);
	pthread_mutex_unlock(&g_malloc_mutex);
}
```

Для каждого занятого блока выводится `начало - конец : размер bytes`. Зоны идут по возрастанию адресов, потому что `push_zone` держит списки отсортированными.

```text
TINY : 0xA0000
0xA0020 - 0xA004A : 42 bytes
LARGE : 0xB0000
0xB0020 - 0xBBEEF : 48847 bytes
Total : 48889 bytes
```

### `show_alloc_mem_ex()` (бонус)

Расширенная версия:

- показывает **все** блоки, включая свободные;
- для занятых печатает hex-дамп первых 64 байт;
- в конце выводит историю аллокаций (если включён `FT_MALLOC_STACK=1`).

---

## Часть 6. Отладочные бонусы

```mermaid
flowchart LR
    INIT["<b>debug_init()</b><br/>читает env 1 раз"]

    E1["<b>FT_MALLOC_SCRIBBLE=1</b><br/>malloc → 0xAA<br/>free → 0x55"]
    E2["<b>FT_MALLOC_ABORT=1</b><br/>invalid / double free<br/>→ stderr + abort()"]
    E3["<b>FT_MALLOC_VERBOSE=1</b><br/>лог каждого вызова<br/>в stderr"]
    E4["<b>FT_MALLOC_STACK=1</b><br/>кольцевой буфер 64 записей<br/>+ return address → show_alloc_mem_ex()"]

    INIT --> E1
    INIT --> E2
    INIT --> E3
    INIT --> E4

    classDef init fill:#1e293b,stroke:#38bdf8,stroke-width:2px,color:#f8fafc
    classDef s fill:#064e3b,stroke:#34d399,stroke-width:1.5px,color:#ecfdf5
    classDef a fill:#991b1b,stroke:#f87171,stroke-width:1.5px,color:#fef2f2
    classDef v fill:#78350f,stroke:#fbbf24,stroke-width:1.5px,color:#fffbeb
    classDef st fill:#581c87,stroke:#c084fc,stroke-width:1.5px,color:#faf5ff

    class INIT init
    class E1 s
    class E2 a
    class E3 v
    class E4 st
```

Отладка включается переменными окружения. Они читаются один раз, при первом вызове любой функции, в `debug_init()`:

```c
void	debug_init(void)
{
	const char	*val;

	if (g_heap.debug.initialized)
		return ;
	g_heap.debug.initialized = 1;
	val = getenv("FT_MALLOC_SCRIBBLE");
	g_heap.debug.scribble = (val && val[0] == '1');
	val = getenv("FT_MALLOC_ABORT");
	g_heap.debug.abort_on_error = (val && val[0] == '1');
	val = getenv("FT_MALLOC_VERBOSE");
	g_heap.debug.verbose = (val && val[0] == '1');
	val = getenv("FT_MALLOC_STACK");
	g_heap.debug.stack = (val && val[0] == '1');
	...
}
```

| Переменная | Что делает |
|------------|------------|
| `FT_MALLOC_SCRIBBLE=1` | Заполняет новую память байтом `0xAA`, освобождённую `0x55` |
| `FT_MALLOC_ABORT=1` | При `invalid free`, `double free`, `invalid realloc` печатает ошибку и вызывает `abort()` |
| `FT_MALLOC_VERBOSE=1` | Печатает в stderr каждый вызов `malloc` / `free` / `realloc` |
| `FT_MALLOC_STACK=1` | Ведёт историю последних 64 аллокаций с адресом возврата |

### Scribble

```c
void	debug_scribble_alloc(void *ptr, size_t size)
{
	if (g_heap.debug.scribble && ptr && size)
		ft_memset(ptr, 0xAA, size);
}

void	debug_scribble_free(void *ptr, size_t size)
{
	if (g_heap.debug.scribble && ptr && size)
		ft_memset(ptr, 0x55, size);
}
```

Помогает ловить два типичных бага:

- чтение **неинициализированной** памяти: вместо случайного мусора видно `0xAAAA...`;
- использование памяти **после `free`**: видно `0x5555...`.

### История аллокаций

`debug_on_alloc()` записывает указатель, размер и адрес возврата (`__builtin_return_address(0)`) в кольцевой буфер на `HISTORY_SIZE` (64) записей. `debug_on_free()` помечает запись неиспользуемой. `show_alloc_mem_ex()` в конце печатает живые записи: так видно, какие аллокации ещё не освобождены и откуда они пришли.

# Структуры проекта

Все типы объявлены в `includes/ft_malloc.h`. Ниже — зачем каждый нужен и как они связаны.

## Общая картина

```
g_heap  (t_heap)
 ├── tiny  ──► t_zone ──► t_zone ──► …
 ├── small ──► t_zone ──► t_zone ──► …
 ├── large ──► t_zone ──► t_zone ──► …
 └── debug (t_debug)
                └── history[64]  (t_alloc_record)

t_zone (один mmap)
 ├── заголовок зоны
 └── blocks ──► t_block ↔ t_block ↔ t_block
                     │
                     └─ сразу после заголовка: payload пользователя
```

Память внутри зоны лежит **линейно** в одном `mmap`-регионе: сначала `t_zone`, затем цепочка блоков. Указатель от `malloc` — это адрес сразу после `t_block`.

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

Классификация запроса по размеру payload (после выравнивания):

| Значение     | Условие        | Смысл |
|--------------|----------------|--------|
| `ZONE_TINY`  | `size ≤ 128`   | Много мелких аллокаций в общих зонах |
| `ZONE_SMALL` | `size ≤ 1024`  | Средние аллокации в общих зонах |
| `ZONE_LARGE` | `size > 1024`  | Отдельный `mmap` на каждый запрос |

Выбор делает `zone_type_for_size()`. Пороги — макросы `TINY_MAX` / `SMALL_MAX`.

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

Минимальная единица учёта внутри зоны. Пользователь **не** видит эту структуру: `malloc` возвращает `(void *)(block + 1)`.

| Поле   | Тип      | Смысл |
|--------|----------|--------|
| `size` | `size_t` | Размер **payload** в байтах (без заголовка). Уже выровнен под `ALIGNMENT` (16). |
| `free` | `size_t` | `1` — свободен, `0` — занят. `size_t`, а не `int`, чтобы поля и выравнивание структуры были предсказуемее. |
| `next` | `t_block *` | Следующий блок в той же зоне (правый сосед в адресном пространстве при нормальной нарезке). |
| `prev` | `t_block *` | Предыдущий блок. Нужен для coalesce влево за O(1). |

### Раскладка в памяти

```
[ t_block ][ .......... payload .......... ][ t_block ][ payload ]…
 ↑                ↑
 block            block_to_ptr(block)  ← то, что видит программа
```

### Важные инварианты

- `ptr_to_block(ptr)` = `(t_block *)ptr - 1` — обратное преобразование.
- При `free` блок не исчезает: меняется только `free` и, возможно, соседи через coalesce/split.
- `find_block` не доверяет одному `ptr - sizeof(t_block)`: проверяет, что блок реально есть в списке зоны.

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

Один непрерывный регион от `mmap`. Для TINY/SMALL внутри много блоков; для LARGE обычно один занятый блок на весь payload.

| Поле     | Тип           | Смысл |
|----------|---------------|--------|
| `size`   | `size_t`      | Полный размер mapping’а (включая заголовок зоны и все блоки), кратен странице. |
| `type`   | `t_zone_type` | TINY / SMALL / LARGE — в какой список `g_heap` зона входит. |
| `blocks` | `t_block *`   | Голова списка блоков. Обычно сразу за `t_zone`: `(t_block *)(zone + 1)`. |
| `next`   | `t_zone *`    | Следующая зона **того же типа**. Список хранится отсортированным по адресу (`push_zone`). |

### TINY / SMALL

- Размер зоны считает `zone_size_for()`: хватает минимум на `MIN_ALLOCATIONS` (100) слотов максимального payload + заголовки, округление вверх до page size.
- При создании `init_zone_block` делает **один** большой свободный блок на всю полезную площадь; дальше `split_block` нарезает его по запросам.

### LARGE

- `create_large_zone(size)`: `sizeof(t_zone) + sizeof(t_block) + aligned_size`, округление до страницы.
- Блок сразу создаётся занятым (`free = 0`).
- После `free` зона пустая → почти всегда `munmap`.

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

Одна запись в отладочной истории аллокаций (бонус). Не участвует в выдаче памяти.

| Поле          | Смысл |
|---------------|--------|
| `ptr`         | Указатель, отданный пользователю |
| `size`        | Запрошенный / учтённый размер |
| `stack[]`     | До `STACK_DEPTH` (8) адресов возврата, если включён `FT_MALLOC_STACK` |
| `stack_depth` | Сколько слотов стека реально заполнено |
| `used`        | Слот занят записью (`1`) или пуст (`0`) |

При `free` соответствующая запись помечается неиспользуемой / очищается логикой `debug_on_free`.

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

Состояние отладки. Живёт внутри `g_heap.debug`. Инициализируется один раз в `debug_init()` из переменных окружения.

| Поле             | Откуда / смысл |
|------------------|----------------|
| `scribble`       | `FT_MALLOC_SCRIBBLE=1` — заливка `0xAA` при alloc, `0x55` при free |
| `abort_on_error` | `FT_MALLOC_ABORT=1` — `abort()` на invalid / double free |
| `verbose`        | `FT_MALLOC_VERBOSE=1` — лог операций |
| `stack`          | `FT_MALLOC_STACK=1` — писать backtrace в `t_alloc_record` |
| `initialized`    | Флаг «env уже прочитан» |
| `history[]`      | Кольцевой буфер на `HISTORY_SIZE` (64) записей |
| `history_index`  | Куда писать следующую запись |

Без включённых флагов поля остаются 0. История пишется только при `FT_MALLOC_STACK=1` (`debug_on_alloc` / `debug_on_free`). Подробнее: [`debug.md`](debug.md).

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

Корневой объект аллокатора. Единственный глобальный экземпляр:

```c
extern t_heap			g_heap;           /* = {0} в malloc.c */
extern pthread_mutex_t	g_malloc_mutex;   /* PTHREAD_MUTEX_INITIALIZER */
```

| Поле    | Смысл |
|---------|--------|
| `tiny`  | Голова списка TINY-зон |
| `small` | Голова списка SMALL-зон |
| `large` | Голова списка LARGE-зон |
| `debug` | Вложенная отладочная конфигурация и история |

Все публичные `malloc` / `free` / `realloc` / `show_alloc_mem*` ходят под `g_malloc_mutex`. Внутренние `*_unlocked` работают уже при удерживаемом мьютексе.

---

## Связь типов (кто на кого ссылается)

```
t_heap
  ├─► t_zone ─► t_zone ─► …
  │      └─► t_block ↔ t_block ↔ …
  │             (type: t_zone_type)
  └─ t_debug
        └─ t_alloc_record[64]
```

| Тип              | Владелец / где хранится      | Время жизни |
|------------------|------------------------------|-------------|
| `t_heap`         | глобал `g_heap`              | весь процесс |
| `t_zone`         | списки в `g_heap`            | от `mmap` до `munmap` |
| `t_block`        | внутри байт зоны             | пока жива зона |
| `t_debug`        | поле `g_heap.debug`          | весь процесс |
| `t_alloc_record` | массив в `t_debug`           | слоты переиспользуются |
| `t_zone_type`    | значение в `t_zone.type`     | — |

---

## Размеры и выравнивание (практика)

Точные `sizeof` зависят от платформы, но логика такая:

- `t_block` — несколько `size_t` и двух указателей → обычно 32 байта на LP64.
- Payload всегда с адреса, кратного 16 (`ALIGNMENT`), потому что `block + 1` идёт сразу после заголовка, а размер зоны/блоков согласован с выравниванием.
- `t_zone` лежит в начале page-aligned mapping’а от `mmap`.

При изучении кода смотри преобразования:

```c
block_to_ptr(block)  →  (void *)(block + 1)
ptr_to_block(ptr)    →  (t_block *)ptr - 1
первый блок зоны     →  (t_block *)(zone + 1)
```

---

## Что не является «структурой проекта», но рядом

| Имя | Роль |
|-----|------|
| `pthread_mutex_t g_malloc_mutex` | Сериализация кучи между потоками |
| Макросы `ALIGNMENT`, `TINY_MAX`, … | Числовые параметры политики аллокатора |
| Цветовые `C_*` макросы | Только вывод `show_alloc_mem*` / debug |

Их нет в `typedef`, но без них поведение структур (когда создавать зону, как резать блок) неполное.

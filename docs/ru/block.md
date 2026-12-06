# Блок (`t_block`) в ft_malloc

Документ про устройство блока: что лежит в памяти, как связаны header и указатель пользователя, и как работает каждая функция из `src/block.c`.  
Смежные доки: [`structures.md`](structures.md), [`malloc.md`](malloc.md), [`free.md`](free.md), [`realloc.md`](realloc.md), [`how-it-works.md`](how-it-works.md).

---

## 1. Зачем нужен блок

ОС через `mmap` отдаёт **крупный** кусок памяти (зону). Аллокатору нужно резать его на мелкие куски под запросы `malloc(32)`, `malloc(64)` и т.д.

**Блок** — минимальная единица учёта внутри зоны:

- служебный заголовок (`t_block`) — размер, свободен ли, соседи;
- сразу после него — **payload** (байты, которые видит программа).

Пользователь никогда не получает указатель на заголовок. `malloc` возвращает адрес **сразу после** `t_block`.

---

## 2. Структура `t_block`

```c
typedef struct s_block
{
	size_t			size;   /* размер payload в байтах */
	size_t			free;   /* 1 = свободен, 0 = занят */
	struct s_block	*next;  /* следующий блок в зоне */
	struct s_block	*prev;  /* предыдущий блок в зоне */
}	t_block;
```

| Поле   | Смысл |
|--------|--------|
| `size` | Сколько байт **данных** после заголовка (без самого `t_block`). Уже выровнен под `ALIGNMENT` (16). |
| `free` | Флаг занятости. Тип `size_t`, а не `int`, чтобы структура была предсказуемее по выравниванию. |
| `next` | Правый сосед в двусвязном списке блоков этой зоны. |
| `prev` | Левый сосед. Нужен, чтобы coalesce влево работал за O(1). |

На LP64 (macOS/Linux 64-bit) обычно:

```
sizeof(t_block) = 8 + 8 + 8 + 8 = 32 байта
```

---

## 3. Раскладка в памяти

### 3.1. Один блок

```
адрес:     0x1000                         0x1020
           ┌──────────────────────────────┬──────────────────────────────────┐
           │  t_block (header, 32 байта)  │  payload (size байт)             │
           │  size | free | next | prev   │  то, что пишет программа         │
           └──────────────────────────────┴──────────────────────────────────┘
           ↑                               ↑
         block                           ptr = block_to_ptr(block)
                                         ← это возвращает malloc
```

### 3.2. Несколько блоков в зоне

```
┌─────────┬──────────┬─────────┬──────────┬─────────┬──────────┐
│ t_zone  │ t_block  │ payload │ t_block  │ payload │ t_block… │
│ header  │    A     │    A    │    B     │    B    │          │
└─────────┴──────────┴─────────┴──────────┴─────────┴──────────┘
              ↑                      ↑
         zone->blocks            A->next == B
                                 B->prev == A
```

Важно:

- блоки лежат **подряд** в одном `mmap`-регионе;
- список `next`/`prev` описывает тот же порядок, что и адреса в памяти (при нормальной нарезке через `split`);
- между payload A и header B **нет** дырки — header B начинается сразу после конца payload A.

### 3.3. Зона целиком (TINY/SMALL при создании)

При `create_zone` сначала один огромный free-блок на всю полезную площадь:

```
[ t_zone ][ t_block free, size = почти вся зона ]
```

Дальше `malloc` режет его через `split_block`.

---

## 4. Два указателя: `block` и `ptr`

Это самая частая путаница. Запомни одну таблицу:

| Имя | Тип | Куда указывает | Кто им пользуется |
|-----|-----|----------------|-------------------|
| `block` | `t_block *` | на заголовок | аллокатор |
| `ptr` | `void *` | на payload | программа (`char *s = malloc(...)`) |

Переход между ними — чистая арифметика указателей.

### 4.1. `block_to_ptr` — от header к данным

```c
void	*block_to_ptr(t_block *block)
{
	return ((void *)(block + 1));
}
```

`block + 1` — это **не** «плюс один байт».  
В C `указатель + N` сдвигает адрес на `N * sizeof(*указатель)`.

Если `block = 0x1000` и `sizeof(t_block) = 32`:

```
block + 1  →  0x1000 + 32  →  0x1020
```

Пример по шагам:

| Шаг | Выражение | Значение |
|-----|-----------|----------|
| вход | `block` | `0x1000` |
| сложение | `block + 1` | `0x1020` |
| return | `(void *)…` | `0x1020` — отдают юзеру |

Где вызывается: после успешного выделения в `malloc` / `alloc_large`.

### 4.2. `ptr_to_block` — от данных к header

```c
t_block	*ptr_to_block(void *ptr)
{
	return (((t_block *)ptr) - 1);
}
```

Обратная операция:

```
ptr = 0x1020
(t_block *)ptr - 1  →  0x1020 - 32  →  0x1000
```

| Шаг | Выражение | Значение |
|-----|-----------|----------|
| вход | `ptr` | `0x1020` |
| cast | `(t_block *)ptr` | тот же адрес, другой тип |
| вычитание | `… - 1` | `0x1000` |
| return | header | `0x1000` |

Это **ещё не проверка**. Любой мусорный `ptr` можно сдвинуть на `-1`. Настоящая валидация — в `find_block`.

---

## 5. Жизненный цикл блока

```
создание зоны
    │
    ▼
один большой free-блок
    │
    │  malloc
    ▼
find_free_block → split_block → free=0 → block_to_ptr
    │
    │  free
    ▼
find_block → free=1 → coalesce_block → (иногда munmap зоны)
    │
    │  realloc
    ▼
ужать split / расширить за счёт next / или новый malloc+copy+free
```

---

## 6. Функции `block.c` по одной

Файл = модуль «операции над блоками». Не все функции вызывают друг друга напрямую; они связаны общей моделью данных.

```
адреса:     block_to_ptr  ↔  ptr_to_block
аллокация:  find_free_block  →  split_block
освобождение: coalesce_block
валидация:  block_in_zone → validate_in_zone → find_block
            block_in_zone → find_zone_for_block
```

---

### 6.1. `find_free_block` — first-fit

```c
t_block	*find_free_block(t_zone *zone, size_t size);
```

Идёт по `zone->blocks` слева направо. Берёт **первый** блок, где:

- `block->free == 1`
- `block->size >= size`

Иначе `NULL` → вызывающий код создаст новую зону.

**Пример.** Нужно 32 байта:

```
BlockA: free=0, size=64
BlockB: free=1, size=128   ← вернём этот
BlockC: free=1, size=16
```

Почему не C? У C `size=16 < 32`. Стратегия — **first-fit** (первый подходящий), не best-fit.

---

### 6.2. `split_block` — разрезать большой блок

```c
t_block	*split_block(t_block *block, size_t size);
```

Если свободный блок сильно больше запроса, отрезаем ровно `size` (выровненный) и из остатка делаем новый free-блок справа.

**Условие «можно резать»:**

```
block->size >= size + sizeof(t_block) + ALIGNMENT
```

Иначе остаток меньше, чем header + минимум полезных данных — резать бессмысленно, возвращаем блок как есть.

**Числовой пример.**

До:

```
block @ 0x1000
  size = 200
  free = 1
  next = NULL
  prev = NULL
```

Вызов: `split_block(block, 32)` (после align size всё ещё 32).  
`sizeof(t_block) = 32`.

```
remaining = 200 - 32 - 32 = 136
new_block = (char *)block_to_ptr(block) + 32
          = 0x1020 + 32
          = 0x1040
```

После:

```
block @ 0x1000          new_block @ 0x1040
  size = 32               size = 136
  free = (пока 1)         free = 1
  next = new_block        next = NULL
  prev = NULL              prev = block
```

В памяти:

```
[ header 32 | payload 32 ][ header 32 | payload 136 ]
  ↑ block                   ↑ new_block
```

`malloc` после split ставит `block->free = 0`.

Если места впритык — split не трогает список, просто возвращает исходный `block`.

---

### 6.3. `coalesce_block` — склеить соседние free

```c
t_block	*coalesce_block(t_block *block);
```

Вызывается из `free`, когда текущий блок **уже** помечен `free = 1`.

Порядок:

1. Если **справа** (`next`) свободен — поглотить его.
2. Если **слева** (`prev`) свободен — поглотить текущий в левый и вернуть левый.

**Пример: склейка вправо.**

До (только что освободили средний):

```
A: free=0, size=32  →  B: free=1, size=64  →  C: free=1, size=16
                          ↑ block
```

Шаг 1 — справа C свободен:

```
B->size = 64 + 32 + 16 = 112   /* + sizeof(t_block) + C->size */
B->next = C->next              /* NULL */
```

После шага 1:

```
A: free=0 → B: free=1, size=112 → NULL
```

Шаг 2 — слева A занят → ничего.

Результат: один свободный блок на 112 байт payload вместо двух дырок.

**Пример: склейка влево.**

До:

```
A: free=1, size=32  →  B: free=1, size=64  →  C: free=0
                          ↑ block
```

Справа C занят — шаг 1 ничего.  
Слева A свободен:

```
A->size = 32 + 32 + 64 = 128
A->next = B->next (= C)
C->prev = A
return A
```

Без coalesce куча быстро превращается в мелкую крошку («внешняя фрагментация»).

---

### 6.4. `block_in_zone` — адрес внутри mmap-зоны?

```c
int	block_in_zone(t_zone *zone, t_block *block);
```

```
start = (uintptr_t)zone
end   = start + zone->size
addr  = (uintptr_t)block
return (addr >= start && addr < end)
```

Только проверка диапазона. **Не** смотрит linked list.  
Ответ «да» значит: адрес лежит в страницах этой зоны. Не значит «это настоящий header».

---

### 6.5. `find_zone_for_block` — какая зона владеет блоком?

```c
t_zone	*find_zone_for_block(t_block *block);
```

Обходит три списка: `g_heap.tiny` → `small` → `large`.  
Для каждой зоны зовёт `block_in_zone`. Первая подходящая — результат.

**Зачем:** после `free` нужно знать зону, чтобы вызвать `try_unmap_zone` (если зона пустая — `munmap`).

---

### 6.6. `validate_in_zone` (static) — тройная проверка

Видна только внутри `block.c`. Для **одной** зоны проверяет:

1. `block_in_zone(zone, block)` — физически внутри mapping’а;
2. `block_to_ptr(block) == ptr` — `ptr` ровно начало payload, не середина и не «случайный» сдвиг;
3. блок реально есть в списке `zone->blocks` (`cur == block`).

Если хоть одно условие ложно → `NULL`.

Так отсекаются:

- указатели не из нашей кучи;
- указатели в середину payload;
- «фейковые» headers, похожие по адресу, но не из списка.

---

### 6.7. `find_block` — главный вход валидации

```c
t_block	*find_block(void *ptr);
```

Используется в `free` и `realloc`: «этот `ptr` — наш легитимный malloc-указатель?»

Алгоритм:

1. `ptr == NULL` → `NULL`
2. `block = ptr_to_block(ptr)` — кандидат на header
3. `lists[] = { &tiny, &small, &large }`
4. Для каждой зоны: `found = validate_in_zone(zone, block, ptr)`
5. Нашли → вернуть `block`; иначе → `NULL`

#### Пример: успешный поиск

Исходные данные:

```
ptr              = 0x10010020
g_heap.tiny      → ZoneA @ 0x10010000 → NULL
g_heap.small     → NULL
g_heap.large     → NULL

В ZoneA один блок:
  header @ 0x10010000
  payload @ 0x10010020
```

Построчно:

| Строка / шаг | Переменная | Значение |
|--------------|------------|----------|
| вход | `ptr` | `0x10010020` |
| `ptr_to_block` | `block` | `0x10010000` |
| `lists[0..2]` | адреса полей | `&g_heap.tiny/small/large` |
| `i = 0` | смотрим TINY | |
| `zone = *lists[0]` | `zone` | ZoneA `0x10010000` |
| `validate_in_zone` | `found` | `0x10010000` |
| `if (found)` | return | **успех**, small/large не трогаем |

#### Пример: блок во второй зоне

```
ptr = 0x10020020   /* payload в ZoneB */
tiny: ZoneA → ZoneB → NULL
```

| Итерация | `zone` | `found` | Действие |
|----------|--------|---------|----------|
| 1 | ZoneA | `NULL` | блок не в диапазоне / не в списке |
| 2 | ZoneB | header ZoneB | `return found` |

#### Пример: мусорный указатель

```
find_block((void *)0xDEADBEEF);
block = 0xDEADBEEF - 32 = 0xDEADBED0
```

Все зоны → `validate_in_zone` = `NULL` → `return NULL`.  
`free` увидит `NULL` и сделает `debug_abort("invalid free")` (если включён abort) либо просто выйдет.

---

## 7. Кто кого зовёт снаружи

### `malloc` (TINY/SMALL)

```
alloc_in_zone
  → find_free_block(zone, size)
  → split_block(block, size)
  → block->free = 0
  → block_to_ptr(block)          // вернуть юзеру
```

### `free`

```
find_block(ptr)                  // валидация
  → ptr_to_block
  → validate_in_zone
       → block_in_zone
       → block_to_ptr
block->free = 1
find_zone_for_block(block)       // для munmap
  → block_in_zone
coalesce_block(block)
try_unmap_zone(zone)             // в zone.c
```

### `realloc`

```
find_block(ptr)
если уменьшаем     → split_block, тот же ptr
если справа хватает → «съесть» next, split_block
иначе              → malloc + memcpy + free
                     (снова find_free_block / split / find_block / coalesce)
```

---

## 8. Инварианты (можно сказать на защите)

1. Payload начинается сразу после `t_block`: `ptr == (void *)(block + 1)`.
2. `block->size` — только payload, **без** размера заголовка.
3. Соседние блоки в списке — соседние и в адресах (после split/coalesce).
4. `free`/`realloc` **не** доверяют голому `ptr - 1`: только результат `find_block`.
5. Split не создаёт остаток меньше, чем `sizeof(t_block) + ALIGNMENT`.
6. Coalesce вызывается только на уже помеченном `free = 1` блоке.

---

## 9. Одной фразой

> `t_block` — заголовок перед пользовательскими данными; `block.c` умеет переводить адреса, искать free first-fit, резать и склеивать блоки и строго проверять, что указатель из `free`/`realloc` принадлежит нашей куче.

---

## 10. Шпаргалка по функциям

| Функция | Вход | Выход | Роль |
|---------|------|-------|------|
| `block_to_ptr` | `t_block *` | `void *` | header → payload |
| `ptr_to_block` | `void *` | `t_block *` | payload → header (без проверки) |
| `find_free_block` | зона, size | блок / NULL | first-fit |
| `split_block` | блок, size | тот же блок | отрезать хвост в новый free |
| `coalesce_block` | free-блок | (возможно другой) free-блок | склеить соседей |
| `block_in_zone` | зона, блок | 0/1 | адрес в диапазоне mmap |
| `find_zone_for_block` | блок | зона / NULL | владелец для unmap |
| `validate_in_zone` | зона, блок, ptr | блок / NULL | тройная проверка (static) |
| `find_block` | ptr | блок / NULL | легитимный ли указатель |

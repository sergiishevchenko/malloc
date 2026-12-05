# Как работает проект

Подробное описание устройства `ft_malloc`: от сборки до путей `malloc` / `free` / `realloc`.  
Структуры разобраны отдельно в [`structures.md`](structures.md); контракты API — в [`malloc.md`](malloc.md), [`free.md`](free.md), [`realloc.md`](realloc.md).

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

## 2. Карта файлов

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

## 3. Модель памяти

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

## 4. Жизненный цикл зоны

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

## 5. Операции над блоками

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

## 6. Путь `malloc`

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

## 7. Путь `free`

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

## 8. Путь `realloc`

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

## 9. Потоки

Один глобальный `pthread_mutex_t g_malloc_mutex`:

- любая публичная операция с кучей под ним;
- `show_alloc_mem*` тоже лочат — дамп консистентен;
- внутри `*_unlocked` повторный lock запрещён по задумке.

Это простая и корректная модель (один большой lock), не самая параллельная: потоки сериализуются на каждой аллокации.

---

## 10. Отладка (`debug.c`)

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

## 11. Дамп памяти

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

## 12. Сборка и подмена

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

## 13. Сквозной пример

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

## 14. Инварианты (на что опирается код)

1. Payload всегда с выровненного адреса; `block->size` кратен 16 (после align/split).
2. Блоки одной зоны не пересекаются и покрывают область после `t_zone` (с учётом заголовков).
3. `block->free` отражает реальное состояние; double free детектится до повторной порчи списка.
4. Указатель пользователя валиден iff `find_block` его находит.
5. Пока удерживается `g_malloc_mutex`, структура кучи не меняется из других потоков.
6. Единственная «вечная» TINY/SMALL зона каждого типа может оставаться пустой — это не утечка mapping’а навсегда в смысле бага, а кэш; large так не кэшируется.

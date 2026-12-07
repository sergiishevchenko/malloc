# Отладка (`debug`) в ft_malloc

Документ про бонусную отладку: env-флаги, scribble, verbose, abort, история аллокаций и стек.  
Код: `src/debug.c`, типы — `t_debug` / `t_alloc_record` в `includes/ft_malloc.h`.  
Смежные доки: [`structures.md`](structures.md), [`malloc.md`](malloc.md), [`free.md`](free.md), [`mutex.md`](mutex.md), [`how-it-works.md`](how-it-works.md).

---

## 0. Карта одной картинкой

```
                        g_heap.debug  (t_debug)
 ┌──────────────────────────────────────────────────────────┐
 │ scribble │ abort │ verbose │ stack │ initialized         │
 │    0/1   │  0/1  │   0/1   │  0/1  │    0/1              │
 ├──────────────────────────────────────────────────────────┤
 │ history[64]  ← кольцевой буфер t_alloc_record            │
 │ history_index                                            │
 └──────────────────────────────────────────────────────────┘
         ▲              ▲               ▲
         │              │               │
   FT_MALLOC_*     malloc/free     show_alloc_mem_ex
   из getenv       вызывают        печатает history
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

## 1. Зачем это нужно

Базовый subject — `malloc`/`free`/`realloc`/`show_alloc_mem`.  
Debug — **бонус**: ловить ошибки кучи быстрее, чем «segfault где-то потом».

| Фича | Ловит / помогает |
|------|------------------|
| scribble | use-after-free, неинициализированное чтение |
| abort | invalid / double free сразу падают |
| verbose | трассировка вызовов в stderr |
| stack + history | «кто аллоцировал этот ptr» |

По умолчанию всё **выключено** (флаги = 0) — нулевая цена в hot path, кроме лёгких `if`.

---

## 2. Структуры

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

Живёт как поле `g_heap.debug` — не отдельный глобал.

```
g_heap
 ├── tiny / small / large
 └── debug  ← вот это
       ├── флаги
       └── history[0..63]
```

| Поле | Смысл |
|------|--------|
| `scribble` | заливать память паттернами |
| `abort_on_error` | `abort()` на invalid/double free |
| `verbose` | лог malloc/free/realloc в fd 2 |
| `stack` | писать/хранить историю + return address |
| `initialized` | env уже прочитан (один раз) |
| `history[]` | кольцо записей |
| `history_index` | сколько всего записей / куда писать дальше |

### 2.2. `t_alloc_record`

```c
typedef struct s_alloc_record
{
	void	*ptr;
	size_t	size;
	void	*stack[STACK_DEPTH];  /* 8, реально заполняем 1 */
	int		stack_depth;
	int		used;
}	t_alloc_record;
```

```
одна запись:
┌─────────┬────────┬──────────────────┬───────┬──────┐
│ ptr     │ size   │ stack[0..7]      │ depth │ used │
│ 0x1020  │ 32     │ ret addr         │ 1     │ 1/0  │
└─────────┴────────┴──────────────────┴───────┴──────┘
```

| Поле | Смысл |
|------|--------|
| `ptr` | указатель, отданный юзеру |
| `size` | размер аллокации |
| `stack[]` | адреса возврата (сейчас пишем `stack[0]`) |
| `stack_depth` | сколько слотов занято |
| `used` | `1` = живая аллокация в истории, `0` = слот свободен / freed |

---

## 3. Переменные окружения

Включаются **до** запуска программы (или до первого вызова malloc):

```bash
export FT_MALLOC_SCRIBBLE=1
export FT_MALLOC_ABORT=1
export FT_MALLOC_VERBOSE=1
export FT_MALLOC_STACK=1

./твой_тест
# или
FT_MALLOC_VERBOSE=1 FT_MALLOC_SCRIBBLE=1 ./тест
```

| Env | Поле | Значение «вкл» |
|-----|------|----------------|
| `FT_MALLOC_SCRIBBLE` | `scribble` | первый символ `'1'` |
| `FT_MALLOC_ABORT` | `abort_on_error` | `'1'` |
| `FT_MALLOC_VERBOSE` | `verbose` | `'1'` |
| `FT_MALLOC_STACK` | `stack` | `'1'` |

Любое другое значение / отсутствие → флаг `0`.

```
  getenv("FT_MALLOC_SCRIBBLE")
           │
           ├─ NULL          → 0
           ├─ "1..."        → 1
           └─ "0" / "yes"   → 0   (строго первый байт == '1')
```

---

## 4. Функции `debug.c` по одной

```
debug_init          ← читает env один раз
    │
    ├── scribble ──► debug_scribble_alloc / _free
    ├── abort    ──► debug_abort
    ├── verbose  ──► debug_verbose_alloc / _free / _realloc
    └── stack    ──► debug_on_alloc / _on_free / _print_history
```

---

### 4.1. `debug_init` — один раз на процесс

```c
if (g_heap.debug.initialized)
    return;
g_heap.debug.initialized = 1;
/* getenv → флаги */
ft_bzero(history);
history_index = 0;
```

```
первый malloc/free/realloc/show_ex
         │
         ▼
   initialized == 0 ?
         │да
         ▼
   прочитать 4 env
   обнулить history[64]
   initialized = 1
         │
         ▼
   следующие вызовы → мгновенный return
```

Зовут из `malloc_unlocked` / `free_unlocked` / `realloc_unlocked` / `show_alloc_mem_ex` **уже под мьютексом** — гонки на `initialized` нет.

---

### 4.2. Scribble — заливка паттернами

```
ALLOC:  memset(ptr, 0xAA, size)     «свежая» память выглядит как AA AA AA…
FREE:   memset(ptr, 0x55, size)     после free — 55 55 55…
```

```
до malloc (мусор):     ?? ?? ?? ??
после scribble_alloc:  AA AA AA AA AA AA …
юзер пишет "Hi":       48 69 AA AA …      (если не затёр всё)
после free scribble:   55 55 55 55 55 …
```

**Зачем `0xAA`:** если читать память до записи — увидишь характерный паттерн, а не «случайно нули».  
**Зачем `0x55`:** use-after-free часто продолжает читать старые данные; после free там `55` — баг всплывает быстрее.

```
debug_scribble_alloc(ptr, size)
  if (scribble && ptr && size)
      ft_memset(ptr, 0xAA, size);

debug_scribble_free(ptr, size)
  if (scribble && ptr && size)
      ft_memset(ptr, 0x55, size);
```

Где в коде:

```
malloc:  split → free=0 → block_to_ptr → scribble_alloc → on_alloc
free:    find_block → … → on_free → scribble_free → free=1 → coalesce
```

Порядок на free важен: сначала история/`on_free`, потом заливка — иначе можно затереть то, что ещё нужно отладчику (здесь size уже в локальной логике через `block->size`).

---

### 4.3. `debug_abort` — жёсткий стоп

```c
if (!abort_on_error)
    return;
/* красный текст в stderr */
abort();
```

```
invalid free / double free / invalid realloc
              │
              ▼
     abort_on_error?
         │нет → просто return (операция отменена)
         │да
         ▼
     "ft_malloc: invalid free\n"  → stderr
     abort()  → процесс умирает (core / signal)
```

Сообщения из кода:

| Откуда | Текст |
|--------|--------|
| `free` | `"invalid free"` |
| `free` | `"double free"` |
| `realloc` | `"invalid realloc"` |

Без `FT_MALLOC_ABORT=1` ошибки **молча игнорируются** (функция выходит) — удобно не ронять весь процесс, но баг можно не заметить.

---

### 4.4. Verbose — лог в stderr

Печать **после** работы, из обёрток `malloc` / `free` / `realloc` (под мьютексом, до unlock).

```
● malloc(32) = 0x10010020
● free(0x10010020)
● realloc(0x10010020, 64) = 0x10010020
```

Цвета (если терминал поддерживает):

```
malloc  — зелёный
free    — красный
realloc — жёлтый
числа size — жёлтый
адреса — cyan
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

Удобно смотреть порядок вызовов при `LD_PRELOAD` / тестах.

---

### 4.5. История аллокаций (кольцо)

Работает **только** при `FT_MALLOC_STACK=1` (`debug.stack`).

#### Запись: `debug_on_alloc`

```
history_index = 0
slot = history[ history_index % 64 ]

slot.ptr  = ptr
slot.size = size
slot.used = 1
slot.stack[0] = __builtin_return_address(0)   // кто нас вызвал
slot.stack_depth = 1
history_index++
```

```
кольцо на 64 слота:

 index:  0   1   2  …  63  0   1  …
        [A] [B] [C] … [..][A'] …     ← на 65-й перезапишет слот 0

 history_index растёт всегда: 0,1,2,…,100,…
 индекс слота = history_index % HISTORY_SIZE
```

```
ДО (index=2):
  [rec0 used] [rec1 used] [rec2 empty] …

on_alloc(ptr=0xABC, 32):
  пишем в history[2]
  index → 3

ПОСЛЕ:
  [rec0] [rec1] [rec2: 0xABC,32,used=1] [empty] …
```

`__builtin_return_address(0)` — адрес возврата текущей функции (грубый «кто сверху в стеке»). Полный backtrace на 8 уровней в коде не разворачивается — `STACK_DEPTH=8` зарезервирован, заполняется один слот.

#### Снятие: `debug_on_free`

Линейный поиск по `history[0..63]`:

```
найти запись: used==1 && ptr==освобождаемый
  → used = 0
  → return
```

```
history:  [ptr=A used] [ptr=B used] [ptr=C used]
free(B):
          [ptr=A used] [ptr=B used=0] [ptr=C used]
```

Если запись уже вытеснена кольцом — просто ничего не находим (история неполная, это ок для кольца).

#### Печать: `debug_print_history`

Зовётся из `show_alloc_mem_ex`. Печатает **живые** (`used=1`) записи в порядке от старых к новым:

```
Alloc history (most recent last):
  0x10010020 : 32 bytes  ret=0x10400abc
  0x10010060 : 64 bytes  ret=0x10400b10
```

Схема выбора индекса при переполнении кольца:

```
если history_index ≤ 64:  печатаем 0 .. index-1
если history_index > 64:  окно из 64 последних
  idx = (history_index - 64 + i) % 64
```

```
index=70, HISTORY=64
окно = слоты соответствующие аллокациям #6..#69
(первые 6 уже затёрты)
```

---

## 5. Когда что вызывается

### `malloc`

```
malloc(size)
  lock
  malloc_unlocked
    debug_init()
    … выделить …
    debug_scribble_alloc(ptr, size)   // если scribble
    debug_on_alloc(ptr, size)         // если stack
  debug_verbose_alloc(ptr, size)      // если verbose
  unlock
```

### `free`

```
free(ptr)
  lock
  debug_verbose_free(ptr)             // лог до работы
  free_unlocked
    debug_init()
    find_block → иначе debug_abort("invalid free")
    already free → debug_abort("double free")
    debug_on_free(ptr, size)          // если stack
    debug_scribble_free(ptr, size)    // если scribble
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
  … hexdump зон …
  debug_print_history()               // если stack
unlock
```

---

## 6. Типичные сценарии отладки

### Поймать use-after-free

```bash
FT_MALLOC_SCRIBBLE=1 FT_MALLOC_ABORT=1 ./prog
```

```
char *p = malloc(16);
free(p);
p[0] = 'x';     // пишем в 0x55-память — ещё не abort
                 // но если дальше читаешь как указатель/строку —
                 // паттерн 55 выдаёт UAF в отладчике / sanitizer-мышлении
```

### Увидеть все вызовы

```bash
FT_MALLOC_VERBOSE=1 ./тест 2> alloc.log
```

### Кто держал указатель

```bash
FT_MALLOC_STACK=1 ./тест
# в программе / тесте:
show_alloc_mem_ex();
```

### Всё сразу

```bash
FT_MALLOC_SCRIBBLE=1 FT_MALLOC_ABORT=1 \
FT_MALLOC_VERBOSE=1 FT_MALLOC_STACK=1 ./тест
```

---

## 7. Связь с мьютексом

Все `debug_*` в рабочих путях вызываются **под** `g_malloc_mutex`:

- `debug_init` безопасно ставит `initialized`;
- history не рвётся между потоками;
- verbose-строки не перемешиваются посередине (целиком под lock).

`debug_abort` → `abort()` убивает процесс; отпускать мьютекс не обязательно.

Подробнее: [`mutex.md`](mutex.md).

---

## 8. Инварианты

1. Env читается один раз; смена переменных в runtime не подхватывается.
2. Scribble/verbose/abort/history **не** влияют на корректность кучи — только наблюдаемость.
3. History пишется только при `stack=1`; иначе `on_alloc`/`on_free` — no-op.
4. Кольцо 64: старые записи теряются, это ожидаемо.
5. `used=0` после free; перезапись слота новым alloc тоже затирает старое.
6. Без флагов hot path почти пустой: пара `if (flag)`.

---

## 9. Одной фразой

> Debug — опциональный слой над кучей: env включает scribble-паттерны, abort на битых free, verbose-лог и кольцевую историю аллокаций со стеком для `show_alloc_mem_ex`.

---

## 10. Шпаргалка по функциям

| Функция | Env | Роль |
|---------|-----|------|
| `debug_init` | все | Один раз прочитать флаги, обнулить history |
| `debug_scribble_alloc` | SCRIBBLE | `memset(ptr, 0xAA, size)` |
| `debug_scribble_free` | SCRIBBLE | `memset(ptr, 0x55, size)` |
| `debug_abort` | ABORT | Сообщение + `abort()` |
| `debug_verbose_alloc` | VERBOSE | Лог malloc |
| `debug_verbose_free` | VERBOSE | Лог free |
| `debug_verbose_realloc` | VERBOSE | Лог realloc |
| `debug_on_alloc` | STACK | Запись в history + return address |
| `debug_on_free` | STACK | Пометить запись `used=0` |
| `debug_print_history` | STACK | Печать живых записей (из show_ex) |

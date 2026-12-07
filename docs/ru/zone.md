# Зона (`t_zone`) в ft_malloc

Документ про зоны: что такое зона, TINY/SMALL/LARGE, как считается размер, создание через `mmap`, списки, unmap.  
Код: `src/zone.c`, размеры — `src/size.c`.  
Смежные доки: [`structures.md`](structures.md), [`block.md`](block.md), [`mmap-munmap.md`](mmap-munmap.md), [`malloc.md`](malloc.md), [`free.md`](free.md), [`how-it-works.md`](how-it-works.md).

---

## 0. Карта одной картинкой

```
                         ┌─────────────────────────────────────┐
                         │              g_heap                 │
                         │  tiny ●    small ●    large ●       │
                         └────┬──────────┬──────────┬──────────┘
                              │          │          │
              ┌───────────────▼──┐  ┌────▼────┐  ┌──▼──────────┐
              │  TINY list       │  │ SMALL   │  │ LARGE list  │
              │  Zone ↔ Zone …   │  │ Zone …  │  │ Zone ↔ …    │
              └────────┬─────────┘  └────┬────┘  └──────┬──────┘
                       │                 │              │
                       ▼                 ▼              ▼
         один mmap = одна t_zone                  обычно 1 блок
   ┌──────────────────────────────────────┐
   │ t_zone | t_block | payload | t_block…│
   └──────────────────────────────────────┘
```

```mermaid
flowchart TB
  subgraph HEAP["g_heap"]
    T[tiny]
    S[small]
    L[large]
  end
  T --> ZT1[TINY zone]
  T --> ZT2[TINY zone]
  S --> ZS1[SMALL zone]
  L --> ZL1["LARGE zone = 1 alloc"]
  ZT1 --> B["blocks: H|pay | H|pay | FREE…"]
```

---

## 1. Зачем нужна зона

Ядро через `mmap` отдаёт **страницы** (4K / 16K), а не «32 байта».  
Зона — это один такой регион + заголовок `t_zone` в начале.

| Уровень | Единица | Кто создаёт |
|---------|---------|-------------|
| ОС | страницы | `mmap` / `munmap` |
| Аллокатор | **зона** | `create_zone` / `create_large_zone` |
| Аллокатор | блок | `split` / `coalesce` внутри зоны |
| Программа | `void *` | `malloc` |

```
программа          ft_malloc                 ядро
   │                  │                        │
   │ malloc(32) ─────►│ нет места в TINY?      │
   │                  │ create_zone(TINY)      │
   │                  │ mmap(много КБ) ───────►│
   │                  │◄── регион ─────────────│
   │                  │ init 1 FREE блок       │
   │                  │ split → отдать ptr     │
   │◄── ptr ──────────│                        │
```

---

## 2. Структура `t_zone`

```c
typedef struct s_zone
{
	size_t			size;    /* полный размер mmap-региона */
	t_zone_type		type;    /* TINY / SMALL / LARGE */
	t_block			*blocks; /* голова списка блоков */
	struct s_zone	*next;   /* следующая зона того же типа */
}	t_zone;
```

### Поля в памяти

```
 zone @ 0x1000
 ┌────────┬────────┬──────────┬────────┐
 │ size   │ type   │ blocks*  │ next*  │  ← sizeof(t_zone)
 └────────┴────────┴────┬─────┴────────┘
                        │
                        ▼ обычно zone + 1
                 ┌──────────┬─────────────┐
                 │ t_block  │  payload…   │
                 └──────────┴─────────────┘
```

| Поле     | Смысл |
|----------|--------|
| `size`   | Весь mapping (заголовок зоны + все блоки), кратен page size |
| `type`   | В какой список `g_heap` зона входит |
| `blocks` | Первый `t_block`; почти всегда `(t_block *)(zone + 1)` |
| `next`   | Следующая зона **того же** типа; список по возрастанию адреса |

---

## 3. Три типа зон

```
размер запроса (после align)
─────────────────────────────────────────────────────────►
0          128              1024                    …
│◄ TINY ►│◄── SMALL ──►│◄────── LARGE ──────────────►│
 ZONE_TINY   ZONE_SMALL         ZONE_LARGE
 ≤ TINY_MAX  ≤ SMALL_MAX        > SMALL_MAX
```

| Тип | Условие | Политика |
|-----|---------|----------|
| `ZONE_TINY` | `size ≤ 128` | Общая зона на ≥100 аллокаций max-размера |
| `ZONE_SMALL` | `size ≤ 1024` | То же для medium |
| `ZONE_LARGE` | `size > 1024` | **Отдельный** `mmap` на каждый запрос |

Выбор: `zone_type_for_size()` в `size.c`.

```mermaid
flowchart LR
  N[aligned size] --> A{≤ 128?}
  A -->|да| T[TINY]
  A -->|нет| B{≤ 1024?}
  B -->|да| S[SMALL]
  B -->|нет| L[LARGE]
```

---

## 4. Раскладка зоны в RAM

### 4.1. TINY / SMALL

```
адрес растёт ─────────────────────────────────────────────────────►

┌──────────┬─────────┬────────┬─────────┬────────┬─────────────────┐
│ t_zone   │ header  │ pay A  │ header  │ pay B  │ FREE остаток    │
│ header   │   A     │        │   B     │        │                 │
└──────────┴─────────┴────────┴─────────┴────────┴─────────────────┘
 ↑                    ↑
 zone                 zone->blocks (= zone + 1 при создании)

весь прямоугольник = zone->size байт от mmap
```

При **создании** — один огромный FREE:

```
[ t_zone ][████████████████ FREE, почти вся зона ████████████████]
```

После пары `malloc`:

```
[ t_zone ][H|USED][H|USED][████████ FREE хвост ████████]
```

### 4.2. LARGE

```
┌──────────┬─────────┬──────────────────────────────┐
│ t_zone   │ header  │ payload (ровно под запрос,   │
│          │ free=0  │ выровненный) + паддинг до    │
│          │ сразу   │ кратности страницы           │
│          │ занят   │                              │
└──────────┴─────────┴──────────────────────────────┘
 один блок на всю зону; после free → почти всегда munmap
```

---

## 5. Как считается размер зоны (`zone_size_for`)

Только для TINY/SMALL (LARGE считает `create_large_zone` сам).

```c
slot   = sizeof(t_block) + max_payload;   // TINY: 32+128, SMALL: 32+1024
needed = sizeof(t_zone) + MIN_ALLOCATIONS * slot;  // ≥ 100 слотов
return round_up(needed, page_size);
```

```
          sizeof(t_zone)
               │
               ▼
┌──────┬──── slot ────┬──── slot ────┬ ··· ×100 ··· ┐
│ zone │ H + max_pay  │ H + max_pay  │              │
└──────┴──────────────┴──────────────┴──────────────┘
 │◄──────────── needed ────────────────────────────►│
 │◄──────────── округлить вверх до page ───────────►│  = zone->size
```

Зачем ≥100: subject требует, чтобы TINY/SMALL зона вмещала минимум сотню аллокаций максимального для типа размера.

Округление до страницы:

```
page = 4096
needed = 10000
total  = ((10000 + 4095) / 4096) * 4096 = 12288
```

---

## 6. Функции `zone.c` по одной

```
создание:   init_zone_block ← create_zone
            create_large_zone  (свой путь)
список:     push_zone / remove_zone   (сорт. по адресу)
освобожд.:  zone_is_empty → try_unmap_zone → munmap
размеры:    zone_size_for / zone_type_for_size  (size.c)
```

---

### 6.1. `init_zone_block` (static) — первый FREE на всю зону

```c
block = (t_block *)(zone + 1);
block->size = zone->size - sizeof(t_zone) - sizeof(t_block);
block->free = 1;
block->next = block->prev = NULL;
zone->blocks = block;
```

```
ДО init:     [ t_zone |??????????????????????????????]
ПОСЛЕ:       [ t_zone | header FREE |████ payload ████]
                        ↑
                   zone->blocks
                   size = zone->size - hdr_zone - hdr_block
```

Числовой пример (`zone->size = 12288`, headers по 32):

```
block->size = 12288 - 32 - 32 = 12224
```

---

### 6.2. `create_zone` — TINY/SMALL

```
create_zone(ZONE_TINY)
       │
       ▼
 zone_size_for(TINY)  →  например 12288
       │
       ▼
 mmap(NULL, 12288, READ|WRITE, ANON|PRIVATE, -1, 0)
       │
       ├─ MAP_FAILED → return NULL
       │
       ▼
 zone->size / type / next = …
 init_zone_block(zone)
 return zone
```

```
результат:
┌─────────────────────────────────────────────┐
│ mmap-регион 12288 байт                      │
│ ┌──────┬──────────────────────────────────┐ │
│ │ zone │ один FREE блок на ~12224 payload │ │
│ └──────┴──────────────────────────────────┘ │
└─────────────────────────────────────────────┘
 ещё НЕ в g_heap — push_zone сделает malloc
```

---

### 6.3. `create_large_zone` — под конкретный size

```
size = align_size(size)
headers = sizeof(t_zone) + sizeof(t_block)
total = headers + size
total = round_up(total, page)

mmap(total)
блок сразу:
  free = 0          ← уже занят
  size = aligned    ← ровно под запрос (не «весь хвост страницы»)
```

```
запросили 2000 → align 2000 (уже кратно 16)
headers = 64
total сырой = 2064
page 4096 → total = 4096

┌────────┬────────┬────────────┬─────────────┐
│ t_zone │ t_block│ payload    │  паддинг    │
│        │ size=  │ 2000 байт  │ до 4096     │
│        │ 2000   │ free=0     │ (не в size) │
└────────┴────────┴────────────┴─────────────┘
 │◄──────────── zone->size = 4096 ──────────►│
```

Паддинг до страницы **не** считается свободным блоком — LARGE всегда один блок. При `free` зона пустая → `munmap` всего региона.

Overflow-guard: если `size > SIZE_MAX - headers - page` → `NULL`.

---

### 6.4. `push_zone` — вставить по адресу

Список зон **отсортирован по возрастанию** `(uintptr_t)zone`.  
Нужно для стабильного `show_alloc_mem` и предсказуемого обхода.

```
ДО:     head → Zone@0x3000 → Zone@0x5000 → NULL
push Zone@0x4000

ПОСЛЕ:  head → 0x3000 → 0x4000 → 0x5000 → NULL
```

Алгоритм:

```
если список пуст ИЛИ zone < head:
    zone->next = head
    head = zone
иначе:
    идти пока cur < zone
    вставить между prev и cur
```

```
адреса:     0x3000      0x4000      0x5000
              │           │           │
            ZoneA  ──►  NEW   ──►  ZoneB
              │                       │
            prev                    cur
```

---

### 6.5. `remove_zone` — выкинуть из списка

Обычное удаление из односвязного списка:

```
ДО:     head → A → B → C → NULL
remove B

ПОСЛЕ:  head → A → C → NULL
```

Если снимаем голову: `*list = zone->next`.  
Саму память **не** освобождает — это делает `munmap` в `try_unmap_zone`.

---

### 6.6. `zone_is_empty` — все блоки free?

```
blocks → [USED] → [FREE] → …    → return 0 (не пуста)
blocks → [FREE] → [FREE] → …    → return 1 (пуста)
blocks == NULL                  → return 1
```

```
  ┌─────┐   ┌─────┐   ┌─────┐
  │FREE │──►│FREE │──►│FREE │──► NULL     zone_is_empty = 1
  └─────┘   └─────┘   └─────┘

  ┌─────┐   ┌─────┐
  │USED │──►│FREE │──► NULL               zone_is_empty = 0
  └─────┘   └─────┘
```

---

### 6.7. `try_unmap_zone` — вернуть страницы ОС

```
try_unmap_zone(zone)
       │
       ▼
 выбрать list: tiny / small / large по zone->type
       │
       ▼
 zone_is_empty? ──нет──► return (ничего)
       │да
       ▼
 TINY/SMALL и это ЕДИНСТВЕННАЯ зона в списке?
       │
       ├─ да ──► return (кэш: не отдаём последнюю зону)
       │
       └─ нет / LARGE ──► remove_zone + munmap(zone, zone->size)
```

```
Политика «последняя TINY/SMALL живёт»:

  tiny → ZoneA → NULL     и ZoneA пустая
         ^^^^^^
         не unmap — следующий malloc(32) без нового mmap

  tiny → ZoneA → ZoneB → NULL,  ZoneB пустая
         unmap ZoneB OK

  large → любая пустая → всегда unmap
```

```mermaid
flowchart TD
  Start[try_unmap_zone] --> Empty{zone_is_empty?}
  Empty -->|нет| Stop1[return]
  Empty -->|да| Last{"TINY/SMALL и единственная?"}
  Last -->|да| Stop2[оставить как кэш]
  Last -->|нет| Unmap[remove_zone + munmap]
```

Зачем кэш: иначе каждый `malloc`+`free` мелкого размера дёргал бы `mmap`/`munmap`.

---

## 7. Кто кого зовёт снаружи

### `malloc` TINY/SMALL

```
alloc_in_zone
  │
  ├─ обход существующих зон: find_free_block
  │     нашли → split → return
  │
  └─ не нашли:
        create_zone(type)
        push_zone(list, zone)
        find_free_block → split → return
```

### `malloc` LARGE

```
alloc_large
  create_large_zone(size)
  push_zone(&g_heap.large, zone)
  block_to_ptr(zone->blocks)
```

### `free`

```
find_block → coalesce → find_zone_for_block
                              │
                              ▼
                       try_unmap_zone
```

---

## 8. Зона vs блок (шпаргалка)

| | Зона | Блок |
|--|------|------|
| Структура | `t_zone` | `t_block` |
| Откуда память | `mmap` | внутри зоны |
| Сколько | мало (списки) | много |
| Аналог | «арена» / chunk от ОС | «ячейка» под один malloc |
| Файл | `zone.c` | `block.c` |

```
ZONE = контейнер          BLOCK = содержимое
[======== mmap ========]
[ zone | block | block ]
         └─── режем и склеиваем
```

---

## 9. Инварианты

1. `zone->blocks` указывает внутрь `[zone, zone+zone->size)`.
2. Первый блок при создании TINY/SMALL — `(t_block *)(zone + 1)`.
3. Списки `tiny`/`small`/`large` отсортированы по адресу зоны.
4. LARGE: ровно один блок, при создании уже `free = 0`.
5. Последнюю единственную TINY/SMALL зону не `munmap`’им, даже если пустая.
6. `zone->size` всегда кратен page size.

---

## 10. Одной фразой

> Зона — один `mmap`-регион с заголовком `t_zone`; TINY/SMALL режутся на много блоков и переиспользуются, LARGE = один запрос / один mapping, а `try_unmap_zone` возвращает пустые зоны ОС (кроме последней мелкой как кэша).

---

## 11. Шпаргалка по функциям

| Функция | Роль |
|---------|------|
| `init_zone_block` | Первый FREE блок на всю полезную площадь (static) |
| `create_zone` | `mmap` TINY/SMALL + init |
| `create_large_zone` | `mmap` под конкретный size, блок сразу USED |
| `push_zone` | Вставить в список по адресу |
| `remove_zone` | Убрать из списка (без munmap) |
| `zone_is_empty` | Все блоки free? |
| `try_unmap_zone` | Если пусто (и не единственная TINY/SMALL) → remove + munmap |
| `zone_size_for` | Размер TINY/SMALL зоны (`size.c`) |
| `zone_type_for_size` | TINY/SMALL/LARGE по size (`size.c`) |

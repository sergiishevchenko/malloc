# Как проверить проект

Документ описывает, как собрать аллокатор, запустить проверки.

## Быстрый старт

```sh
make          # собрать libft_malloc.so
make test     # то же + запуск ./tests/run.sh
```

Или только тесты (скрипт сам вызовет `make`):

```sh
./tests/run.sh
```

Очистка объектов, `.so` и бинарников тестов:

```sh
make fclean
```

Успех: в конце скрипта будет `All test runners finished`, отдельные suites не упадут с ненулевым кодом.

---

## Что происходит при `make test`

1. Собирается shared library `libft_malloc_<hosttype>.so` и symlink `libft_malloc.so`.
2. Компилируются пять тестовых программ из `tests/*.c`.
3. Они запускаются по очереди.
4. Дополнительно проверяется debug-режим и preload обычной команды `ls`.

Файлы без расширения (`tests/test_basic` и т.п.) — это **собранные бинарники**, не дубликаты исходников. Их удаляет `make fclean`.

---

## Проверки по одной

### 1. `test_basic` — базовый smoke

**Зачем:** быстро убедиться, что `malloc` / `free` / `realloc` и дампы вообще работают.

**Что проверяет:**

| Проверка | Смысл |
|----------|--------|
| `malloc(0)` | Возвращает не-NULL (в этой реализации как минимум 1 байт) |
| Выравнивание на 16 | Указатель кратен 16 |
| `free(NULL)` | Безопасный no-op |
| TINY / SMALL / LARGE | Разные размеры попадают в разные зоны |
| `realloc` grow/shrink | Увеличение и уменьшение, данные сохраняются |
| `realloc(NULL, n)` | Эквивалент `malloc(n)` |
| `realloc(ptr, 0)` | Эквивалент `free`, возвращает `NULL` |
| `show_alloc_mem` / `_ex` | Дампы не падают |
| Много tiny alloc/free | Нет утечек/крашей на повторах и >100 аллокаций |

---

### 2. `test_coalesce` — склейка свободных блоков

**Зачем:** проверить, что после `free` соседние дыры объединяются и место переиспользуется.

**Что делает:**

1. Выделяет три блока подряд `A B C`.
2. Освобождает средний `B`.
3. Снова выделяет блок того же размера — желательно получить тот же адрес (`B` переиспользован).
4. Освобождает соседей и выделяет больший кусок — это должно сработать после coalesce.
5. Печатает `show_alloc_mem`.

Если адрес не совпал — может быть `NOTE` (не всегда fatal), но большой alloc после склейки должен пройти.

---

### 3. `test_threads` — потокобезопасность

**Зачем:** убедиться, что мьютекс вокруг `malloc`/`free`/`realloc` работает.

**Что делает:**

- 8 потоков;
- каждый делает ~500 `malloc`, потом `realloc`, потом `free` случайных размеров.

**Успех:** процесс не упал, потоки завершились. Падение / зависание = гонка или порча кучи.

---

### 4. `test_audit` — обязательный аудит (mandatory)

**Зачем:** ближайшая к subject проверка: геометрия зон, alignment, API, зоны, coalesce, дампы.

**Секции:**

| Секция | Смысл |
|--------|--------|
| Zone geometry | Размер TINY/SMALL кратен странице; в зоне ≥ 100 слотов |
| Alignment | Много размеров (1 … 65536) → указатель % 16 == 0 |
| malloc edge cases | `malloc(0)`, `free(NULL)`, мелкий alloc |
| realloc semantics | grow / shrink / `NULL` / size 0 + сохранность данных |
| LARGE | Большие alloc + free (через `munmap`) |
| Zone expansion | 200 TINY / 150 SMALL — нужна вторая зона |
| Coalesce | Освобождённый слот переиспользуется; большой блок после склейки |
| show_alloc_mem(_ex) | Визуальный вывод без краша |

В конце: `ALL CHECKS PASSED` или число failed.

---

### 5. `test_bonuses` — бонусы

**Зачем:** то, что сверх минимума subject.

| Секция | Смысл |
|--------|--------|
| thread-safe | 4 потока alloc/free без краша |
| defragmentation | После free соседей большой alloc возможен |
| FT_MALLOC_SCRIBBLE | После alloc память = `0xAA` |
| show_alloc_mem_ex + STACK | Расширенный дамп + история с адресом caller |
| overflow | `malloc(SIZE_MAX)` и близкие → `NULL`, без краша |

---

### 6. Debug verbose (в `run.sh`)

```sh
FT_MALLOC_VERBOSE=1 FT_MALLOC_SCRIBBLE=1 FT_MALLOC_STACK=1 ./tests/test_coalesce
```

**Зачем:** env-флаги включаются и не ломают обычный сценарий. Вывод глушится (`>/dev/null`), важен сам факт успешного прогона.

---

### 7. Preload `ls` / `ls -l`

**Зачем:** smoke на реальной программе. `ls` внутри вызывает системный `malloc`; preload подменяет его на твой.

**macOS:**

```sh
DYLD_LIBRARY_PATH=. \
DYLD_INSERT_LIBRARIES=./libft_malloc.so \
DYLD_FORCE_FLAT_NAMESPACE=1 \
ls
```

**Linux:**

```sh
LD_PRELOAD=./libft_malloc.so ls
```

**Успех:** команда отработала (в скрипте вывод в `/dev/null`, печатается только `✓`).  
**Провал:** segfault / hang — аллокатор ломает реальные вызовы.

Это не полный тест, а проверка «живёт ли на чужой программе».

---

## Запуск одной проверки вручную

После `make`:

```sh
cc -Wall -Wextra -Werror -Iincludes -o tests/test_basic tests/test_basic.c \
	./libft_malloc.so -pthread -Wl,-rpath,"$PWD"
./tests/test_basic
```

Аналогично для `test_coalesce`, `test_threads`, `test_audit`, `test_bonuses`.

С debug:

```sh
FT_MALLOC_VERBOSE=1 FT_MALLOC_SCRIBBLE=1 ./tests/test_basic
```

Без цветов:

```sh
FT_MALLOC_NOCOLOR=1 ./tests/test_audit
```

---

## Переменные окружения для отладки

| Переменная | Значение | Эффект |
|------------|----------|--------|
| `FT_MALLOC_SCRIBBLE` | `1` | Alloc → `0xAA`, free → `0x55` |
| `FT_MALLOC_VERBOSE` | `1` | Лог malloc / free / realloc |
| `FT_MALLOC_ABORT` | `1` | `abort()` на invalid / double free |
| `FT_MALLOC_STACK` | `1` | Писать caller в history |
| `FT_MALLOC_NOCOLOR` | `1` | Без ANSI-цветов |

Читаются один раз в `debug_init()` при первом вызове аллокатора.

---

## Как читать результат

| Ситуация | Что значит |
|----------|------------|
| `✓` / `OK` / `ALL CHECKS PASSED` | Проверка прошла |
| `✗` / `FAIL` | Конкретный assert не прошёл |
| `NOTE` в coalesce | Адрес переиспользования другой — не всегда ошибка |
| Segfault / abort | Порча кучи, invalid free, баг в split/coalesce/mutex |
| Preload `ls` упал | Подмена malloc ломает реальную libc-программу |

---

## Минимальный чеклист перед сдачей

1. `make re && make test` — всё зелёное.
2. `show_alloc_mem` печатает TINY/SMALL/LARGE и `Total`.
3. Preload `ls` работает на твоей ОС.
4. Зоны TINY/SMALL кратны странице и вмещают ≥ 100 аллокаций (это смотрит `test_audit`).
5. Thread-тест не падает.

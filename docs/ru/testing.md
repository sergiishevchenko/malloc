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
2. Компилируются тестовые программы из `tests/*.c`.
3. Запускаются три сьюта: mandatory, бонусы, edge cases. Каждая проверка живёт только в одном из них.
4. Дополнительно — preload обычной команды `ls` и correction-кейсы `test0`–`test6`.

Файлы без расширения (`tests/test_audit` и т.п.) — это **собранные бинарники**, не дубликаты исходников. Их удаляет `make fclean`.

---

## Проверки по одной

### 1. `test_audit` — обязательная часть (mandatory)

**Зачем:** только то, что требует базовая (mandatory) часть: геометрия зон, alignment, API, `show_alloc_mem`.

**Секции:**

| Секция | Смысл |
|--------|--------|
| Zone geometry | Размер TINY/SMALL кратен странице; в зоне ≥ 100 слотов |
| Alignment | Много размеров (1 … 65536) → указатель % 16 == 0 |
| malloc edge cases | `malloc(0)`, `free(NULL)`, мелкий alloc |
| realloc semantics | grow / shrink / `NULL` / size 0 + сохранность данных |
| LARGE | Большие alloc + free (через `munmap`) |
| Zone expansion | 200 TINY / 150 SMALL — нужна вторая зона |
| show_alloc_mem | Визуальный вывод без краша |

В конце: `ALL CHECKS PASSED` или число failed.

---

### 2. `test_bonuses` — бонусная часть

**Зачем:** только бонусная часть.

| Секция | Смысл |
|--------|--------|
| thread-safe | 8 потоков × 500 malloc/realloc/free без краша |
| defragmentation | Освобождённый слот переиспользуется; склеенные соседи обслуживают больший alloc на том же месте |
| FT_MALLOC_SCRIBBLE | Alloc → `0xAA`, free → `0x55` по всему блоку |
| show_alloc_mem_ex + STACK | Расширенный дамп + история с адресом caller |
| FT_MALLOC_VERBOSE | Лог malloc / realloc / free |

---

### 3. `test_coverage` — edge cases

**Зачем:** то, что не покрыто ни mandatory, ни бонусами: внутренние функции (`align_size`, `zone_type_for_size`, `find_block`, `zone_is_empty`), invalid / double free (в т.ч. `FT_MALLOC_ABORT=1` → `SIGABRT`), пути `realloc` (in-place merge, перенос), возврат зон ОС, overflow `malloc(SIZE_MAX)`.

---

### 4. Preload `ls` / `ls -l`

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
cc -Wall -Wextra -Werror -Iincludes -o tests/test_audit tests/test_audit.c \
	./libft_malloc.so -pthread -Wl,-rpath,"$PWD"
./tests/test_audit
```

Аналогично для `test_bonuses`, `test_coverage`.

С debug:

```sh
FT_MALLOC_VERBOSE=1 FT_MALLOC_SCRIBBLE=1 ./tests/test2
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
| Segfault / abort | Порча кучи, invalid free, баг в split/coalesce/mutex |
| Preload `ls` упал | Подмена malloc ломает реальную libc-программу |

---

## Минимальный чеклист перед сдачей

1. `make re && make test` — всё зелёное.
2. `show_alloc_mem` печатает TINY/SMALL/LARGE и `Total`.
3. Preload `ls` работает на твоей ОС.
4. Зоны TINY/SMALL кратны странице и вмещают ≥ 100 аллокаций (это смотрит `test_audit`).
5. Thread-тест не падает.

---

## Дополнительный чеклист (test0–test6)

Ниже — расширенная проверка проекта. Файлы `test0.c` … `test6.c` и скрипты `run_linux.sh` / `run_mac.sh` — классический набор тестов для проверки проекта.

В этом репозитории копии `tests/test0.c` … `tests/test6.c` взяты из публичных зеркал тех же correction-кейсов:

- https://github.com/0x050f/malloc (`tests/`)
- https://github.com/gbersac/malloc-42 (`test/`)

Цель проекта: *реализовать механизм динамического выделения памяти*. Если preliminary не пройден — дальше идти нет смысла.

### 1. Preliminary (обязательно)

| Проверка | Что сделать |
|----------|-------------|
| Репозиторий не пустой | Есть исходники проекта |
| Author file | Валидный `author` / `auteur` |
| Makefile | Есть правила: минимум `all`, `clean`, `fclean`, `re` (у нас ещё `test`) |
| Чистый код | Код должен быть чистым и читаемым даже без строгой проверки норминеттой |
| Нет читерства | Только разрешённые функции (`mmap`, `munmap`, `getpagesize`/`sysconf`, `write`, pthread…). Нельзя звать libc `malloc` |
| Глобалы | Разрешены **2**: управление аллокациями + thread-safe (у нас `g_heap` и `g_malloc_mutex`) |

Если пункт не выполнен — остальные проверки можно не продолжать.

### 2. Сборка библиотеки и `HOSTTYPE`

```sh
export HOSTTYPE=Testing
make re
ln -sf libft_malloc_Testing.so libft_malloc.so
ls -l libft_malloc.so
# ожидается: libft_malloc.so -> libft_malloc_Testing.so
```

**Ожидание:** имя `.so` = `libft_malloc_$HOSTTYPE.so`, symlink `libft_malloc.so` указывает на него.  
Иначе сборка считается неверной.

### 3. Экспорт символов (`nm`)

```sh
nm libft_malloc.so
```

Должны быть **T** (exported text):

- `malloc` / `_malloc`
- `free` / `_free`
- `realloc` / `_realloc`
- `show_alloc_mem` / `_show_alloc_mem`

И **U** (undefined, извне), например: `mmap`, `munmap`, `getpagesize` / `sysconf`, `write`, pthread…  
Если обязательные функции не экспортированы — библиотека не готова.

### 4. Скрипт `run.sh` для preload

Сделай исполняемый `run.sh`, который подменяет аллокатор для любой команды:

**macOS:**

```sh
#!/bin/sh
export DYLD_LIBRARY_PATH=.
export DYLD_INSERT_LIBRARIES="libft_malloc.so"
export DYLD_FORCE_FLAT_NAMESPACE=1
$@
```

**Linux:**

```sh
#!/bin/sh
export LD_LIBRARY_PATH=.
export LD_PRELOAD=libft_malloc.so
$@
```

```sh
chmod +x run.sh
```

Дальше все тесты: `./run.sh …`.

> На Linux для `/usr/bin/time -v` нужен пакет `time` (`sudo apt install time`), не builtin shell.

### 5. Malloc — baseline и расход страниц

**test0.c** — программа **без** `malloc` (база для сравнения).  
**test1.c** — 1024× `malloc(1024)` + запись в каждый блок (чтобы MMU реально выделил страницы).

```sh
gcc -o test0 test0.c
gcc -o test1 test1.c

# без нашей библиотеки (база)
/usr/bin/time -l ./test0    # macOS
/usr/bin/time -v ./test0    # Linux

/usr/bin/time -l ./test1
/usr/bin/time -v ./test1

# с нашей библиотекой
./run.sh /usr/bin/time -l ./test0
./run.sh /usr/bin/time -l ./test1
```

Смотри разницу с test0:

- **Maximum resident set size** — должно быть чуть больше ~1 Mb; или
- **Minor page faults / page reclaims** × `getpagesize()`.

Оценка по числу страниц (разница test1 − test0 с preload):

| Страницы | Оценка | Смысл |
|----------|--------|--------|
| &lt; 255 | 0 | Памяти недостаточно |
| ≥ 1023 | 1 | Работает, но ~1 страница на каждый alloc |
| 513–1022 | 2 | Слишком большой overhead |
| 313–512 | 3 | Очень большой overhead |
| 273–312 | 4 | Большой overhead |
| 255–272 | 5 | Нормальный overhead |

Можно обосновать другой способ подсчёта (свой debug).

### 6. Pre-allocated zones

В коде проверить:

1. TINY/SMALL зона вмещает **≥ 100** аллокаций максимального размера этого типа.
2. Размер зоны — **кратен** `getpagesize()`.

У нас это `zone_size_for` + `MIN_ALLOCATIONS` / `test_audit` (Zone geometry).  
Если нет — **NO**.

### 7. Free (test2.c)

test2 = test1 + `free` каждого блока.

```sh
gcc -o test2 test2.c
./run.sh /usr/bin/time -l ./test2
```

Сравни page reclaims с test0 и test1:

- столько же / больше, чем у test1 → **free не работает**;
- меньше, чем test1 → free работает.

**Качество free:** у test2 не больше чем **test0 + 3** page reclaims?

### 8. Realloc (test3.c / test4.c)

```sh
gcc -o test3 test3.c
./run.sh ./test3
# ожидается вывод вроде: Bonjour Bonjour

gcc -o test4 test4.c   # небольшая модификация test3
./run.sh ./test4
```

Оба должны работать как ожидается (данные сохраняются / стандартное поведение).

### 9. Ошибки (test5.c)

```sh
gcc -o test5 test5.c
./run.sh ./test5
# ожидается "Bonjour"
```

При ошибке `realloc` должен вернуть `NULL`, программа не должна segfault.  
Segfault / странное поведение — провал проверки.

### 10. `show_alloc_mem` (test6.c)

```sh
gcc -o test6 test6.c -L. -lft_malloc
./run.sh ./test6
```

Вывод должен соответствовать формату: зоны **TINY / SMALL / LARGE**, адреса, размеры, `Total`.

### 11. Бонусы (только если всё выше ОК)

**Competitive access (mutex / pthread)** — оценка 0–5. Считаются случаи:

| Случай | У нас |
|--------|--------|
| Mutex вокруг `malloc` | да (`malloc.c`) |
| Mutex вокруг `free` | да (`free.c`) |
| Mutex вокруг `realloc` | да (`realloc.c`) |
| Mutex вокруг `show_alloc_mem` | да (`show_alloc_mem.c`) |

**Доп. бонусы** (должны быть 100% рабочими):

| Пример | У нас |
|--------|--------|
| Defragmentation (coalesce при free) | `coalesce_block` |
| Debug env-переменные | `FT_MALLOC_*` |
| Hex dump зон | `show_alloc_mem_ex` + `hexdump_mem` |
| История аллокаций | `debug` history / stack |

---

## Реальные команды для ручной проверки

Команды ниже позволяют проверить библиотеку вживую, без тестовых бинарников.

### 1. Проверить сборку и экспортируемые символы

```sh
make
ls -la libft_malloc*.so
nm -gU libft_malloc.so | grep -E " (malloc|free|realloc|show_alloc_mem)"
```

На Linux вместо `nm -gU` используй `nm -D --defined-only libft_malloc.so`.

Убедиться, что нет лишних зависимостей:

```sh
# macOS
otool -L libft_malloc.so

# Linux
ldd libft_malloc.so
```

### 2. Запустить реальные системные утилиты с нашим `malloc`

**macOS:**

```sh
DYLD_LIBRARY_PATH=. DYLD_INSERT_LIBRARIES=./libft_malloc.so DYLD_FORCE_FLAT_NAMESPACE=1 ls -la
DYLD_LIBRARY_PATH=. DYLD_INSERT_LIBRARIES=./libft_malloc.so DYLD_FORCE_FLAT_NAMESPACE=1 cat Makefile > /dev/null
DYLD_LIBRARY_PATH=. DYLD_INSERT_LIBRARIES=./libft_malloc.so DYLD_FORCE_FLAT_NAMESPACE=1 grep -n "malloc" src/*.c
```

**Linux:**

```sh
LD_PRELOAD=./libft_malloc.so ls -la
LD_PRELOAD=./libft_malloc.so cat Makefile > /dev/null
LD_PRELOAD=./libft_malloc.so grep -n "malloc" src/*.c
```

Чтобы убедиться, что утилита действительно вызывает **наш** `malloc`, добавь `FT_MALLOC_VERBOSE=1`:

```sh
# macOS
FT_MALLOC_VERBOSE=1 DYLD_LIBRARY_PATH=. DYLD_INSERT_LIBRARIES=./libft_malloc.so DYLD_FORCE_FLAT_NAMESPACE=1 ls 2>&1 | head -20

# Linux
FT_MALLOC_VERBOSE=1 LD_PRELOAD=./libft_malloc.so ls 2>&1 | head -20
```

В выводе появятся строки вида `● malloc(...) = 0x...` и `● free(0x...)`.

### 3. Быстро проверить на своей мини-программе

```sh
cat << 'EOF' > /tmp/demo.c
#include <stdio.h>
#include <string.h>
#include "ft_malloc.h"

int	main(void)
{
	char	*s = malloc(16);

	strcpy(s, "hello malloc");
	s = realloc(s, 64);
	strcat(s, "!");
	show_alloc_mem_ex();
	free(s);
	return (0);
}
EOF
cc -Iincludes /tmp/demo.c ./libft_malloc.so -o /tmp/demo
FT_MALLOC_STACK=1 /tmp/demo
```

### 4. Проверить свою программу на утечки памяти

Добавь `atexit(show_alloc_mem);` в начало `main`:

```sh
cat << 'EOF' > /tmp/leak_check.c
#include <stdlib.h>
#include "ft_malloc.h"

int	main(void)
{
	char	*a = malloc(32);
	char	*b = malloc(200);

	atexit(show_alloc_mem);
	free(a);
	(void)b;
	return (0);
}
EOF
cc -Iincludes /tmp/leak_check.c ./libft_malloc.so -o /tmp/leak_check
FT_MALLOC_VERBOSE=1 /tmp/leak_check
```

- `Total : 0 bytes` — утечек нет.
- Если в `Total` больше нуля — показанные блоки не были освобождены (по адресу из `FT_MALLOC_VERBOSE=1` легко найти соответствующий `malloc`).

### 5. Проверить отладочные режимы (`SCRIBBLE`, `ABORT`)

```sh
# Затирание памяти: 0xAA при malloc, 0x55 при free
FT_MALLOC_SCRIBBLE=1 /tmp/demo

# Падение через abort() на двойном free
cat << 'EOF' > /tmp/dfree.c
#include "ft_malloc.h"

int	main(void)
{
	void	*p = malloc(32);
	void	*q = malloc(32);

	free(p);
	free(p);
	free(q);
	return (0);
}
EOF
cc -Iincludes /tmp/dfree.c ./libft_malloc.so -o /tmp/dfree
FT_MALLOC_ABORT=1 /tmp/dfree
```

Ожидается сообщение `ft_malloc: double free` и завершение по `SIGABRT`.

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
4. Дополнительно — проверка preload и evaluation-кейсы `test0`–`test5`.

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
3. Preload `ls` работает.
4. Зоны TINY/SMALL кратны странице и вмещают ≥ 100 аллокаций (это смотрит `test_audit`).
5. Thread-тест не падает.

---

## Чеклист evaluation scale (test0–test5)

Официальные проверки из evaluation sheet разобраны в [`evaluation.md`](evaluation.md). Файлы `tests/test0.c` … `tests/test5.c` — вложения этой шкалы. Скрипт подмены аллокатора: `run_linux.sh` в корне репозитория.

---


## Реальные команды для ручной проверки

Команды ниже позволяют проверить библиотеку вживую, без тестовых бинарников.

### 1. Проверить сборку и экспортируемые символы

```sh
make
ls -la libft_malloc*.so
nm -g libft_malloc.so | grep -E " (malloc|free|realloc|show_alloc_mem)$"
```

Убедиться, что нет лишних зависимостей:

```sh
ldd libft_malloc.so
```

### 2. Запустить реальные системные утилиты с нашим `malloc`

```sh
LD_PRELOAD=./libft_malloc.so ls -la
LD_PRELOAD=./libft_malloc.so cat Makefile > /dev/null
LD_PRELOAD=./libft_malloc.so grep -n "malloc" src/*.c
```

Чтобы убедиться, что утилита действительно вызывает **наш** `malloc`, добавь `FT_MALLOC_VERBOSE=1`:

```sh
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

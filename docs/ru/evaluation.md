# Evaluation scale: malloc

Разбор официальной шкалы проверки проекта. Цель шкалы совпадает с целью subject:

> This project is about implementing a dynamic memory allocation mechanism.

Файлы `tests/test0.c` … `tests/test5.c` — вложения этой шкалы. Их не нужно переписывать: проверка запускает именно их.

Скрипт подмены аллокатора лежит в корне репозитория: `run_linux.sh` (`LD_PRELOAD=libft_malloc.so`).

Автоматический прогон: `make test`.

---

## 1. Preliminaries

Если любой пункт ниже не выполнен, защита останавливается.

| Проверка | Что смотрят | У нас |
|----------|-------------|--------|
| Репозиторий не пустой | Есть исходники | `src/`, `includes/`, `Makefile` |
| Makefile | Есть нужные правила | `all`, `clean`, `fclean`, `re` |
| Нет читерства | Только разрешённые функции | память берётся через `mmap` / `munmap`, без libc `malloc` |
| Глобалы | Разрешены две глобальные переменные | `g_heap` и `g_malloc_mutex` |

Две глобальные переменные: одна хранит зоны и блоки, вторая обеспечивает thread-safety.

---

## 2. Library compilation

Шкала меняет `HOSTTYPE` и проверяет имя библиотеки:

```sh
export HOSTTYPE=Testing
make re
ln -sf libft_malloc_Testing.so libft_malloc.so
ls -l libft_malloc.so
```

Ожидание:

```
libft_malloc.so -> libft_malloc_Testing.so
```

Makefile должен:

1. Взять `HOSTTYPE` из окружения.
2. Если переменная пустая, подставить `` `uname -m`_`uname -s` ``.
3. Собрать `libft_malloc_$HOSTTYPE.so`.
4. Сделать символическую ссылку `libft_malloc.so`.

Если имя или ссылка неверные, защита останавливается.

---

## 3. Functions export

```sh
nm -g libft_malloc.so
```

Библиотека обязана экспортировать (`T`):

- `malloc`
- `free`
- `realloc`
- `show_alloc_mem`

Снаружи она может использовать (`U`) `mmap`, `munmap`, `sysconf`, `write` и функции pthread.

Если обязательные символы не экспортированы, защита останавливается.

На Linux подмена системного аллокатора делается через `LD_PRELOAD=libft_malloc.so`.

---

## 4. Feature testing

Дальше шкала запускает тестовые программы. Скрипт `run_linux.sh` только выставляет переменные окружения, чтобы процесс взял наш аллокатор вместо системного.

Для `/usr/bin/time -v` нужен пакет `time`, а не встроенная команда shell:

```sh
sudo apt install time
```

### 4.1. Malloc test

Сначала запускают программу **без** `malloc`, чтобы получить базу.

`test0.c`: пустой цикл на 1024 итерации, без выделения памяти.

```sh
gcc -o test0 test0.c
/usr/bin/time -v ./test0
```

Затем `test1.c`: 1024 раза `malloc(1024)` и запись в каждый блок. Запись нужна, чтобы MMU действительно выдал физические страницы. Одного `mmap` без записи в страницу недостаточно: счётчик minor faults почти не изменится.

```sh
gcc -o test1 test1.c
/usr/bin/time -v ./test1
```

`test1` просит 1024 × 1024 байт, то есть около 1 MiB полезной памяти. Это видно так:

- разница `maximum resident set size` между `test1` и `test0` чуть больше 1 MiB;
- или разница Major / Minor page faults, умноженная на размер страницы.

После этого те же программы запускают уже с нашей библиотекой:

```sh
chmod 777 run_linux.sh
./run_linux.sh /usr/bin/time -v ./test0
./run_linux.sh /usr/bin/time -v ./test1
```

Считают, на сколько страниц наш `malloc` израсходовал больше, чем системный, и ставят оценку:

| Лишние страницы относительно системного malloc | Оценка | Смысл |
|-----------------------------------------------|--------|--------|
| меньше, чем у системного malloc | 0 | памяти недостаточно |
| 181 и больше | 1 | overhead слишком большой |
| 91–180 | 2 | overhead большой |
| 51–90 | 3 | overhead очень большой |
| 21–50 | 4 | overhead большой |
| 0–20 | 5 | overhead нормальный |

Оценка от 0 (провал) до 5 (отлично).

### 4.2. Pre-allocated zones

Проверяют исходный код, без отдельной программы.

1. Зоны для маленьких и средних выделений должны вмещать минимум **100** аллокаций максимального размера своего типа.
2. Размер зоны должен быть кратен `sysconf(_SC_PAGESIZE)`.

Если хотя бы одно условие не выполнено, ставят NO.

У нас это `zone_size_for()` и `MIN_ALLOCATIONS`. `test_audit` печатает размер страницы, размер TINY/SMALL зоны и вместимость.

### 4.3. Tests of free

`test2.c` — тот же `test1`, но каждый блок сразу освобождается.

```sh
gcc -o test2 test2.c
./run_linux.sh /usr/bin/time -v ./test2
```

Смысл сравнения:

- `test1` выделяет и не освобождает, поэтому аллокатор вынужден просить у ОС новые страницы;
- `test2` выделяет и сразу освобождает, поэтому должен переиспользовать уже взятую память.

Если у `test2` столько же или больше page faults, чем у `test1`, `free` не работает.

### 4.4. Quality of the free function

Сравнивают `test2` с базой `test0`.

Если `free` переиспользует память, расход страниц у `test2` должен быть близок к программе без `malloc`. По шкале `test2` не должен превышать `test0` больше чем на **10** page faults.

### 4.5. Realloc test

`test3.c` проверяет большой `realloc`:

1. `malloc(16 MiB)`, запись `"Hello world!\n"`, печать.
2. Ещё один `malloc(16 MiB)`, чтобы старый блок нельзя было просто расширить «в никуда» без проверки.
3. `realloc` первого указателя до `128 MiB`.
4. Запись в дальний байт и повторная печать.

```sh
gcc -o test3 test3.c -L. -lft_malloc
./run_linux.sh ./test3
```

Ожидаемый вывод:

```
Hello world!
Hello world!
```

Если данные после `realloc` сохранились и программа не упала, тест пройден.

### 4.6. Show_alloc_mem test

`test4.c` выделяет блоки разных размеров: от 1 байта до 128 MiB, затем вызывает `show_alloc_mem()`.

```sh
gcc -o test4 test4.c -L. -lft_malloc
./run_linux.sh ./test4
```

`test4.c` подключает `includes/malloc.h`, поэтому этот заголовок есть в репозитории.

Вывод должен соответствовать subject:

```
TINY : 0xA0000
0xA0020 - 0xA004A : 42 bytes
SMALL : 0xAD000
0xAD020 - 0xADEAD : 3725 bytes
LARGE : 0xB0000
0xB0020 - 0xBBEEF : 48847 bytes
Total : 52698 bytes
```

Проверяют три вещи:

- зоны подписаны `TINY` / `SMALL` / `LARGE`;
- блоки идут по возрастанию адресов;
- в конце есть `Total` с суммой занятых байт.

Мелкие запросы попадают в TINY, средние в SMALL, всё что больше 1024 байт — в LARGE. Именно это должно быть видно на наборе размеров из `test4`.

### 4.7. Alignment test

`test5.c` выделяет размеры от 1 до 100, проверяет выравнивание указателя и сразу освобождает блок.

Выравнивание в тесте: `2 * sizeof(size_t)`. На 64-битной машине это 16 байт.

```sh
gcc -o test5 test5.c -L. -lft_malloc
./run_linux.sh ./test5
```

Успех: программа завершается молча. Сообщения `Failed to allocate memory` или `malloc returned a non aligned boundary` означают провал.

---

## 5. Bonus

Бонусы смотрят только если mandatory часть идеальна.

### 5.1. Competitive access

Проверяют, что потоки не входят одновременно в критические функции. Считаются четыре случая:

| Случай | У нас |
|--------|--------|
| mutex вокруг `malloc` | да, `src/malloc.c` |
| mutex вокруг `free` | да, `src/free.c` |
| mutex вокруг `realloc` | да, `src/realloc.c` |
| mutex вокруг `show_alloc_mem` | да, `src/show_alloc_mem.c` |

Оценка от 0 до 5.

### 5.2. Additional bonuses

Дополнительные бонусы должны быть полностью рабочими и полезными. Примеры из шкалы и что есть у нас:

| Пример | У нас |
|--------|--------|
| дефрагментация при `free` | `coalesce_block` склеивает соседние свободные блоки |
| debug environment variables | `FT_MALLOC_SCRIBBLE`, `FT_MALLOC_VERBOSE`, `FT_MALLOC_ABORT`, `FT_MALLOC_STACK` |
| hex dump зон | `show_alloc_mem_ex` |
| история аллокаций | история в `show_alloc_mem_ex` при `FT_MALLOC_STACK=1` |

Оценка от 0 до 5.

---

## 6. Как прогнать шкалу у себя

```sh
make re
chmod +x run_linux.sh

# mandatory export / HOSTTYPE
export HOSTTYPE=Testing
make re
ls -l libft_malloc.so
nm -g libft_malloc.so

# evaluation tests
gcc -o test0 tests/test0.c
gcc -o test1 tests/test1.c
gcc -o test2 tests/test2.c
gcc -o test3 tests/test3.c -L. -lft_malloc
gcc -o test4 tests/test4.c -L. -lft_malloc
gcc -o test5 tests/test5.c -L. -lft_malloc

./run_linux.sh ./test1
./run_linux.sh ./test3
./run_linux.sh ./test4
./run_linux.sh ./test5
```

Либо одной командой:

```sh
make test
```

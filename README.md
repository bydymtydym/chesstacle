# Chesstacle — шахматная программа с собственным движком

Собственный шахматный движок на C++20 (UCI) и терминальный интерфейс на Python
с псевдографикой и Sixel-доской. Алгоритмы поиска, оценки и разбора позиции
написаны с нуля; из внешнего взяты только вспомогательные вещи: формат
Polyglot-книги, сама книга, шахматные правила в Python-обвязке (библиотека
`python-chess` используется как арбитр в тестах и интерфейсе) и Stockfish —
исключительно как спарринг-партнёр и источник эталонных оценок для проверок.

## Что умеет

- Полные правила: рокировка, взятие на проходе, превращение, ничьи
  (50/75 ходов, троекратное/пятикратное повторение, недостаточный материал),
  мат, пат.
- Perft: все 6 стандартных позиций до 193 690 690 узлов совпадают с эталоном.
- Поиск: alpha-beta PVS с транспозиционной таблицей, нулевым ходом, LMR,
  aspiration window, quiescence-search, SEE-сортировкой, killer/history/
  countermove эвристиками, внутренним итеративным углублением (IID),
  контролем времени. Многопоточный Lazy SMP (`setoption name Threads`).
- Оценка: материал + PST, мобильность, пешечная структура (сдвоенные,
  изолированные, проходные), открытые линии для ладей, укрытие короля,
  пара слонов, tapered eval (mg/eg).
- Дебютная книга: Polyglot `book/gm2001.bin` (30 416 записей), ключи
  проверены против эталонной реализации.
- Интерфейс: доска в терминале (Unicode/ANSI) и Sixel-битмап, панель с
  оценкой, глубиной, PV и списком ходов, игра мышью/клавиатурой,
  режимы человек-движок, движок-движок, движок-Stockfish.
- Lichess-бот: приём вызовов и игра по Bot API (см. `docs/lichess.md`).

## Быстрый старт

```bash
./run.sh                     # интерфейс: доска + панель, человек против движка
./run.sh --demo eve          # демо: движок играет сам с собой
./run.sh --demo sf --sf-elo 2000   # против Stockfish с ограничением силы
./run.sh --no-sixel          # только псевдографика, без Sixel
./run.sh --demo pve --threads 4   # человек против движка на 4 потоках
```

`run.sh` сам создаёт `.venv`, ставит зависимости из `requirements.txt` и
собирает движок, если его ещё нет. Эквивалент вручную:

```bash
make -j8
.venv/bin/python ui/app.py
```

**Важно про интерпретаторы.** На этой машине `python` — это Python 2.7, он
не поймёт код; системный `python3` не видит пакеты из `.venv`. Оба входа
обрабатываются: скрипты с shebang `#!/usr/bin/env python3` при запуске
автоматически переезжают в `.venv/bin/python`, если `python-chess` не найден.
То есть `python3 ui/app.py` и `./ui/app.py` тоже работают, а `python ui/app.py`
(2.7) — нет, используйте `python3`.

Управление: стрелки — курсор, Enter/пробел — выбрать и сходить, `n` — новая
партия, `u` — отмена хода, `d` — сменить режим, `f` — перевернуть доску,
`t` — включить/выключить Sixel, `a`/`z` — глубина, `q` — выход.

Движок отдельно (UCI):

```bash
./build/chesstacle bench
printf 'setoption name Threads value 4\nposition startpos\ngo movetime 2000\nquit\n' | ./build/chesstacle
printf 'position startpos\ngo depth 10\nquit\n' | ./build/chesstacle
```

## Проверки

```bash
make test                                   # весь гейт одной командой
make build/perft && ./build/perft           # правила игры
make build/see_test && ./build/see_test     # static exchange evaluation
.venv/bin/python tools/tactics_test.py build/chesstacle 10   # тактика (или python3 ...)
.venv/bin/python tests/endgame_test.py      # маты KQK/KRK/KPK
.venv/bin/python tests/lichess_mock_test.py  # протокол Lichess (офлайн-мок)
```

## Структура

```
src/        движок на C++ (bitboard, board, movegen, eval, see, search, book, uci)
ui/         терминальный интерфейс и UCI-клиент (Python)
tools/      матч-раннер, тесты тактики, тюнер весов, Lichess-бот
tests/      perft, SEE, эндшпили, мок Lichess
book/       Polyglot-книга дебютов
docs/       журнал экспериментов, инструкция по Lichess
games/      PGN сыгранных партий (Lichess)
```

## Измеренная сила

См. `docs/results.md` — там же методика и оговорки.

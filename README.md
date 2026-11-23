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
  контролем времени.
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
make -j8                     # движок -> build/chesstacle
./build/chesstacle bench     # проверить, что всё живо

# интерфейс (в своём терминале)
.venv/bin/python ui/app.py --demo pve --depth 9

# демо: движок играет сам с собой
./demo.sh

# матч против Stockfish с ограничением силы
.venv/bin/python tools/match.py --games 20 --movetime 100 \
    --opponent-option UCI_LimitStrength=true --opponent-option UCI_Elo=2000
```

## Проверки

```bash
make build/perft && ./build/perft           # правила игры
make build/see_test && ./build/see_test     # static exchange evaluation
.venv/bin/python tools/tactics_test.py build/chesstacle 10   # тактика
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

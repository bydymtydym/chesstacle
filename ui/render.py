#!/usr/bin/env python3
"""Board rendering: Unicode/ANSI text board and Sixel bitmap output."""
from __future__ import annotations

import base64
import io
import os
import shutil
import struct
import sys


def _ensure_project_python() -> None:
    """Re-exec under .venv when this interpreter lacks the project dependencies."""
    import os as _os
    import sys as _sys
    root = _os.path.dirname(_os.path.dirname(_os.path.abspath(__file__)))
    venv_py = _os.path.join(root, ".venv", "bin", "python")
    in_venv = _os.path.realpath(_sys.prefix) == _os.path.realpath(_os.path.join(root, ".venv"))
    if _os.path.exists(venv_py) and not in_venv:
        _os.execv(venv_py, [venv_py, _os.path.abspath(__file__), *_sys.argv[1:]])
    _sys.exit(
        "python-chess is not installed for this interpreter.\n"
        "Run ./run.sh instead, or create the environment:\n"
        "  python3 -m venv .venv && .venv/bin/pip install -r requirements.txt"
    )

try:
    import chess
except ModuleNotFoundError:
    _ensure_project_python()



# ---------------------------------------------------------------- palette

LIGHT = (240, 217, 181)
DARK = (181, 136, 99)
WHITE_PIECE = (250, 250, 250)
BLACK_PIECE = (30, 30, 30)
WHITE_OUTLINE = (40, 40, 40)
BLACK_OUTLINE = (215, 215, 215)
SEL_BG = (130, 170, 90)
LAST_BG = (205, 190, 120)
CHECK_BG = (200, 80, 80)
COORD = (120, 120, 120)
CURSOR_RGB = (60, 150, 220)

UNICODE_GLYPHS = {
    (chess.WHITE, chess.KING): "\u2654",
    (chess.WHITE, chess.QUEEN): "\u2655",
    (chess.WHITE, chess.ROOK): "\u2656",
    (chess.WHITE, chess.BISHOP): "\u2657",
    (chess.WHITE, chess.KNIGHT): "\u2658",
    (chess.WHITE, chess.PAWN): "\u2659",
    (chess.BLACK, chess.KING): "\u265A",
    (chess.BLACK, chess.QUEEN): "\u265B",
    (chess.BLACK, chess.ROOK): "\u265C",
    (chess.BLACK, chess.BISHOP): "\u265D",
    (chess.BLACK, chess.KNIGHT): "\u265E",
    (chess.BLACK, chess.PAWN): "\u265F",
}

SOLID_GLYPHS = {
    chess.KING: "\u265A", chess.QUEEN: "\u265B", chess.ROOK: "\u265C",
    chess.BISHOP: "\u265D", chess.KNIGHT: "\u265E", chess.PAWN: "\u265F",
}

ASCII_GLYPHS = {
    (chess.WHITE, chess.KING): "K", (chess.WHITE, chess.QUEEN): "Q",
    (chess.WHITE, chess.ROOK): "R", (chess.WHITE, chess.BISHOP): "B",
    (chess.WHITE, chess.KNIGHT): "N", (chess.WHITE, chess.PAWN): "P",
    (chess.BLACK, chess.KING): "k", (chess.BLACK, chess.QUEEN): "q",
    (chess.BLACK, chess.ROOK): "r", (chess.BLACK, chess.BISHOP): "b",
    (chess.BLACK, chess.KNIGHT): "n", (chess.BLACK, chess.PAWN): "p",
}


def fg(rgb: tuple[int, int, int]) -> str:
    return f"\x1b[38;2;{rgb[0]};{rgb[1]};{rgb[2]}m"


def bg(rgb: tuple[int, int, int]) -> str:
    return f"\x1b[48;2;{rgb[0]};{rgb[1]};{rgb[2]}m"


RESET = "\x1b[0m"


def square_color(sq: int) -> tuple[int, int, int]:
    return LIGHT if (chess.square_file(sq) + chess.square_rank(sq)) % 2 else DARK


def render_text_board(
    board: chess.Board,
    cursor: int | None = None,
    selected: int | None = None,
    last_move: chess.Move | None = None,
    flipped: bool = False,
    ascii_only: bool = False,
    show_coords: bool = True,
) -> list[str]:
    """Return the board as a list of ANSI-coloured lines, one per rank."""
    glyphs = ASCII_GLYPHS if ascii_only else UNICODE_GLYPHS
    files = list(range(8))
    ranks = list(range(7, -1, -1))
    if flipped:
        files.reverse()
        ranks.reverse()

    targets: set[int] = set()
    if selected is not None:
        targets = {m.to_square for m in board.legal_moves if m.from_square == selected}

    check_sq = board.king(board.turn) if board.is_check() else None
    border = "\x1b[38;2;110;110;110m"

    lines: list[str] = []
    top = border + "  \u250c" + "\u2500" * 25 + "\u2510" + RESET
    lines.append(top)
    for r in ranks:
        row = border + f"{r + 1} \u2502" + RESET
        for f in files:
            sq = chess.square(f, r)
            col = square_color(sq)
            if sq == check_sq:
                col = CHECK_BG
            elif sq == selected:
                col = SEL_BG
            elif sq == cursor:
                col = tuple(min(255, c + 35) for c in col)
            elif last_move and sq in (last_move.from_square, last_move.to_square):
                col = LAST_BG
            piece = board.piece_at(sq)
            row += bg(col)
            if piece is None:
                if sq in targets:
                    row += fg((90, 90, 90)) + " \u00b7 " + RESET
                else:
                    row += "   " + RESET
            else:
                glyph = glyphs[(piece.color, piece.piece_type)]
                pc = WHITE_PIECE if piece.color == chess.WHITE else BLACK_PIECE
                row += fg(pc) + f" {glyph} " + RESET
            row += bg(col) if False else ""
        row += border + "\u2502" + RESET
        lines.append(row)
    lines.append(border + "  \u2514" + "\u2500" * 25 + "\u2518" + RESET)
    if show_coords:
        pad = "    "
        letters = "".join(f" {chr(ord('a') + f)} " for f in files)
        lines.append(pad + border + letters + RESET)
    return lines


def render_coord_line(flipped: bool = False, width: int = 24) -> str:
    files = list(range(8))
    if flipped:
        files.reverse()
    return " " + "".join(f" {chr(ord('a') + f)} " for f in files) + " "


def render_pieces_only(board: chess.Board, flipped: bool = False) -> list[str]:
    """Compact two-column piece listing for narrow terminals."""
    out = []
    for color in (chess.WHITE, chess.BLACK):
        pieces = []
        for pt, name in (
            (chess.KING, "K"), (chess.QUEEN, "Q"), (chess.ROOK, "R"),
            (chess.BISHOP, "B"), (chess.KNIGHT, "N"), (chess.PAWN, "P"),
        ):
            for sq in board.pieces(pt, color):
                pieces.append(f"{name}{chess.square_name(sq)}")
        out.append(("White " if color == chess.WHITE else "Black ") + (" ".join(pieces) or "-"))
    return out


# ---------------------------------------------------------------- sixel

def _terminal_cell_pixels() -> tuple[int, int]:
    """Best-effort cell size in pixels via TIOCGWINSZ."""
    try:
        import fcntl
        import termios
        data = fcntl.ioctl(sys.stdout.fileno(), termios.TIOCGWINSZ, b"\0" * 8)
        rows, cols, xpix, ypix = struct.unpack("HHHH", data)
        if xpix and ypix and cols and rows:
            return max(1, xpix // cols), max(1, ypix // rows)
    except Exception:
        pass
    return 8, 17


def render_board_image(board: chess.Board, size: int, last_move: chess.Move | None = None,
                       flipped: bool = False, selected: int | None = None,
                       cursor: int | None = None) -> "object":
    from PIL import Image, ImageDraw, ImageFont

    img = Image.new("RGB", (size, size), DARK)
    draw = ImageDraw.Draw(img)
    cell = size // 8
    font = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", int(cell * 0.78))

    files = list(range(8))
    ranks = list(range(7, -1, -1))
    if flipped:
        files.reverse()
        ranks.reverse()

    for r in ranks:
        for f in files:
            sq = chess.square(f, r)
            col = square_color(sq)
            if sq == selected:
                col = SEL_BG
            elif last_move and sq in (last_move.from_square, last_move.to_square):
                col = LAST_BG
            x = files.index(f) * cell
            y = ranks.index(r) * cell
            draw.rectangle([x, y, x + cell - 1, y + cell - 1], fill=col)
            if sq == cursor:
                # The keyboard cursor must be visible in the bitmap board too,
                # otherwise arrow keys look dead: nothing on screen changes.
                w = max(2, cell // 14)
                draw.rectangle([x, y, x + cell - 1, y + cell - 1],
                               outline=CURSOR_RGB, width=w)

    for r in ranks:
        for f in files:
            sq = chess.square(f, r)
            piece = board.piece_at(sq)
            if not piece:
                continue
            glyph = SOLID_GLYPHS[piece.piece_type]
            x = files.index(f) * cell + cell // 2
            y = ranks.index(r) * cell + cell // 2 + int(cell * 0.03)
            outline = WHITE_OUTLINE if piece.color == chess.WHITE else BLACK_OUTLINE
            rad = max(1, int(cell * 0.045))
            for dx in range(-rad, rad + 1):
                for dy in range(-rad, rad + 1):
                    if dx * dx + dy * dy <= rad * rad:
                        draw.text((x + dx, y + dy), glyph, font=font, fill=outline, anchor="mm")
            draw.text((x, y), glyph, font=font,
                      fill=WHITE_PIECE if piece.color == chess.WHITE else BLACK_PIECE,
                      anchor="mm")
    return img


def image_to_sixel(img, max_colors: int = 96) -> bytes:
    """Encode a PIL image as a Sixel data stream (self-contained encoder)."""
    from PIL import Image

    if img.mode != "RGB":
        img = img.convert("RGB")
    pal_img = img.convert("P", palette=Image.Palette.ADAPTIVE, colors=max_colors)
    palette = pal_img.getpalette() or []
    raw = pal_img.tobytes()
    w, h = pal_img.size

    out = bytearray()
    out += b"\x1bPq"
    # Raster attributes: pixel aspect 1:1, size.
    out += f'"1;1;{w};{h}'.encode()
    ncolors = len(palette) // 3
    for i in range(ncolors):
        r, g, b = palette[3 * i: 3 * i + 3]
        out += f"#{i};2;{r * 100 // 255};{g * 100 // 255};{b * 100 // 255}".encode()
    bands = (h + 5) // 6
    for band in range(bands):
        y0 = band * 6
        rows = min(6, h - y0)
        # Bitmap per colour.
        used: dict[int, list[int]] = {}
        for x in range(w):
            for dy in range(rows):
                idx = raw[(y0 + dy) * w + x]
                used.setdefault(idx, [0] * w)
                used[idx][x] |= 1 << dy
        for idx in sorted(used):
            bits = used[idx]
            out += f"#{idx}".encode()
            x = 0
            while x < w:
                v = bits[x]
                run = 1
                while x + run < w and bits[x + run] == v:
                    run += 1
                ch = 63 + v
                if run > 3:
                    out += f"!{run}{chr(ch)}".encode()
                else:
                    out += bytes([ch]) * run
                x += run
            out += b"$"
        out += b"-"
    out += b"\x1b\\"
    return bytes(out)


def sixel_supported() -> bool:
    if os.environ.get("CHESS_NO_SIXEL"):
        return False
    if os.environ.get("CHESS_SIXEL"):
        return True
    tp = os.environ.get("TERM_PROGRAM", "").lower()
    term = os.environ.get("TERM", "").lower()
    if "wezterm" in tp or "mlterm" in term or "foot" in term:
        return True
    if "xterm" in term and os.environ.get("XTERM_SIXEL"):
        return True
    return False


def write_sixel(data: bytes) -> None:
    sys.stdout.write("\x1b7")  # save cursor
    sys.stdout.flush()
    sys.stdout.buffer.write(data)
    sys.stdout.buffer.flush()
    sys.stdout.write("\x1b8")  # restore cursor
    sys.stdout.flush()


def board_png(board: chess.Board, size: int = 360, last_move: chess.Move | None = None,
              flipped: bool = False, selected: int | None = None) -> bytes:
    img = render_board_image(board, size, last_move, flipped, selected)
    buf = io.BytesIO()
    img.save(buf, format="PNG")
    return buf.getvalue()

"""Local 6x5 Minichess arena enforcing exact tournament rules.

Supports custom engines (`go <board> <1|2> <ply> <budget_ms>`) and UCI engines
(`uci:<path>`, e.g. Fairy-Stockfish with a variants.ini file), parallel game
workers (`--concurrency N`), UCI auto-respawn on unexpected EOF, and JSON game
dumping (`--dump-games <path>`).
"""

from __future__ import annotations

import argparse
import concurrent.futures
import json
import math
import random
import re
import subprocess
import sys
import time
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Optional, Tuple

ROWS = 6
COLS = 5
DRAW_PLY = 80
START_ROWS = ["kqbnr", "ppppp", ".....", ".....", "PPPPP", "RNBQK"]

DIRECTIONS = [(-1, 0), (1, 0), (0, -1), (0, 1), (-1, -1), (-1, 1), (1, -1), (1, 1)]
KNIGHT_STEPS = [(-2, -1), (-2, 1), (-1, -2), (-1, 2), (1, -2), (1, 2), (2, -1), (2, 1)]

BESTMOVE_CUSTOM = re.compile(
    r"bestmove ([a-e][1-6][a-e][1-6]) depth (\d+) nodes (\d+) score (-?\d+)"
)
INFO_DEPTH = re.compile(r"\bdepth (\d+)")
INFO_NODES = re.compile(r"\bnodes (\d+)")
INFO_SCORE_CP = re.compile(r"\bscore cp (-?\d+)")
INFO_SCORE_MATE = re.compile(r"\bscore mate (-?\d+)")
BESTMOVE_UCI = re.compile(r"^bestmove ([a-e][1-6][a-e][1-6][qrbn]?)(?:\s|$)")


def inside(r: int, c: int) -> bool:
    return 0 <= r < ROWS and 0 <= c < COLS


def sq_to_uci(r: int, c: int) -> str:
    return f"{chr(ord('a') + c)}{6 - r}"


def uci_to_sq(s: str) -> Tuple[int, int]:
    return (6 - int(s[1]), ord(s[0]) - ord("a"))


def move_to_str(fr: int, fc: int, tr: int, tc: int) -> str:
    return sq_to_uci(fr, fc) + sq_to_uci(tr, tc)


def board_to_fen(board: List[str], side: int, ply: int) -> str:
    fen_rows = []
    for row in board:
        empty = 0
        out = []
        for ch in row:
            if ch == ".":
                empty += 1
            else:
                if empty:
                    out.append(str(empty))
                    empty = 0
                out.append(ch)
        if empty:
            out.append(str(empty))
        fen_rows.append("".join(out))
    stm = "w" if side == 1 else "b"
    fullmove = ply // 2 + 1
    return f"{'/'.join(fen_rows)} {stm} - - 0 {fullmove}"


def side_of(ch: str) -> int:
    if ch == ".":
        return 0
    return 1 if ch.isupper() else 2


def find_king(board: List[str], side: int) -> Tuple[int, int]:
    target = "K" if side == 1 else "k"
    for r in range(ROWS):
        c = board[r].find(target)
        if c != -1:
            return (r, c)
    raise ValueError(f"King {target} not found in board {board}")


def is_square_attacked(board: List[str], tr: int, tc: int, by_side: int) -> bool:
    pawn_ch = "P" if by_side == 1 else "p"
    knight_ch = "N" if by_side == 1 else "n"
    bishop_ch = "B" if by_side == 1 else "b"
    rook_ch = "R" if by_side == 1 else "r"
    queen_ch = "Q" if by_side == 1 else "q"
    king_ch = "K" if by_side == 1 else "k"

    pr = tr + (1 if by_side == 1 else -1)
    for dc in (-1, 1):
        pc = tc + dc
        if inside(pr, pc) and board[pr][pc] == pawn_ch:
            return True

    for dr, dc in KNIGHT_STEPS:
        r, c = tr + dr, tc + dc
        if inside(r, c) and board[r][c] == knight_ch:
            return True

    for d, (dr, dc) in enumerate(DIRECTIONS):
        r, c = tr + dr, tc + dc
        dist = 1
        while inside(r, c):
            ch = board[r][c]
            if ch != ".":
                if ch == queen_ch:
                    return True
                if d < 4 and ch == rook_ch:
                    return True
                if d >= 4 and ch == bishop_ch:
                    return True
                if dist == 1 and ch == king_ch:
                    return True
                break
            r += dr
            c += dc
            dist += 1
    return False


def in_check(board: List[str], side: int) -> bool:
    kr, kc = find_king(board, side)
    return is_square_attacked(board, kr, kc, 3 - side)


def apply_move(board: List[str], move: str, side: int) -> List[str]:
    fr, fc = uci_to_sq(move[:2])
    tr, tc = uci_to_sq(move[2:4])
    grid = [list(r) for r in board]
    ch = grid[fr][fc]
    grid[fr][fc] = "."
    if ch == "P" and tr == 0:
        ch = "Q"
    elif ch == "p" and tr == ROWS - 1:
        ch = "q"
    grid[tr][tc] = ch
    return ["".join(r) for r in grid]


def generate_legal_moves(board: List[str], side: int) -> List[str]:
    opp = 3 - side
    moves: List[str] = []
    pawn_dir = -1 if side == 1 else 1
    opp_king = "k" if side == 1 else "K"

    def try_add(fr: int, fc: int, tr: int, tc: int) -> None:
        target = board[tr][tc]
        if target != "." and (side_of(target) == side or target == opp_king):
            return
        mv = move_to_str(fr, fc, tr, tc)
        nb = apply_move(board, mv, side)
        if not in_check(nb, side):
            moves.append(mv)

    for r in range(ROWS):
        for c in range(COLS):
            ch = board[r][c]
            if side_of(ch) != side:
                continue
            pt = ch.upper()
            if pt == "P":
                nr = r + pawn_dir
                if inside(nr, c):
                    if board[nr][c] == ".":
                        try_add(r, c, nr, c)
                    for dc in (-1, 1):
                        nc = c + dc
                        if inside(nr, nc) and side_of(board[nr][nc]) == opp:
                            try_add(r, c, nr, nc)
            elif pt == "N":
                for dr, dc in KNIGHT_STEPS:
                    nr, nc = r + dr, c + dc
                    if inside(nr, nc):
                        try_add(r, c, nr, nc)
            elif pt == "K":
                for dr, dc in DIRECTIONS:
                    nr, nc = r + dr, c + dc
                    if inside(nr, nc):
                        try_add(r, c, nr, nc)
            else:
                start_d = 4 if pt == "B" else 0
                end_d = 4 if pt == "R" else 8
                for dr, dc in DIRECTIONS[start_d:end_d]:
                    nr, nc = r + dr, c + dc
                    while inside(nr, nc):
                        try_add(r, c, nr, nc)
                        if board[nr][nc] != ".":
                            break
                        nr += dr
                        nc += dc
    return moves


def piece_count(board: List[str]) -> int:
    return sum(1 for row in board for ch in row if ch != ".")


def terminal_status(board: List[str], side: int, ply: int) -> Tuple[Optional[int], Optional[str]]:
    legal = generate_legal_moves(board, side)
    if not legal:
        if in_check(board, side):
            return (3 - side, "checkmate")
        return (0, "stalemate")
    if piece_count(board) == 2:
        return (0, "two_kings")
    if ply >= DRAW_PLY:
        return (0, "80_ply")
    return (None, None)


def perft(board: List[str], side: int, depth: int) -> int:
    if depth == 0:
        return 1
    moves = generate_legal_moves(board, side)
    if depth == 1:
        return len(moves)
    total = 0
    for mv in moves:
        nb = apply_move(board, mv, side)
        total += perft(nb, 3 - side, depth - 1)
    return total


@dataclass
class EngineReply:
    move: str
    elapsed_ms: float
    depth: int = 0
    nodes: int = 0
    score: int = 0
    error: Optional[str] = None


class CustomEngine:
    def __init__(self, path: str, name: Optional[str] = None):
        self.path = path
        self.name = name or Path(path).name
        self.proc = subprocess.Popen(
            [path],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
        )

    def new_game(self) -> None:
        pass

    def think(
        self,
        board: List[str],
        side: int,
        ply: int,
        movetime_ms: int,
        depth: Optional[int] = None,
        nodes: Optional[int] = None,
    ) -> EngineReply:
        assert self.proc.stdin is not None and self.proc.stdout is not None
        cmd = f"go {''.join(board)} {side} {ply} {movetime_ms}\n"
        t0 = time.perf_counter()
        try:
            self.proc.stdin.write(cmd)
            self.proc.stdin.flush()
            line = self.proc.stdout.readline()
        except Exception as exc:
            return EngineReply("", (time.perf_counter() - t0) * 1000.0, error=str(exc))
        elapsed = (time.perf_counter() - t0) * 1000.0
        if not line:
            err = self.proc.stderr.read().strip() if self.proc.stderr else ""
            return EngineReply("", elapsed, error=f"EOF from engine ({err})")
        line = line.strip()
        m = BESTMOVE_CUSTOM.fullmatch(line)
        if not m:
            return EngineReply("", elapsed, error=f"bad output: {line!r}")
        mv, d, n, s = m.groups()
        return EngineReply(mv, elapsed, int(d), int(n), int(s))

    def close(self) -> None:
        try:
            if self.proc.stdin:
                self.proc.stdin.close()
            self.proc.terminate()
            self.proc.wait(timeout=3)
        except Exception:
            try:
                self.proc.kill()
            except Exception:
                pass


class UciEngine:
    def __init__(
        self,
        path: str,
        variants_ini: str,
        variant: str = "minichess6x5",
        threads: int = 1,
        hash_mb: int = 32,
        name: Optional[str] = None,
    ):
        self.path = path
        self.variants_ini = variants_ini
        self.variant = variant
        self.threads = threads
        self.hash_mb = hash_mb
        self.name = name or f"uci:{Path(path).name}"
        self.respawns = 0
        self.proc: Optional[subprocess.Popen] = None
        self._start()

    def _start(self) -> None:
        self.proc = subprocess.Popen(
            [self.path],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
        )
        self._send("uci")
        self._wait_for("uciok")
        self._send(f"setoption name VariantPath value {self.variants_ini}")
        self._send(f"setoption name UCI_Variant value {self.variant}")
        self._send(f"setoption name Threads value {self.threads}")
        self._send(f"setoption name Hash value {self.hash_mb}")
        self._send("isready")
        self._wait_for("readyok")

    def _respawn(self, reason: str) -> None:
        self.respawns += 1
        print(f"  [UCI respawn #{self.respawns}] {self.name}: {reason}", file=sys.stderr, flush=True)
        self.close()
        self._start()

    def _send(self, cmd: str) -> None:
        assert self.proc is not None and self.proc.stdin is not None
        try:
            self.proc.stdin.write(cmd + "\n")
            self.proc.stdin.flush()
        except OSError as exc:
            rc = self.proc.poll()
            err = ""
            if self.proc.stderr is not None:
                try:
                    err = self.proc.stderr.read().strip()
                except Exception:
                    pass
            raise RuntimeError(f"UCI _send({cmd!r}) failed (rc={rc}, err={err!r}): {exc}") from exc

    def _wait_for(self, token: str) -> List[str]:
        assert self.proc is not None and self.proc.stdout is not None
        lines = []
        while True:
            line = self.proc.stdout.readline()
            if not line:
                err = self.proc.stderr.read().strip() if self.proc.stderr else ""
                raise RuntimeError(f"UCI engine EOF waiting for {token} ({err})")
            line = line.strip()
            lines.append(line)
            if line == token:
                return lines

    def new_game(self) -> None:
        try:
            self._send("ucinewgame")
            self._send("isready")
            self._wait_for("readyok")
        except RuntimeError as exc:
            self._respawn(f"new_game failed: {exc}")

    def think(
        self,
        board: List[str],
        side: int,
        ply: int,
        movetime_ms: int,
        depth: Optional[int] = None,
        nodes: Optional[int] = None,
    ) -> EngineReply:
        fen = board_to_fen(board, side, ply)
        if depth is not None:
            go_cmd = f"go depth {depth}"
        elif nodes is not None:
            go_cmd = f"go nodes {nodes}"
        else:
            go_cmd = f"go movetime {movetime_ms}"

        for attempt in range(2):
            t0 = time.perf_counter()
            try:
                assert self.proc is not None and self.proc.stdout is not None
                self._send(f"position fen {fen}")
                self._send(go_cmd)
                last_d = 0
                last_n = 0
                last_s = 0
                while True:
                    line = self.proc.stdout.readline()
                    if not line:
                        raise RuntimeError(f"EOF on fen={fen}")
                    line = line.strip()
                    if line.startswith("info "):
                        md = INFO_DEPTH.search(line)
                        mn = INFO_NODES.search(line)
                        mc = INFO_SCORE_CP.search(line)
                        mm = INFO_SCORE_MATE.search(line)
                        if md:
                            last_d = int(md.group(1))
                        if mn:
                            last_n = int(mn.group(1))
                        if mm:
                            val = int(mm.group(1))
                            last_s = 100000 - abs(val) if val >= 0 else -(100000 - abs(val))
                        elif mc:
                            last_s = int(mc.group(1))
                    elif line.startswith("bestmove "):
                        elapsed = (time.perf_counter() - t0) * 1000.0
                        bm = BESTMOVE_UCI.match(line)
                        if not bm:
                            return EngineReply("", elapsed, error=f"bad bestmove: {line!r}")
                        return EngineReply(bm.group(1)[:4], elapsed, last_d, last_n, last_s)
            except Exception as exc:
                if attempt == 0:
                    self._respawn(f"think failed on fen={fen}: {exc}")
                    continue
                return EngineReply("", (time.perf_counter() - t0) * 1000.0, error=f"{exc} (fen={fen})")
        return EngineReply("", 0.0, error="unreachable")

    def close(self) -> None:
        if self.proc is None:
            return
        try:
            if self.proc.stdin:
                self.proc.stdin.write("quit\n")
                self.proc.stdin.flush()
            self.proc.wait(timeout=2)
        except Exception:
            try:
                self.proc.kill()
                self.proc.wait(timeout=2)
            except Exception:
                pass
        self.proc = None


def generate_openings(
    num_openings: int, seed: int, all_random: bool = False
) -> List[Tuple[List[str], int, int, List[str]]]:
    rng = random.Random(seed)
    openings: List[Tuple[List[str], int, int, List[str]]] = []
    seen = set()
    if not all_random:
        openings.append((list(START_ROWS), 1, 0, []))
        seen.add("".join(START_ROWS))

    pool: List[Tuple[List[str], int, int, List[str]]] = []
    for m1 in generate_legal_moves(START_ROWS, 1):
        b1 = apply_move(START_ROWS, m1, 1)
        for m2 in generate_legal_moves(b1, 2):
            b2 = apply_move(b1, m2, 2)
            pool.append((b2, 1, 2, [m1, m2]))
    rng.shuffle(pool)

    extra_idx = 0
    while len(openings) < num_openings:
        if extra_idx < len(pool):
            cand = pool[extra_idx]
            extra_idx += 1
            key = "".join(cand[0])
            if key not in seen:
                seen.add(key)
                openings.append(cand)
        else:
            base_b, base_side, base_ply, base_hist = rng.choice(pool)
            b, s, p, h = list(base_b), base_side, base_ply, list(base_hist)
            for _ in range(rng.choice([1, 2])):
                leg = generate_legal_moves(b, s)
                if not leg:
                    break
                mv = rng.choice(leg)
                b = apply_move(b, mv, s)
                s = 3 - s
                p += 1
                h.append(mv)
            st, _ = terminal_status(b, s, p)
            if st is None:
                key = "".join(b)
                if key not in seen or len(seen) > 500:
                    seen.add(key)
                    openings.append((b, s, p, h))
    return openings[:num_openings]


def percentile(values: List[float], pct: float) -> float:
    if not values:
        return 0.0
    s = sorted(values)
    k = (len(s) - 1) * pct / 100.0
    f = math.floor(k)
    c = math.ceil(k)
    if f == c:
        return s[int(k)]
    return s[f] * (c - k) + s[c] * (k - f)


def elo_diff(wins: int, draws: int, losses: int) -> Tuple[Optional[float], Optional[float]]:
    n = wins + draws + losses
    if n == 0:
        return None, None
    score = (wins + 0.5 * draws) / n
    if score <= 0.0 or score >= 1.0:
        return None, None
    elo = -400.0 * math.log10(1.0 / score - 1.0)
    mean = score
    var = (
        wins * (1.0 - mean) ** 2
        + draws * (0.5 - mean) ** 2
        + losses * (0.0 - mean) ** 2
    ) / n
    se = math.sqrt(var / n)
    lo = max(1e-6, score - 1.96 * se)
    hi = min(1.0 - 1e-6, score + 1.96 * se)
    elo_lo = -400.0 * math.log10(1.0 / lo - 1.0)
    elo_hi = -400.0 * math.log10(1.0 / hi - 1.0)
    return elo, 0.5 * (elo_hi - elo_lo)


def make_engine(spec: str, variants_ini: str, variant: str, threads: int, hash_mb: int, label: str):
    if spec.startswith("uci:"):
        path = spec[4:]
        return UciEngine(
            path, variants_ini=variants_ini, variant=variant,
            threads=threads, hash_mb=hash_mb, name=label,
        )
    return CustomEngine(spec, name=label)


@dataclass
class EngineStats:
    times_ms: List[float] = field(default_factory=list)
    depths: List[int] = field(default_factory=list)
    total_nodes: int = 0
    total_time_s: float = 0.0
    illegal: int = 0
    crashes: int = 0
    timeouts: int = 0

    def record(self, rep: EngineReply) -> None:
        self.times_ms.append(rep.elapsed_ms)
        if rep.depth > 0:
            self.depths.append(rep.depth)
        self.total_nodes += rep.nodes
        self.total_time_s += rep.elapsed_ms / 1000.0

    def merge(self, other: "EngineStats") -> None:
        self.times_ms.extend(other.times_ms)
        self.depths.extend(other.depths)
        self.total_nodes += other.total_nodes
        self.total_time_s += other.total_time_s
        self.illegal += other.illegal
        self.crashes += other.crashes
        self.timeouts += other.timeouts

    def summary(self) -> str:
        avg_t = sum(self.times_ms) / len(self.times_ms) if self.times_ms else 0.0
        p95_t = percentile(self.times_ms, 95)
        max_t = max(self.times_ms) if self.times_ms else 0.0
        avg_d = sum(self.depths) / len(self.depths) if self.depths else 0.0
        nps = (self.total_nodes / self.total_time_s) if self.total_time_s > 0 else 0.0
        return (
            f"time avg={avg_t:.1f}ms p95={p95_t:.1f}ms max={max_t:.1f}ms | "
            f"avg_depth={avg_d:.2f} | nps={nps:,.0f} | "
            f"illegal={self.illegal} crash={self.crashes} timeout={self.timeouts}"
        )


def play_game(
    white,
    black,
    start_board: List[str],
    start_side: int,
    start_ply: int,
    w_cfg: dict,
    b_cfg: dict,
    w_stats: EngineStats,
    b_stats: EngineStats,
    verbose: bool = False,
) -> Tuple[int, str, int, List[str], List[str]]:
    white.new_game()
    black.new_game()
    board = list(start_board)
    side = start_side
    ply = start_ply
    hist: List[str] = []

    while True:
        winner, reason = terminal_status(board, side, ply)
        if winner is not None:
            return winner, reason or "unknown", ply, hist, board

        eng = white if side == 1 else black
        cfg = w_cfg if side == 1 else b_cfg
        stats = w_stats if side == 1 else b_stats

        rep = eng.think(
            board, side, ply,
            movetime_ms=cfg["movetime"],
            depth=cfg["depth"],
            nodes=cfg["nodes"],
        )
        stats.record(rep)

        if rep.error is not None:
            stats.crashes += 1
            if verbose:
                print(f"  CRASH side={side} ply={ply}: {rep.error}", flush=True)
            return (3 - side, "crash", ply, hist, board)

        timeout_limit = cfg["timeout_ms"]
        if timeout_limit is not None and rep.elapsed_ms > timeout_limit:
            stats.timeouts += 1
            if verbose:
                print(f"  TIMEOUT side={side} ply={ply}: {rep.elapsed_ms:.1f}ms > {timeout_limit}ms", flush=True)
            return (3 - side, "timeout", ply, hist, board)

        legal = generate_legal_moves(board, side)
        if rep.move not in legal:
            stats.illegal += 1
            if verbose:
                print(f"  ILLEGAL side={side} ply={ply} board={''.join(board)} move={rep.move!r}", flush=True)
            return (3 - side, "illegal", ply, hist, board)

        board = apply_move(board, rep.move, side)
        hist.append(rep.move)
        side = 3 - side
        ply += 1


def run_worker_chunk(
    chunk: List[Tuple[int, Tuple[List[str], int, int, List[str]], bool]],
    args,
    a_cfg: dict,
    b_cfg: dict,
    a_label: str,
    b_label: str,
) -> Tuple[List[dict], EngineStats, EngineStats]:
    eng_a = make_engine(args.a, args.variants, args.variant, args.a_threads, args.hash_mb, a_label)
    eng_b = make_engine(args.b, args.variants, args.variant, args.b_threads, args.hash_mb, b_label)
    stats_a = EngineStats()
    stats_b = EngineStats()
    records: List[dict] = []
    try:
        for op_idx, (ob, os_, op, ohist), a_is_white in chunk:
            if a_is_white:
                winner, reason, end_ply, hist, final_board = play_game(
                    eng_a, eng_b, ob, os_, op, a_cfg, b_cfg, stats_a, stats_b, args.verbose
                )
            else:
                winner, reason, end_ply, hist, final_board = play_game(
                    eng_b, eng_a, ob, os_, op, b_cfg, a_cfg, stats_b, stats_a, args.verbose
                )
            if winner == 0:
                outcome = "draw"
            elif (winner == 1 and a_is_white) or (winner == 2 and not a_is_white):
                outcome = "a_win"
            else:
                outcome = "b_win"
            rec = {
                "opening_idx": op_idx,
                "opening": ohist,
                "a_is_white": a_is_white,
                "outcome": outcome,
                "reason": reason,
                "end_ply": end_ply,
                "moves": hist,
                "final_board": final_board,
            }
            records.append(rec)
            if args.verbose:
                op_tag = "std" if not ohist else "-".join(ohist)
                side_tag = "W" if a_is_white else "B"
                res_str = "1/2-1/2" if outcome == "draw" else outcome.upper()
                print(f"op={op_idx:02d}({op_tag}) A={side_tag} -> {res_str} ({reason}, ply={end_ply})", flush=True)
    finally:
        eng_a.close()
        eng_b.close()
    return records, stats_a, stats_b


def main() -> int:
    parser = argparse.ArgumentParser(description="6x5 Minichess Local Arena")
    parser.add_argument("--self-perft", type=int, help="Run Python referee perft to depth N and exit")
    parser.add_argument("--a", help="Engine A spec (path or uci:<path>)")
    parser.add_argument("--b", help="Engine B spec (path or uci:<path>)")
    parser.add_argument("--a-name", default=None)
    parser.add_argument("--b-name", default=None)
    parser.add_argument("--variants", default=str(Path(__file__).resolve().with_name("variants.ini")))
    parser.add_argument("--variant", default="minichess6x5")
    parser.add_argument("--games", type=int, default=20)
    parser.add_argument("--concurrency", type=int, default=1)
    parser.add_argument("--movetime", type=int, default=150)
    parser.add_argument("--a-movetime", type=int, default=None)
    parser.add_argument("--b-movetime", type=int, default=None)
    parser.add_argument("--a-depth", type=int, default=None)
    parser.add_argument("--b-depth", type=int, default=None)
    parser.add_argument("--a-nodes", type=int, default=None)
    parser.add_argument("--b-nodes", type=int, default=None)
    parser.add_argument("--a-threads", type=int, default=1)
    parser.add_argument("--b-threads", type=int, default=1)
    parser.add_argument("--hash-mb", type=int, default=32)
    parser.add_argument("--seed", type=int, default=20261222)
    parser.add_argument("--all-random", action="store_true")
    parser.add_argument("--dump-games", default=None, help="Optional JSON output path for played games")
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args()

    if args.self_perft is not None:
        for d in range(1, args.self_perft + 1):
            t0 = time.perf_counter()
            n = perft(START_ROWS, 1, d)
            dt = (time.perf_counter() - t0) * 1000.0
            print(f"python perft {d}: {n} nodes in {dt:.1f} ms")
        return 0

    if not args.a or not args.b:
        parser.error("--a and --b are required unless --self-perft is given")

    a_mt = args.a_movetime if args.a_movetime is not None else args.movetime
    b_mt = args.b_movetime if args.b_movetime is not None else args.movetime

    def timeout_for(mt: int, depth: Optional[int], nodes: Optional[int]) -> Optional[int]:
        if depth is not None or nodes is not None:
            return 30000
        return max(3000, mt * 4)

    a_cfg = {"movetime": a_mt, "depth": args.a_depth, "nodes": args.a_nodes, "timeout_ms": timeout_for(a_mt, args.a_depth, args.a_nodes)}
    b_cfg = {"movetime": b_mt, "depth": args.b_depth, "nodes": args.b_nodes, "timeout_ms": timeout_for(b_mt, args.b_depth, args.b_nodes)}

    a_label = args.a_name or (
        f"A({Path(args.a[4:] if args.a.startswith('uci:') else args.a).name}"
        + (f",d{args.a_depth}" if args.a_depth else f",n{args.a_nodes}" if args.a_nodes else f",{a_mt}ms")
        + (f",t{args.a_threads}" if args.a_threads > 1 else "")
        + ")"
    )
    b_label = args.b_name or (
        f"B({Path(args.b[4:] if args.b.startswith('uci:') else args.b).name}"
        + (f",d{args.b_depth}" if args.b_depth else f",n{args.b_nodes}" if args.b_nodes else f",{b_mt}ms")
        + (f",t{args.b_threads}" if args.b_threads > 1 else "")
        + ")"
    )

    num_pairs = (args.games + 1) // 2
    openings = generate_openings(num_pairs, args.seed, all_random=args.all_random)
    schedule: List[Tuple[int, Tuple[List[str], int, int, List[str]], bool]] = []
    for i, op in enumerate(openings):
        for a_is_white in (True, False):
            if len(schedule) < args.games:
                schedule.append((i, op, a_is_white))

    workers = max(1, min(args.concurrency, len(schedule)))
    chunks: List[List[Tuple[int, Tuple[List[str], int, int, List[str]], bool]]] = [[] for _ in range(workers)]
    for idx, task in enumerate(schedule):
        chunks[idx % workers].append(task)

    t_start = time.perf_counter()
    all_records: List[dict] = []
    stats_a = EngineStats()
    stats_b = EngineStats()

    if workers == 1:
        recs, sa, sb = run_worker_chunk(chunks[0], args, a_cfg, b_cfg, a_label, b_label)
        all_records.extend(recs)
        stats_a.merge(sa)
        stats_b.merge(sb)
    else:
        with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as ex:
            futs = [ex.submit(run_worker_chunk, ch, args, a_cfg, b_cfg, a_label, b_label) for ch in chunks]
            for fut in concurrent.futures.as_completed(futs):
                recs, sa, sb = fut.result()
                all_records.extend(recs)
                stats_a.merge(sa)
                stats_b.merge(sb)

    all_records.sort(key=lambda r: (r["opening_idx"], 0 if r["a_is_white"] else 1))
    wins = draws = losses = 0
    w_white = d_white = l_white = 0
    w_black = d_black = l_black = 0
    reasons: Counter[str] = Counter()
    total_plies = 0

    for rec in all_records:
        reasons[rec["reason"]] += 1
        total_plies += rec["end_ply"]
        if rec["outcome"] == "draw":
            draws += 1
            if rec["a_is_white"]:
                d_white += 1
            else:
                d_black += 1
        elif rec["outcome"] == "a_win":
            wins += 1
            if rec["a_is_white"]:
                w_white += 1
            else:
                w_black += 1
        else:
            losses += 1
            if rec["a_is_white"]:
                l_white += 1
            else:
                l_black += 1

    if args.dump_games:
        dump_path = Path(args.dump_games)
        dump_path.parent.mkdir(parents=True, exist_ok=True)
        dump_path.write_text(json.dumps({"a": a_label, "b": b_label, "games": all_records}, indent=2))

    games_played = len(all_records)
    wall_s = time.perf_counter() - t_start
    score = (wins + 0.5 * draws) / games_played if games_played else 0.0
    elo, ci = elo_diff(wins, draws, losses)
    print(f"=== {a_label} vs {b_label} ({games_played} games, c={workers}, {wall_s:.1f}s) ===")
    print(f"Score (A): {wins}W / {draws}D / {losses}L  ({score * 100:.1f}%)")
    print(f"  A as White: {w_white}W / {d_white}D / {l_white}L")
    print(f"  A as Black: {w_black}W / {d_black}D / {l_black}L")
    if elo is not None and ci is not None:
        print(f"  Elo diff (A - B): {elo:+.1f} +/- {ci:.1f}")
    else:
        print(f"  Elo diff (A - B): {'+inf' if score == 1.0 else '-inf' if score == 0.0 else 'n/a'}")
    print(f"Terminations: {dict(reasons)} | avg_end_ply={total_plies / games_played:.1f}")
    print(f"  {a_label}: {stats_a.summary()}")
    print(f"  {b_label}: {stats_b.summary()}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

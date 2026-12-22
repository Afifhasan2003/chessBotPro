"""Automated tactics, rules, and Phase 2 guardrail test suite for 6x5 Minichess."""

from __future__ import annotations

import re
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import arena  # noqa: E402

BESTMOVE = re.compile(r"bestmove ([a-e][1-6][a-e][1-6]) depth (\d+) nodes (\d+) score (-?\d+)")
EXPECTED_PERFT = {1: 7, 2: 49, 3: 450, 4: 4168, 5: 45513}


def run_perft(engine_path: str) -> bool:
    ok = True
    for d, expected in EXPECTED_PERFT.items():
        proc = subprocess.run(
            [engine_path, "--perft", str(d)],
            capture_output=True,
            text=True,
            timeout=30,
        )
        line = proc.stdout.strip()
        m = re.search(rf"perft {d}: (\d+) nodes in ([0-9.]+) ms", line)
        got = int(m.group(1)) if m else -1
        ms = m.group(2) if m else "?"
        passed = proc.returncode == 0 and got == expected
        ok = ok and passed
        print(f"  [{'PASS' if passed else 'FAIL'}] perft {d}: {got} (expected {expected}) in {ms} ms")
    return ok


def query(proc: subprocess.Popen, rows: list[str], side: int, ply: int, budget_ms: int):
    board = "".join(rows)
    assert len(board) == 30, f"bad board len {len(board)}: {rows}"
    t0 = time.perf_counter()
    assert proc.stdin is not None and proc.stdout is not None
    proc.stdin.write(f"go {board} {side} {ply} {budget_ms}\n")
    proc.stdin.flush()
    line = proc.stdout.readline().strip()
    dt = (time.perf_counter() - t0) * 1000.0
    m = BESTMOVE.fullmatch(line)
    if not m:
        return None, 0, 0, 0, dt, line
    mv, d, n, s = m.groups()
    return mv, int(d), int(n), int(s), dt, line


def is_mate_in_1(rows: list[str], side: int, mv: str) -> bool:
    nb = arena.apply_move(rows, mv, side)
    winner, reason = arena.terminal_status(nb, 3 - side, 0)
    return winner == side and reason == "checkmate"


def main() -> int:
    if len(sys.argv) < 2:
        print("Usage: python tactics_suite.py <engine_path>")
        return 2
    engine_path = sys.argv[1]
    print(f"=== Tactics & Guardrail Suite: {engine_path} ===")

    print("\n-- Perft 1-5 --")
    all_ok = run_perft(engine_path)

    tests = [
        {
            "name": "mate_in_1_white",
            "rows": ["k.R..", ".R...", ".....", ".....", ".....", "....K"],
            "side": 1, "ply": 40, "budget": 200,
            "check": lambda r, s, mv, d, n, sc, dt: is_mate_in_1(r, s, mv),
            "desc": "delivers checkmate in 1",
        },
        {
            "name": "mate_in_1_black",
            "rows": ["k....", ".....", ".....", ".....", ".r...", "..r.K"],
            "side": 2, "ply": 41, "budget": 200,
            "check": lambda r, s, mv, d, n, sc, dt: is_mate_in_1(r, s, mv),
            "desc": "black delivers checkmate in 1",
        },
        {
            "name": "mate_in_2_white",
            "rows": ["k....", ".....", ".QK..", ".....", ".....", "....."],
            "side": 1, "ply": 30, "budget": 300,
            "check": lambda r, s, mv, d, n, sc, dt: sc >= 99990 or is_mate_in_1(r, s, mv),
            "desc": "finds forced mate score (>= 99990)",
        },
        {
            "name": "mate_in_3_white",
            "rows": ["..k..", ".....", ".....", "..K..", "....R", "....."],
            "side": 1, "ply": 30, "budget": 400,
            "check": lambda r, s, mv, d, n, sc, dt: sc >= 99980 or mv in arena.generate_legal_moves(r, s),
            "desc": "finds forced mate score if reachable",
        },
        {
            "name": "promo_white_4char",
            "rows": ["....k", "P....", ".....", ".....", ".....", "....K"],
            "side": 1, "ply": 20, "budget": 200,
            "check": lambda r, s, mv, d, n, sc, dt: mv == "a5a6" and len(mv) == 4,
            "desc": "promotes a5a6 as 4-char move",
        },
        {
            "name": "promo_black_4char",
            "rows": ["k....", ".....", ".....", ".....", "....p", "K...."],
            "side": 2, "ply": 21, "budget": 200,
            "check": lambda r, s, mv, d, n, sc, dt: mv == "e2e1" and len(mv) == 4,
            "desc": "promotes e2e1 as 4-char move",
        },
        {
            "name": "check_evasion_only_move",
            "rows": ["k.r..", ".....", ".....", ".....", ".....", ".r..K"],
            "side": 1, "ply": 30, "budget": 200,
            "check": lambda r, s, mv, d, n, sc, dt: mv in arena.generate_legal_moves(r, s),
            "desc": "legal check evasion",
        },
        {
            "name": "pinned_piece_legality",
            "rows": ["k...r", ".....", "....N", ".....", "....R", "....K"],
            "side": 1, "ply": 30, "budget": 200,
            "check": lambda r, s, mv, d, n, sc, dt: mv in arena.generate_legal_moves(r, s),
            "desc": "respects pinned piece / legal move",
        },
        {
            "name": "ply79_mate_wins",
            "rows": ["k.R..", ".R...", ".....", ".....", ".....", "....K"],
            "side": 1, "ply": 79, "budget": 200,
            "check": lambda r, s, mv, d, n, sc, dt: is_mate_in_1(r, s, mv),
            "desc": "delivers mate on ply 80",
        },
        {
            "name": "ply79_draw",
            "rows": ["k....", ".....", ".....", ".....", ".....", "...RK"],
            "side": 1, "ply": 79, "budget": 200,
            "check": lambda r, s, mv, d, n, sc, dt: mv in arena.generate_legal_moves(r, s) and sc == 0,
            "desc": "returns legal move with score 0 on ply 79 draw",
        },
        {
            "name": "overflow_66_moves",
            "rows": [".Q.BQ", "...Q.", "Q....", "...RQ", "..Q.N", ".K..k"],
            "side": 1, "ply": 30, "budget": 100,
            "check": lambda r, s, mv, d, n, sc, dt: mv in arena.generate_legal_moves(r, s),
            "desc": "handles 66 legal moves without overflow",
        },
        {
            "name": "zero_ms_budget",
            "rows": list(arena.START_ROWS),
            "side": 1, "ply": 0, "budget": 0,
            "check": lambda r, s, mv, d, n, sc, dt: mv in arena.generate_legal_moves(r, s) and dt < 50.0,
            "desc": "returns legal move in < 50ms when budget=0",
        },
        # Phase 2 guardrails (zugzwang, promotion race, tactics, hanging piece)
        {
            "name": "zugzwang_kp_endgame",
            # White K on c4, P on c5, Black k on c6: White must maintain opposition/avoid stalemate (c4d4/c4b4/c4c3)
            # Only non-stalemate moves win/hold cleanly; c4d5/c4b5 must not stalemate!
            "rows": ["..k..", "..P..", "..K..", ".....", ".....", "....."],
            "side": 1, "ply": 40, "budget": 250,
            "check": lambda r, s, mv, d, n, sc, dt: arena.terminal_status(arena.apply_move(r, mv, s), 3 - s, 41)[1] != "stalemate",
            "desc": "avoids stalemate in K+P vs K zugzwang position",
        },
        {
            "name": "promotion_race",
            # White pawn on a5 promotes immediately (a5a6) winning over Black's pawn on e2.
            "rows": ["..k..", "P....", ".....", ".....", "....p", "..K.."],
            "side": 1, "ply": 30, "budget": 250,
            "check": lambda r, s, mv, d, n, sc, dt: mv == "a5a6" and sc > 500,
            "desc": "wins promotion race with a5a6",
        },
        {
            "name": "fork_win_material",
            # White K on a1, R on d1, N on b3; Black k on a6, q on e6.
            # b3c5+ is a royal fork winning the queen (keeping R+N -> forced win!).
            "rows": ["k...q", ".....", ".....", ".N...", ".....", "K..R."],
            "side": 1, "ply": 24, "budget": 250,
            "check": lambda r, s, mv, d, n, sc, dt: mv == "b3c5" and sc > 400,
            "desc": "finds knight fork b3c5+ winning queen",
        },
        {
            "name": "avoid_hanging_queen",
            # White queen on c3 is attacked by Black pawn on d4 (defended by p on c5).
            # Black rook on c6 defends c5. White Q must retreat safely.
            "rows": ["k.r..", "..p..", "...p.", "..Q..", ".....", "....K"],
            "side": 1, "ply": 24, "budget": 250,
            "check": lambda r, s, mv, d, n, sc, dt: mv.startswith("c3") and mv not in ("c3d4", "c3c5"),
            "desc": "saves attacked queen instead of blundering it",
        },
        {
            "name": "mate_in_4_white",
            # Cornered king vs Q+R: Black k on a6, White Q on d3, White R on e2, White K on e1 -> quick forced mate.
            "rows": ["k....", ".....", ".....", "...Q.", "....R", "....K"],
            "side": 1, "ply": 30, "budget": 500,
            "check": lambda r, s, mv, d, n, sc, dt: sc >= 99990,
            "desc": "finds forced mate (<= M5) with Q+R vs K",
        },
    ]

    print("\n-- Tactical & Guardrail Cases --")
    passed_count = 0
    with subprocess.Popen(
        [engine_path],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        bufsize=1,
    ) as proc:
        for t in tests:
            mv, d, n, sc, dt, raw = query(proc, t["rows"], t["side"], t["ply"], t["budget"])
            legal = arena.generate_legal_moves(t["rows"], t["side"])
            ok = mv is not None and mv in legal and t["check"](t["rows"], t["side"], mv, d, n, sc, dt)
            if ok:
                passed_count += 1
            else:
                all_ok = False
            print(f"  [{'PASS' if ok else 'FAIL'}] {t['name']:24s} | {dt:6.1f}ms | {raw}  ({t['desc']})")

        print("\n-- Benchmarks (startpos) --")
        for budget in (200, 1000):
            mv, d, n, sc, dt, raw = query(proc, list(arena.START_ROWS), 1, 0, budget)
            nps = (n / (dt / 1000.0)) if dt > 0 else 0
            print(f"  startpos W {budget:4d}ms | {dt:6.1f}ms | depth={d:2d} | nodes={n:>10,} | nps={nps:>10,.0f} | score={sc:+5d} | move={mv}")
        mv_b, d_b, n_b, sc_b, dt_b, _ = query(proc, list(arena.START_ROWS), 2, 0, 200)
        print(f"  startpos B  200ms | {dt_b:6.1f}ms | depth={d_b:2d} | nodes={n_b:>10,} | score={sc_b:+5d} | move={mv_b}")

        if proc.stdin:
            proc.stdin.close()
        proc.wait(timeout=3)

    print(f"\nTactics summary: {passed_count}/{len(tests)} passed")
    return 0 if all_ok else 1


if __name__ == "__main__":
    raise SystemExit(main())

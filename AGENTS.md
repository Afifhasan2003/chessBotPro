# AGENTS.md — Read This First

Every AI agent working in `e:\chessBotPro` must read **this file (`AGENTS.md`)** and **[`DEVLOG.md`](DEVLOG.md)** before inspecting, editing, optimizing, or benchmarking any code.

---

## 1. Mandatory Documentation Rule

Whenever you finish a **phase, optimization, bug fix, audit, or A/B experiment**, you **MUST** append or update a section in **[`DEVLOG.md`](DEVLOG.md)** before completing your turn.

Use this exact structure for every new entry in `DEVLOG.md`:

```markdown
## <Phase / Milestone Name> (`<commit hash or uncommitted>`)

### What Was Implemented
- Bullet list of code/config changes with file names and line references where helpful.

### What Was Wrong / Bugs Found
- Any pre-existing issues, failed tests, or audit findings uncovered.

### How It Was Optimized / Fixed
- Changes made, including **A/B decisions** (explicitly list both *kept* and *dropped* ideas with numbers).

### Bugs Introduced / Open Risks
- Any newly introduced bugs, regressions, incomplete items, or risks still open (write "None known" only after running all gates).

### Plain-English Example (Before → After)
- Concrete before/after scenario explaining in plain English what changed, what bug was fixed, or what would have happened previously.

### Verification & Benchmark Numbers
- Build result, `--perft 5`, `--test-phase1`, `--test-phase3`, `scratch/tactics_suite.py`, self-play A/B match, and Fairy-Stockfish 14 gauntlet numbers.
```

Also update **`README.md`** whenever current features, build flags, or headline benchmark numbers change materially.

---

## 2. Non-Negotiable Tournament & Engine Invariants

Do **not** break any of these rules when optimizing:

1. **Exact 6×5 Gardner Minichess Rules:**
   - Start position: `kqbnr/ppppp/...../...../PPPPP/RNBQK` (rank 6 at row 0, file `a` at col 0).
   - 1-step pawns (no double-step, no en passant), **Queen-only promotion with 4-character moves** (e.g., `a5a6`, `e2e1`), no castling.
   - `perft 1–5` from start position **must always equal**: `7 / 49 / 450 / 4168 / 45513`.
2. **NO Repetition Draw Rule:**
   - The tournament has **no 3-fold or 2-fold repetition draw**. Never early-return `0` / `draw_score` from `negamax` on a repeated hash — always search the subtree so tactical threats and checkmates are seen (apply only a mild score penalty when ahead).
3. **Hard 80-Ply Draw & GHI Safety:**
   - `ply >= 80` is a draw **unless** the side to move is in checkmate (a mating move *on* ply 80 wins).
   - Never store or probe non-mate TT bounds when `b.ply + depth >= DRAW_PLY`.
   - Only use mate TT bounds when `b.ply + (MATE_SCORE - abs(raw_tt_score)) <= DRAW_PLY`.
4. **Protocol & Safety Guarantees:**
   - Always validate TT/book moves with `is_pseudo_legal(b, m)` before searching/playing.
   - Always keep a final root legality check before printing `bestmove`.
   - Always complete at least `depth 1` even when `budget_ms == 0`.
   - Never crash on empty, partial, or non-startpos `history` tokens (fall back gracefully to empty history).
   - Keep `MAX_MOVES >= 128` (legal 6×5 positions with promoted queens can exceed 64 moves).
   - `client.py` must read `you` (1 or 2) every turn, never assume a side, and keep `400`/`422` non-fatal (logging JSON errors) while still exiting on `401`.

---

## 3. Build, Test & Benchmark Gates

Before considering any phase or fix complete:

```powershell
# 1. Clean release build (must be 0 warnings, 0 errors)
g++ -O3 -march=native -std=c++17 -Wall -Wextra -Wpedantic board.cpp movegen.cpp eval.cpp search.cpp main.cpp -o engine.exe

# 2. Exact perft & internal unit tests
.\engine.exe --perft 5          # Expected: 45513
.\engine.exe --test-phase1      # Zobrist, qmovegen, is_pseudo_legal, SEE/see_ge, TT ply-80 GHI & mate stability
.\engine.exe --test-phase3      # Incremental eval exactness, symmetry, repetition loop break

# 3. Client check & 17-case tactics/guardrail suite
python -m py_compile client.py
python scratch\tactics_suite.py engine.exe

# 4. Self-play A/B gate (100 paired games, fast parallel run)
python scratch\arena.py --a engine.exe --b scratch\engine_phase1.exe --games 100 --concurrency 6 --movetime 150

# 5. External Fairy-Stockfish 14 equal-time gauntlet (keep binary outside git)
python scratch\arena.py --a engine.exe --b "uci:<path-to-fairy-stockfish.exe>" --variants scratch\variants.ini --games 20 --concurrency 4 --movetime 200 --b-threads 1
```

- Always A/B test **one major pruning or evaluation change at a time**; drop or tune anything that loses Elo or breaks tactical accuracy.
- Always **recompile `e:\chessBotPro\engine.exe`** after changing C++ sources.

---

## 4. Repository Hygiene

- **Never commit `.env`**, team tokens (`rk_...`), third-party binaries (`fairy-stockfish.exe`), or temporary game-dump logs.
- Keep `scratch/arena.py`, `scratch/tactics_suite.py`, `scratch/variants.ini`, and the frozen reference binary `scratch/engine_phase1.exe` tracked and clean.
- Keep `DEVLOG.md` updated whenever work changes — **future agents depend on it to avoid repeating failed experiments or re-introducing fixed bugs.**

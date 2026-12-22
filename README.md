# chessBotPro

A fast C++17 **6×5 Minichess** (Gardner board) engine paired with a Python HTTPS client (`client.py`) for the AI Tournament referee API.

## Rules Implemented

- **Board:** 6×5 (`kqbnr` / `ppppp` / `.....` / `.....` / `PPPPP` / `RNBQK`), rank 6 at row 0, file `a` at col 0.
- **Pieces & Pawns:** Standard moves; pawns step 1 square forward (no double-step, no en passant), promote only to Queen (4-character moves such as `a5a6` / `e2e1`). No castling.
- **Terminals:** Checkmate (wins even on ply 80), stalemate, only two kings left (draw), and hard 80-ply draw (no repetition draw).
- **Perft (start position):** `7 / 49 / 450 / 4168 / 45513` (depths 1–5).

## Current Features (Phase 1)

- **Search:** Iterative deepening Negamax with Alpha-Beta pruning, **Quiescence Search** (stand-pat, delta pruning, `SEE < 0` capture pruning, full evasions when in check), and capped **Check Extensions**.
- **Transposition Table:** Persistent `32 MB` TT (16-byte entries) using incremental 64-bit SplitMix64 **Zobrist Hashing** (`hash` + `pawn_hash`), mate-score normalization, strict TT-move validation (`is_pseudo_legal`), and **ply-80 GHI protection** (never caches ply-80-tainted non-mate bounds).
- **Move Generation & Ordering:** Pseudo-legal move generation (lazy legality checks), capture/promotion generator for QSearch, **Static Exchange Evaluation (`see()`)**, and full ordering stack:
  `TT Move` → `PV Move` → `Promotions` → `Good Captures (SEE ≥ 0, MVV-LVA)` → `2 Killers/ply` → `1-ply Continuation History` → `Main History (with History Gravity)` → `Losing Captures (SEE < 0)`.
- **Safety:** Guaranteed minimum `depth 1` even when `budget_ms == 0`, `MAX_MOVES = 128` (handles legal promoted-queen positions with >64 moves), final legality verification before output, and heap-allocated `Searcher`.
- **Client ([client.py](client.py)):** Stateless `GET /turn` → `POST /move` loop with Bearer auth, retry/backoff on network errors and `5xx`, `429` wait handling, `409 stale_turn` safety, idempotent `pending` resend, and adaptive timing reserve: `max(450, min(1250, time_limit_ms // 3))`.

## Project Structure

| File | Purpose |
|---|---|
| `types.hpp` | Core constants, `Move`, `MoveList`, `Board`, `Undo`, `SearchResult` |
| `board.hpp` / `board.cpp` | Board parsing, incremental Zobrist hashing, `make_move` / `unmake_move`, attack & check detection |
| `movegen.hpp` / `movegen.cpp` | Pseudo-legal, capture/promotion, and legal move generators; `is_pseudo_legal`; `perft` |
| `eval.hpp` / `eval.cpp` | Material + Piece-Square Table evaluation and Static Exchange Evaluation (`see`) |
| `search.hpp` / `search.cpp` | Transposition Table, QSearch, check extensions, move ordering, iterative deepening |
| `main.cpp` | Engine stdin/stdout loop (`go <board> <1|2> <ply> <budget_ms>`), `--perft`, `--test-phase1` |
| `client.py` | HTTPS tournament referee client wrapping `engine.exe` / `engine` |

## Build & Verify

Compile with GCC (C++17, zero warnings):

```powershell
g++ -O2 -std=c++17 -Wall -Wextra -Wpedantic board.cpp movegen.cpp eval.cpp search.cpp main.cpp -o engine.exe
```

On Linux/macOS, output to `-o engine`.

Run built-in checks:

```powershell
.\engine.exe --perft 5          # Expected: 45513 nodes
.\engine.exe --test-phase1      # Zobrist, qmovegen, is_pseudo_legal, SEE, TT GHI & mate stability
python -m py_compile client.py
```

## Running with the Tournament Referee

Requires Python 3.10+ and `requests` (`pip install requests`).

```powershell
$env:REFEREE_URL = "https://ai-tournament-rosy.vercel.app/api/v1"   # or http://localhost:7070/api/v1
$env:REFEREE_TOKEN = "rk_your_token_here"                            # or "local"
python client.py
```

Keep only **one** copy of `python client.py` running per token.

## Benchmarks

Tested on the local 6×5 arena (exact tournament rules, paired alternating-side standard + random 2-ply openings, 0 illegal moves / crashes / timeouts across all runs):

| Match | Games | Score (W / D / L) | % | Elo Diff | Avg NPS |
|---|---:|---|---:|---:|---:|
| Phase 0 Baseline vs. Fairy-SF `d4` (`150 ms`) | 20 | `11 / 9 / 0` | 77.5% | `+214.8 ± 116.5` | `2.56M` |
| Phase 0 Baseline vs. Fairy-SF `d6` (`150 ms`) | 20 | `5 / 10 / 5` | 50.0% | `0.0 ± 111.3` | `2.62M` |
| Phase 0 Baseline vs. Fairy-SF `200 ms` (1t) | 20 | `3 / 2 / 15` | 20.0% | `-240.8 ± 228.8` | `2.61M` |
| **Phase 1 vs. Phase 0 Baseline** (`150 ms`) | 100 | **`68 / 29 / 3`** | **82.5%** | **`+269.4 ± 64.9`** | `3.86M` vs `3.22M` |
| **Phase 1 vs. Fairy-SF `d4`** (`150 ms`) | 20 | **`17 / 3 / 0`** | **92.5%** | `+436.4` | `3.66M` |
| **Phase 1 vs. Fairy-SF `200 ms`** (1t) | 20 | **`7 / 5 / 8`** | **47.5%** | **`-17.4 ± 139.0`** | `3.72M` vs `1.57M` |

## Roadmap

- [x] **Phase 0:** Frozen baseline, local 6×5 arena, tactics suite, Fairy-Stockfish 14 (`variants.ini`) benchmark verified
- [x] **Phase 1:** Zobrist hashing, 32 MB TT, pseudo-legal movegen, SEE, QSearch, check extensions, killers / continuation history / history gravity
- [ ] **Phase 2:** PVS, Aspiration Windows, IIR, `improving`, NMP, LMR, RFP, Singular Extensions
- [ ] **Phase 3:** Incremental tapered MG/EG eval, 6×5 passed pawns / mobility / king-zone attack / mop-up, 80-ply scaling, Correction History, repetition & dynamic contempt via `history`, self-play Texel tuning
- [ ] **Phase 4:** 32-bit bitboards (`uint32_t`), Lazy SMP multi-threading, instant forced replies, pondering
- [ ] **Phase 5:** 3/4-piece retrograde endgame tablebases, self-distilled sharp opening book, final tournament sign-off

# DEVLOG — Engineering History, Optimizations & Bug Log

Chronological record of every phase, optimization, A/B experiment, bug discovered, and bug introduced in `chessBotPro` (6×5 Gardner Minichess).  
**See [`AGENTS.md`](AGENTS.md) for the rule requiring every agent to keep this file updated.**

---

## Quick Status Summary (as of `234ff52`)

- **Current repo state:** Phase 2 & 3 code committed (`d53a1e2`) + `.env` loader (`234ff52`), **but `e:\chessBotPro\engine.exe` is still the Phase 1.6 binary (`185,276` bytes).**
- **Current bugs open:** 6 documented issues in [Phase 2 & 3](#phase-2--3--tier-2-pruning-tier-3-eval--env-loader-d53a1e2-234ff52) — most critically, `is_repetition()` early-returns `0` and walks into mate-in-1, and `main.cpp` throws on non-startpos `hist` tokens.
- **Best verified deployable binary right now:** `scratch/engine_phase1.exe` (Phase 1.6, commit `adc5643`).

| Milestone | Commit | vs. Previous Phase | vs. Fairy-SF 14 (`200 ms`, 1t) | Solo `startpos` (`1000 ms`) |
|---|---|---|---:|---:|
| Phase 0 / Baseline MVP | `4dc46cf` | — | `3W / 2D / 15L` (`20.0%`, `-240.8 Elo`) | `d9` (`2.99M NPS`) |
| Phase 1 | `f3108b8` | `+269.4 ± 64.9 Elo` (`82.5%` vs Baseline) | `7W / 5D / 8L` (`47.5%`, `-17.4 Elo`) | `d11` (`3.27M NPS`) |
| Phase 1.5 | `e2be75b` | `+13.9 ± 46.5 Elo` (`52.0%` vs Phase 1) | `6W / 3D / 11L`* (`37.5%`, 20g) | `d11` (`2.54M NPS`) |
| Phase 1.6 | `adc5643` | `+34.9 ± 50.4 Elo` (`55.0%` vs Phase 1.5) | `35W / 24D / 41L`* (`47.0%`, 100g) / `47.5%` at `1000 ms` | `d11` (`3.74M NPS`) |
| Phase 2 & 3 *(audit only, bugs open)* | `d53a1e2` | `+107.5 ± 45.9 Elo` (`65.0%` vs Phase 1.6) | `6W / 3D / 11L` (`37.5%`, 20g — regressed) | `d15` (`1.48M NPS`) |

*\*Includes Fairy-Stockfish 14 internal EOF crash(es); clean 100g Phase 1.6 score was `33W / 24D / 41L` (`45.9%`).*

---

## Baseline MVP (`4dc46cf`) & Tournament Readiness Fixes (`077498a`)

### What Was Implemented
- Clean C++17 mailbox 6×5 Minichess engine (`types.hpp`, `board.cpp`, `movegen.cpp`, `eval.cpp`, `search.cpp`, `main.cpp`): legal move generation, `make_move` / `unmake_move`, static material + PST eval, iterative deepening Negamax + alpha-beta + PV ordering, `--perft`.
- Stateless Python HTTPS referee client (`client.py`) polling `GET /turn` → `POST /move` with retries (`0.1 / 0.2 / 0.4 s`), `429` wait, `409 stale_turn` handling, and idempotent `pending` resend.

### What Was Wrong / Bugs Found
1. **`MAX_MOVES = 64` overflow crash (`types.hpp`):** A legal 6×5 position with promoted queens (`[".Q.BQ", "...Q.", "Q....", "...RQ", "..Q.N", ".K..k"]`) has **66 legal moves**, causing `MoveList::add` to throw `error Move list full` and crash `client.py`.
2. **Tight online timing buffer (`client.py`):** `budget_ms = max(50, time_left_ms - 400)` caused `p95 = 5.14 s` (6 timeout warnings in an online `5000 ms` game vs House `level3` due to `~210 ms` typical transit and a `~540 ms` spike on ply 20). On a `2000 ms` game vs House `level4`, moves hit `1.81 s` (`190 ms` margin).
3. **`engine.exe` was not compiled** on disk.
4. **No Quiescence Search / TT:** Large odd/even horizon score swings on `startpos` (`d8: -84` → `d9: +111` → `d10: -104`).
5. **`client.py` `400`/`422` crash:** Raised `HTTPError` and exited without printing referee JSON error details.
6. **No repetition avoidance & no minimum depth on `budget_ms == 0`.**

### How It Was Optimized / Fixed (`077498a`)
- Raised `MAX_MOVES` from `64` → `128` in `types.hpp`.
- Compiled `engine.exe` (`-O2 -std=c++17 -Wall -Wextra -Wpedantic`, 0 warnings).
- Widened reserve in `client.py` to `max(800, min(1250, time_limit_ms // 4))` with a `0 ms` floor.

### Bugs Introduced / Open Risks
- **`1000 ms` clock blind-move bug:** Flooring `reserve_ms` at `800 ms` caused `budget_ms = 0` on a `1000 ms` game vs House `level4` (Black); because `search.cpp` exited before `depth 1`, the engine played `legal.moves[0]` (`d6c4, e6d6, d6e6, ...`) every turn and lost. *(Fixed in Phase 1.)*

### Plain-English Example (Before → After)
- **66-move overflow crash:** On a legal board packed with promoted queens (`[".Q.BQ", "...Q.", "Q....", "...RQ", "..Q.N", ".K..k"]`), there are **66 legal moves**. *Before:* the move list only held 64, so the engine threw `error Move list full` and killed `client.py`. *After (`MAX_MOVES = 128`):* it returns `bestmove b6b4` cleanly.
- **Online timeout warning:** On a 5 s online game vs. House `level3`, stopping only `400 ms` early left too little cushion for `~210 ms` typical network lag plus a `~540 ms` spike on ply 20, so the move arrived at `5.14 s` (triggering 6 warnings in the UI). *After widening the reserve:* 2 s games finished at `p95 = 1.42 s` with `0` warnings, `0` timeouts, and `12/12` on the official Readiness Check.
- **1 s clock side effect (`077498a`):** Flooring the reserve at `800 ms` left `budget_ms = 0` on a `1000 ms` game vs. House `level4` (Black), so the engine skipped `depth 1` and blindly played `legal.moves[0]` (`d6c4, e6d6, d6e6, ...`) every turn and lost.

### Verification & Benchmark Numbers
- `perft 1–5`: `7 / 49 / 450 / 4168 / 45513` (depth 5 in `~2.1–3.0 ms`).
- 66-move position: `bestmove b6b4 depth 1 nodes 67 score 99999`.
- Online sandbox: beat House `level3` (5 s, White) and House `level4` (2 s, both White `27 plies` & Black `28 plies`, `0 / 0 / 0` after reserve fix, `p95 = 1.42 s` at 2 s).
- Official online **Readiness Check**: **`passed` (`12/12 ok`)**.

---

## Phase 0 — Baseline Freeze, Local Arena & Fairy-Stockfish Setup

### What Was Implemented
- Froze baseline binary to `engine_baseline.exe` (in external scratch).
- Set up **Fairy-Stockfish 14** (`x86-64-bmi2`) with `scratch/variants.ini` (`maxRank = 6`, `maxFile = 5`, `startFen = kqbnr/ppppp/5/5/PPPPP/RNBQK w - - 0 1`, `doubleStep = false`, `castling = false`, `promotionPieceTypes = q`, `nFoldRule = 0`).
- Built `scratch/arena.py`: independent Python 6×5 Minichess referee (`perft 1–4 == 7 / 49 / 450 / 4168`) supporting custom `go` protocol and UCI engines, paired alternating-side standard + random 2-ply openings, exact 80-ply draw and no-repetition rules.
- Built `scratch/tactics_suite.py`: 12 automated tactical & edge-case checks.

### What Was Wrong / Bugs Found
- Windows sandbox blocks relocating `fairy-stockfish_x86-64-bmi2.exe` (`Illegal System DLL Relocation`); Fairy-Stockfish runs cleanly outside the sandbox.

### Plain-English Example (Before → After)
- **No blind rule guesses:** *Before Phase 0,* there was no automated referee or strong sparring partner, so a subtle promotion/draw rule mismatch or weak "optimization" could sneak by unnoticed. *After:* Fairy-Stockfish 14 with `scratch/variants.ini` matched exact `go perft 5 == 45513`, `scratch/arena.py` cross-checked every move independently, and we got a real yardstick — showing the Baseline MVP only scored `20.0%` (`3W / 2D / 15L`) against equal-time `200 ms` Fairy-SF 14.

### Verification & Benchmark Numbers
- Fairy-Stockfish 14 `go perft 5` with `variants.ini`: **`Nodes searched: 45513`** (100% rule alignment).
- `arena.py --self-perft 4`: `7 / 49 / 450 / 4168`.
- `tactics_suite.py` (Baseline): `12/12 passed` (`startpos 200 ms: d8 -84 / 3.02M NPS`, `1000 ms: d9 +111 / 2.99M NPS`).
- Baseline self-match (`20g`, `100 ms`): `5W / 11D / 4L` (`52.5%`, `+17.4 ± 105.2 Elo`), `0` illegal / crash / timeout.
- **Phase 0 Fairy-Stockfish 14 Gauntlet (`20g` each):**
  - vs. Fairy-SF `d4` (`150 ms`): `11W / 9D / 0L` (**`77.5%`**, `+214.8 ± 116.5 Elo`, `2.56M NPS`).
  - vs. Fairy-SF `d6` (`150 ms`): `5W / 10D / 5L` (**`50.0%`**, `0.0 ± 111.3 Elo`, `2.62M NPS`).
  - vs. Fairy-SF `200 ms` (1t, equal time): `3W / 2D / 15L` (**`20.0%`**, `-240.8 ± 228.8 Elo`, `2.61M` vs `1.32M NPS`).

---

## Phase 1 — Zobrist TT, QSearch, SEE, Pseudo-Legal Movegen & Move Ordering (`f3108b8`)

### What Was Implemented
- **`types.hpp`:** Added `MAX_PLY = 128`, `MATE_THRESHOLD = MATE_SCORE - 1000`, and `hash` / `pawn_hash` on `Board` and `Undo`.
- **`board.hpp` / `board.cpp`:** Deterministic 64-bit SplitMix64 Zobrist tables (`piece[13][30]`, `side`), incremental $O(1)$ updates in `make_move`, exact restore in `unmake_move`.
- **`movegen.hpp` / `movegen.cpp`:** Templated pseudo-legal move generator, capture/promotion generator for QSearch, and strict `is_pseudo_legal()` validator for TT moves.
- **`eval.hpp` / `eval.cpp`:** Exact Static Exchange Evaluation (`see()`) simulating full recapture chains including x-rays and promotion captures on a 30-byte board copy.
- **`search.hpp` / `search.cpp`:**
  - Persistent `32 MB` Transposition Table (16-byte entries, mate-score normalization, ply-80 GHI guard — never stores/probes non-mate bounds when `ply + depth >= DRAW_PLY`, checks `ply + remaining <= DRAW_PLY` for mate bounds).
  - Quiescence Search (stand-pat, delta pruning `+200`, `SEE < 0` capture pruning, full evasions when in check, respects ply 80).
  - Check extensions (capped at `8` per branch).
  - Move ordering stack: `TT` → `PV` → `Promotions` → `Good Captures (SEE ≥ 0, MVV-LVA)` → `2 Killers/ply` → `1-ply Continuation History` → `Main History (with History Gravity + malus)` → `Losing Captures (SEE < 0)`.
  - Guaranteed minimum `depth 1` even when `budget_ms == 0` + final root legality verification.
- **`main.cpp`:** Heap-allocated `Searcher` (`std::make_unique`) + `--test-phase1` internal unit-test suite.
- **`client.py`:** Reserve changed to `max(450, min(1250, time_limit_ms // 3))` so `1000 ms` clocks still search (`~350 ms`).

### What Was Wrong / Bugs Found
- Fixed the `1000 ms` `budget = 0` blind-move bug from `077498a`.
- Eliminated `startpos` odd/even depth score swings (`-84 / +111 / -104` → `+17 / +16`).
- Minor unused variable `(void)target_promo_row;` left in `eval.cpp` (cleaned in Phase 1.5).
- Discovered an internal Fairy-Stockfish 14 EOF crash on game 2 ply 24 of fixed-depth `d6` runs with `variants.ini`.

### Bugs Introduced / Open Risks
- `cont_history` relied solely on history gravity without per-turn aging (fixed in Phase 1.5).
- `client.py` still exited on `400`/`422` without logging JSON details (fixed in Phase 1.5).

### Plain-English Example (Before → After)
- **Horizon effect & memory:** *Before Phase 1,* the engine stopped searching at a hard depth limit even in the middle of a capture sequence and forgot every board it had already analyzed. From the starting position, its score bounced wildly depending on who got the "last free capture" (`d8: -84` → `d9: +111` → `d10: -104`). *After QSearch + Zobrist TT + SEE + move ordering + check extensions:* scores settled (`d9: +17` → `d11: +16`), check-evasion mate dropped from `74.7 ms` → `5.1 ms`, promotion mates dropped to `14.5–22.6 ms`, and `budget_ms = 0` now still runs `depth 1` (`b1c3`, `+55`) instead of blindly playing `legal.moves[0]`. Against equal-time `200 ms` Fairy-SF 14, score jumped from `20.0%` → `47.5%`.

### Verification & Benchmark Numbers
- Build (`-O2 -std=c++17 -Wall -Wextra -Wpedantic`): **0 warnings**.
- `perft 1–5`: `7 / 49 / 450 / 4168 / 45513` (depth 5 in `1.84 ms`).
- `--test-phase1`: **5/5 passed** (Zobrist/qmovegen across 4,675 nodes, `is_pseudo_legal`, SEE `PxQ=800 / RxR=0 / QxP=-800 / xray=500 / promo=400`, TT ply-80 GHI, TT mate score stability).
- `tactics_suite.py`: **12/12 passed** (`startpos 200 ms: d9 +17 / 2.81M NPS`, `1000 ms: d11 +16 / 3.27M NPS`, promo mates found in `14.5–22.6 ms`, check evasion mate `74.7 → 5.1 ms`).
- **Phase 1 vs. Baseline (`100g`, `150 ms`):** **`68W / 29D / 3L` (`82.5%`, `+269.4 ± 64.9 Elo`)**, `3.86M` vs `3.22M NPS`, `0` illegal/crash/timeout.
- **Fairy-SF 14 Gauntlet (`20g` each):**
  - vs. Fairy-SF `d4` (`150 ms`): **`17W / 3D / 0L` (`92.5%`, `+436.4 Elo`)**.
  - vs. Fairy-SF `200 ms` (1t): **`7W / 5D / 8L` (`47.5%`, `-17.4 ± 139.0 Elo`)** — **`+223 Elo` jump in one phase**.

---

## Phase 1.5 — 2-Slot TT, Staged TT Move, QSearch TT, Capture History & Parallel Harness (`e2be75b`)

### What Was Implemented
- Moved & upgraded test harness in tracked `scratch/` folder (`.gitignore` updated to track `arena.py`, `tactics_suite.py`, `variants.ini`, `engine_phase1.exe` while ignoring Fairy-SF & dumps):
  - `scratch/arena.py`: `--concurrency N` (cut 100g runtime from `11m15s` → `2m36s`), UCI auto-respawn on unexpected EOF, `--dump-games <path>`.
  - `scratch/tactics_suite.py`: expanded 12 → **17 tests** (added `zugzwang_kp_endgame`, `promotion_race`, `fork_win_material`, `avoid_hanging_queen`, `mate_in_4_white`).
- **`search.hpp` / `search.cpp`:**
  - 2-slot bucketed TT (32 MB: `[0]` depth-preferred, `[1]` always-replace).
  - Staged TT move tried *before* `generate_pseudo_legal_moves` and `see()`.
  - Ply-80 GHI-safe TT probe/store inside `qsearch()` (`depth = 0`).
  - Capture history (`cap_history[13][30][7]`) with gravity + malus; aged `cont_history` and `cap_history` (`/= 2`) per search.
- **`eval.cpp`:** Removed unused `target_promo_row`; added exact early-exit (`if (gain[d] <= -gain[d - 1]) break;`) inside `see()`.
- **`client.py`:** Non-fatal JSON error logging on `400`/`422` (keeps polling; still exits on `401`).
- Build upgraded to **`-O3 -march=native`**.

### What Was Wrong / Bugs Found
- Caught a subtle math trap before shipping: standard CPW `if (max(-gain[d-1], gain[d]) < 0) break;` breaks **exact** `see()` values (would return `900` instead of `800` on `PxQ`); replaced with exact `gain[d] <= -gain[d - 1]`.
- Fixed two initial test-position bugs in `tactics_suite.py` (`avoid_hanging_queen` rank comment, `fork_win_material` White king on `e`-file/insufficient `K+N vs K` draw).

### Bugs Introduced / Open Risks
- Solo `startpos` NPS dipped from `3.27M` → `2.54M` (random 32 MB RAM fetches in 2-slot TT + QSearch TT). *(Fixed in Phase 1.6.)*

### Plain-English Example (Before → After)
- **Faster testing, resilience & exact SEE:** *Before Phase 1.5,* a 100-game A/B test took `11m15s` serially, a single Fairy-Stockfish EOF crash killed the entire gauntlet, `client.py` died on `400`/`422` without printing the referee's JSON reason, and every node generated *all* legal moves and ran `see()` even when the TT hash move cut off immediately. *After:* `--concurrency 6` cut 100 games to `2m36s`, UCI auto-respawn recovered through Fairy-SF EOFs, `client.py` logs `400`/`422` errors and keeps polling, and trying the TT move first skips movegen on instant cutoffs.
- **Exact SEE trap avoided:** A textbook shortcut (`max(-gain[d-1], gain[d]) < 0`) would have mis-scored `PxQ` defended by a rook as `900` instead of `800`; using exact `gain[d] <= -gain[d - 1]` kept exact exchange values intact.

### Verification & Benchmark Numbers
- Build (`-O3 -march=native`), `perft 1–5`, `--test-phase1` (`5/5`), `tactics_suite.py` (`17/17`), `client.py` `400/422/401` mock test: **all passed**.
- **Phase 1.5 vs. Phase 1 (`100g`, `150 ms`, `c=6`):** **`25W / 54D / 21L` (`52.0%`, `+13.9 ± 46.5 Elo`)**, `avg_depth 8.49` vs `8.42`, `2.61M` vs `2.50M NPS`.
- **Fairy-SF 14 Gauntlet:** `n20k` = **`7W / 10D / 3L` (`60.0%`, `+70.4 ± 111.7 Elo`)**; `200 ms` (`20g`, `c=4`) = `6W / 3D / 11L` (`37.5%`, within noise; 1 FS crash after respawn retry).

---

## Phase 1.6 — 4-Slot 64B TT + Prefetch, Lazy SEE, MDP & Countermove/Follow-Up History (`adc5643`, `a30fd36`)

### What Was Implemented / Optimized
- **`eval.hpp` / `eval.cpp`:** Added $O(1)$ lazy **`see_ge(b, m, threshold)`** fast-path (guarded when target is on the opponent's promotion rank so enemy pawn promo recaptures still fall back to full `see()`).
- **`search.hpp` / `search.cpp`:**
  - **4-slot `alignas(64)` cache-line TT** (32 MB, 64-byte buckets, `depth - 8 * age_diff` eviction) + `__builtin_prefetch` immediately after `make_move`.
  - **Mate Distance Pruning (MDP)** at non-root nodes (`mate_in_4_white`: `872 → 135` nodes).
  - **Countermove table** (`countermoves[30][30]`, ordered at `825,000`) + **2-ply Follow-Up History** (`followup_history[13][30][13][30]`, with gravity + malus + aging).
  - **Partial-iteration root best-move recovery** + **only-move instant exit** (`legal.count == 1`).
- **`main.cpp`:** Added `see_ge` assertions to `--test-phase1`.
- **`a30fd36`:** Added `.env` to `.gitignore` and recorded extended Fairy-SF 14 benchmarks in `README.md`.

### A/B Experiment Decisions (`100g` each, `150 ms`, `c=6`)
| Experiment | Score (W / D / L) | % | Elo Diff | Decision |
|---|---|---:|---:|---|
| `Phase 1.6 (QS_TT=1)` vs. `Phase 1.5` | `32 / 46 / 22` | **55.0%** | `+34.9 ± 50.4` | **Kept** (`+47%` solo NPS: `2.54M → 3.74M`) |
| `QS_TT=0` vs. `QS_TT=1` | `22 / 53 / 25` | 48.5% | `-10.4 ± 47.0` | **Kept QSearch TT ON** (zero NPS penalty with 64B buckets) |
| `Pawn-to-5th Ext ON` vs. `OFF` | `19 / 50 / 31` | 44.0% | `-41.9 ± 48.5` | **Dropped** (cost `-0.40` avg depth on 6×5) |

### What Was Wrong / Bugs Found (120-Game Post-Mortem vs. Fairy-SF 14)
Analyzed all 120 dumped games (`100g @ 200 ms` + `20g @ 1000 ms`):
- **Strong as Black (`29W / 8D / 23L`, `55.0%`), weak as White (`13W / 21D / 26L`, `39.2%`).**
- **Root cause #1 — Blown winning White games into 80-ply draws:** `14/20` White 80-ply draws had `>=3x` repeated boards; in `8` of them White was up `+2.0` to `+9.0` (including `K+Q vs k` drifting aimlessly and `+6.0` repeating `c6c3 / c3c6` 6 times) due to missing repetition avoidance, endgame mop-up, and tablebases.
- **Root cause #2 — `b2b3` PST obsession:** Hand-written PST strongly favored `b2b3` (`11/26` White losses), walking into Black's `c5c4 → c4xb3` / `d5d4` attack.
- **Root cause #3 — Late-game depth gap:** Average White loss occurred at ply 52 where Fairy-SF's pruning searched deeper.

### Bugs Introduced / Open Risks
- None introduced (`0` illegal / crash / timeout across all 440+ games).

### Plain-English Example (Before → After)
- **Cache speed, MDP & A/B discipline:** *Before Phase 1.6,* 2-slot 32-byte TT buckets hurt solo speed (`3.27M → 2.54M NPS`), once a mate was already found the engine still wasted nodes hunting for slower mates, and simple captures like `PxQ` ran the full recapture chain. *After* 4-slot 64-byte cache-line buckets + prefetch + lazy `see_ge()` + Mate Distance Pruning + countermove/2-ply history: solo NPS jumped `+47%` (`2.54M → 3.74M`), `mate_in_4_white` dropped **6×** (`872` → `135` nodes), and `zugzwang_kp_endgame` hit `d13` in `32.6 ms` (was `d12` in `55.4 ms`). Meanwhile, A/B testing proved the Pawn-to-5th extension actually *lost* `-41.9 Elo` (`-0.40` depth), so we dropped it instead of keeping it on intuition.
- **120-game White post-mortem:** White blew 8 winning games into 80-ply draws — including a `K+Q vs k` endgame drifting aimlessly to ply 80 and a `+6.0` position repeating `c6c3 / c3c6` six times — and played `b2b3` in `11/26` White losses right into Black's `c5c4 → c4xb3` / `d5d4` attack.

### Verification & Benchmark Numbers
- Build (`-O3 -march=native`): **0 warnings**; `perft 1–5` exact; `--test-phase1` **5/5**; `tactics_suite.py` **17/17**.
- `startpos`: `200 ms = d9 / 3.49M NPS`, `1000 ms = d11 / 3.74M NPS`.
- Fairy-SF 14 (`200 ms`, `20g`, `c=2`): `9W / 4D / 7L` (`55.0%`, `+34.9 ± 144.8 Elo`).
- Fairy-SF 14 (`200 ms`, `100g`, `c=4`): `35W / 24D / 41L` (`47.0%`, `-20.9 ± 60.0 Elo`; clean excluding 2 FS crashes: `33W / 24D / 41L` = `45.9%`).
- Fairy-SF 14 (`1000 ms`, `20g`, `c=4`): `7W / 5D / 8L` (`47.5%`, `-17.4 ± 139.0 Elo`; clean excluding 1 FS crash: `6W / 5D / 8L` = `44.7%`).

---

## Phase 2 & 3 — Tier 2 Pruning, Tier 3 Eval & `.env` Loader (`d53a1e2`, `234ff52`)

### What Was Implemented (`d53a1e2` by teammate; `234ff52` `.env` loader)
- **Phase 2 Search (`search.hpp` / `search.cpp`):** PVS (null-window + re-search), Aspiration Windows (`±50` from depth 4), IIR (`depth >= 4`, no TT move), `improving` flag, RFP, NMP (`R = 2`, non-pawn check), LMR (`log` formula modulated by `improving` & history), Singular Extensions (`depth >= 7`, exclusion search).
- **Phase 3 Eval (`types.hpp`, `board.cpp`, `eval.hpp` / `eval.cpp`):** Incremental tapered MG/EG scores & phase in `make_move`/`unmake_move`, passed pawns, mobility, `EDGE_SQUEEZE`, nonlinear king-zone attack bonus, MG pawn shield / open-file penalties, EG mop-up, 80-ply horizon scaling, Correction History (`(pawn_hash, side)` residual table), `#ifdef USE_TEXEL_WEIGHTS` hook.
- **Repetition & History (`search.cpp`, `main.cpp`, `client.py`):** `is_repetition()` + `contempt` (`0..20`), `hist` token parsing in `main.cpp`, `_format_history_tokens()` in `client.py`, `--test-phase3` in `main.cpp`.
- **Client (`234ff52`):** `load_dotenv()` reading `.env` in `client.py`.

### Bugs Introduced / Open Risks *(ALL CURRENTLY OPEN — sent to teammate)*
1. **[CRITICAL] `is_repetition()` early-returns `0` draw and walks straight into mate-in-1** (`search.cpp:360-367`):
   - 6×5 Minichess has **NO repetition draw rule**. Returning `draw_score(b)` (`0` when behind) without searching the child causes the bot to prefer a blunder that repeats a position over a real defense.
   - **Reproduced live:** On `k..../...R./....p/..Q../...../....K` (Black to move, ply 31), passing post-`e4e3` in `hist` made the engine play **`bestmove e4e3 depth 49 score 0`**, walking straight into **`c3c6#` (mate-in-1)** instead of `a6b6`. Also fires inside the search tree via `rep_stack` even when `hist` is empty.
2. **[CRITICAL] `main.cpp` throws on non-standard `history` tokens** (`main.cpp:285-315`):
   - `go <board> 2 31 200 hist a6b6` prints `error Invalid history move token` and crashes `client.py`. Needs graceful fallback (clear `hist_hashes` and still search).
3. **[CRITICAL] `e:\chessBotPro\engine.exe` was never recompiled** after `d53a1e2` (still matches Phase 1.6 `185,276` bytes).
4. **[HIGH] Over-aggressive RFP & missing `!is_pv` guards** (`search.cpp:417-447`):
   - Neither RFP nor NMP checks `!is_pv` (`beta - alpha == 1`).
   - RFP prunes up to `depth <= 5` (plan specified conservative `depth <= 2` on 6×5).
   - NMP checks `b.ply + 1 < DRAW_PLY` instead of `b.ply + depth < DRAW_PLY`.
5. **[MEDIUM] Aspiration fail-low + partial-iteration recovery bug** (`search.cpp:676-683`):
   - Can adopt a fail-low upper-bound move from an aborted aspiration search; must guard recovery with `root_best_score > alpha`.
6. **[MEDIUM] Incomplete / rough Phase 3 items:**
   - **Texel tuning not run:** `scratch/texel_weights.hpp` does not exist; weights are still hand-guessed (White still plays `b2b3` at depth 15).
   - **80-ply scaling cliff:** `eval.cpp:310-313` dampens only when `abs(score) < 550`, causing a sharp discontinuity at `±550`.
   - **Double-counted edge penalty:** `EDGE_SQUEEZE` (`eval.cpp:242-245`) stacks on top of PST edge penalties.
   - **Staged Phase 2 A/B testing skipped** (all Phase 2 + 3 landed in one commit `d53a1e2`), and `scratch/arena.py` does not yet pass `hist`.
   - **NPS drop (`3.74M → 1.48M`, `-60%`):** Mailbox ray-tracing in `evaluate()` cut raw speed sharply (to be recovered by Phase 4 32-bit bitboards).

### Plain-English Example (Before → After)
- **Huge depth jump vs. walking into mate-in-1:** *Before Phase 2 & 3,* Phase 1.6 searched `startpos` to `d11` (`1000 ms`) with no pruning or positional eval. *After,* Phase 2+3 jumped **`+4` plies** to `d15` (`avg_depth 12.73` vs `8.75`) and crushed Phase 1.6 `65.0%` (`0` White losses: `27W / 23D / 0L`). **However**, because `is_repetition()` returns `0` immediately without searching (treating a repeat as a fake draw), on `k..../...R./....p/..Q../...../....K` when `hist` includes the post-`e4e3` board, Black thinks `e4e3` scores `0` and plays **`bestmove e4e3 depth 49 score 0` — walking straight into `c3c6#` mate-in-1** instead of playing `a6b6`. On top of that, sending a partial history like `go <board> 2 31 200 hist a6b6` throws `error Invalid history move token` and crashes `client.py`, and Fairy-SF `200 ms` regressed to `37.5%`.

### Verification & Benchmark Numbers *(compiled to external scratch; repo binary untouched)*
- Build (`-O3 -march=native -Wall -Wextra -Wpedantic`): **0 warnings**.
- `perft 1–5`: `7 / 49 / 450 / 4168 / 45513` (depth 5 in `2.29 ms`).
- `--test-phase1`: **5/5 passed** | `--test-phase3`: **3/3 passed** | `tactics_suite.py`: **17/17 passed** | `client.py` `py_compile`: clean.
- `startpos`: `200 ms = d12 / 1.57M NPS`, `1000 ms = d15 / 1.48M NPS` (**`+4` plies**, `-60%` raw NPS).
- **Phase 2+3 vs. Phase 1.6 (`100g`, `150 ms`, `c=6`):** **`38W / 54D / 8L` (`65.0%`, `+107.5 ± 45.9 Elo`)**, White `27W/23D/0L`, Black `11W/31D/8L`, `avg_depth 12.73` vs `8.75`, `1.80M` vs `3.25M NPS`, `0` illegal/crash/timeout.
- **Phase 2+3 vs. Fairy-SF 14 (`20g`, `200 ms`, 1t, `c=4`):** **`6W / 3D / 11L` (`37.5%`, `-88.7 ± 155.7 Elo`)** — regressed vs. Phase 1.6 (`47.0%` 100g / `55.0%` 20g).

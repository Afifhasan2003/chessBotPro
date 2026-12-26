"""Keep one C++ Minichess engine connected to the tournament referee."""

import os
from pathlib import Path
import re
import subprocess
import sys
import time

import requests


ENGINE = Path(__file__).resolve().with_name("engine.exe" if os.name == "nt" else "engine")
BESTMOVE = re.compile(r"bestmove ([a-e][1-6][a-e][1-6]) depth (\d+) nodes (\d+) score (-?\d+)")
BACKOFF = (0.1, 0.2, 0.4)


def request(session, method, url, body=None):
    """A retry must preserve the original move and turn ID."""
    failures = 0
    while True:
        try:
            response = session.request(method, url, json=body, timeout=(2, 3))
        except requests.RequestException:
            if failures == len(BACKOFF):
                raise
        else:
            if response.status_code == 429:
                data = response.json()
                delay = data.get("error", {}).get("retry_after_ms", data.get("retry_after_ms", 200))
                time.sleep(delay / 1000.0)
                continue
            if response.status_code < 500 or failures == len(BACKOFF):
                return response
        time.sleep(BACKOFF[failures])
        failures += 1


def _format_history_tokens(history):
    tokens = []
    for item in history or []:
        if isinstance(item, dict):
            if "board" in item:
                b = item["board"]
                tok = "".join(b) if isinstance(b, list) else str(b)
                if len(tok) == 30:
                    tokens.append(tok)
            elif "move" in item and isinstance(item["move"], str) and len(item["move"]) == 4:
                tokens.append(item["move"])
        elif isinstance(item, str) and len(item) in (4, 30):
            tokens.append(item)
    return tokens


def choose_move(engine, turn):
    rows = turn["board"]
    if len(rows) != 6 or any(not re.fullmatch(r"[.pnbrqkPNBRQK]{5}", row) for row in rows):
        raise ValueError("Expected six Minichess rows of five squares")
    board = "".join(rows)
    reserve_ms = max(450, min(1250, turn.get("time_limit_ms", 5000) // 3))
    budget_ms = max(0, turn["time_left_ms"] - reserve_ms)
    hist_tokens = _format_history_tokens(turn.get("history"))
    cmd = f"go {board} {turn['you']} {turn['ply']} {budget_ms}"
    if hist_tokens:
        cmd += " hist " + " ".join(hist_tokens)
    engine.stdin.write(cmd + "\n")
    engine.stdin.flush()
    line = engine.stdout.readline().strip()
    match = BESTMOVE.fullmatch(line)
    if not match:
        raise RuntimeError(f"Expected a legal engine move, received {line!r}")
    move, depth, nodes, score = match.groups()
    return {
        "turn_id": turn["turn_id"],
        "move": move,
        "info": {"depth": int(depth), "nodes": int(nodes), "score": int(score)},
    }


def play(session, url, engine):
    # Reuse the answer if polling returns a turn whose POST response was lost.
    pending = None
    while True:
        try:
            response = request(session, "GET", url + "/turn")
            response.raise_for_status()
            turn = response.json()
            if turn["status"] != "your_turn":
                time.sleep(turn.get("retry_after_ms", 1000) / 1000.0)
                continue
            if pending is None or pending["turn_id"] != turn["turn_id"]:
                pending = choose_move(engine, turn)
            response = request(session, "POST", url + "/move", pending)
            if response.status_code == 409:
                continue
            if response.status_code in (400, 422):
                try:
                    err = response.json().get("error", {})
                    detail = f"{err.get('code', '')}: {err.get('message', '')}".strip(": ")
                except ValueError:
                    detail = response.text.strip()
                print(
                    f"Move rejected ({response.status_code}): {detail or 'unknown error'}",
                    file=sys.stderr,
                    flush=True,
                )
                pending = None
                continue
            response.raise_for_status()
            result = response.json()
            if result.get("result") is not None:
                print("Game ended", result["result"], result.get("reason", ""), flush=True)
        except requests.RequestException as exc:
            if exc.response is not None and exc.response.status_code < 500:
                raise
            print(f"Referee unavailable ({exc}), resuming polling", file=sys.stderr)
            time.sleep(1)


def load_dotenv(path: Path):
    if not path.is_file():
        return
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("export "):
            line = line[7:].lstrip()
        if "=" not in line:
            continue
        key, value = line.split("=", 1)
        key = key.strip()
        value = value.strip()
        if not key:
            continue
        if len(value) >= 2 and value[0] == value[-1] and value[0] in ('"', "'"):
            value = value[1:-1]
        os.environ.setdefault(key, value)


def main():
    load_dotenv(Path(__file__).resolve().with_name(".env"))
    url = os.getenv("REFEREE_URL", "http://localhost:7070/api/v1").rstrip("/")
    token = os.getenv("REFEREE_TOKEN", "local")
    print(f"Polling referee at {url}", flush=True)
    with requests.Session() as session, subprocess.Popen(
        [str(ENGINE)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1
    ) as engine:
        session.headers["Authorization"] = f"Bearer {token}"
        play(session, url, engine)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
    except (OSError, ValueError, RuntimeError, requests.RequestException) as exc:
        sys.exit(str(exc))

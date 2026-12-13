# /// script
# requires-python = ">=3.12"
# dependencies = []
# ///
"""Census of multi-agent orchestration, tool batching, and subagent execution in Claude Code transcripts."""

import argparse
import json
import math
import re
import statistics
from collections import Counter
from datetime import UTC, datetime
from pathlib import Path
from typing import Any

ROOT = Path.home() / ".claude" / "projects"
AGY_ROOTS = [
    Path.home() / ".gemini" / "antigravity" / "brain",
    Path.home() / ".gemini" / "antigravity-cli" / "brain",
    Path.home() / ".gemini" / "antigravity-acp" / "brain",
]
DENIAL = re.compile(
    r"^(?:PreToolUse|PostToolUse):?[\w|]* hook error: \[([^\]]+)\]: ?(.*)", re.DOTALL
)
MODEL_TIERS = ("haiku", "sonnet", "opus", "fable")
HEADLINE = [
    ("files", ("window", "files")),
    ("parent spawn msgs", ("spawns", "parent", "messages")),
    ("parent parallel msg share", ("spawns", "parent", "parallel_message_share")),
    ("parent parallel call share", ("spawns", "parent", "parallel_call_share")),
    ("background spawn share", ("spawns", "parent", "background_share")),
    ("subagent runs", ("tasks", "subagent", "n")),
    ("subagent median duration s", ("tasks", "subagent", "median_s")),
    ("subagent p90 duration s", ("tasks", "subagent", "p90_s")),
    ("subagent median turns", ("tasks", "subagent", "median_turns")),
    ("subagent p90 turns", ("tasks", "subagent", "p90_turns")),
    ("tools per turn mean", ("turns", "all", "tools_per_turn_mean")),
    ("single tool turn share", ("turns", "all", "single_tool_turn_share")),
    ("subagent hook denials", ("denials", "by_scope", "subagent")),
    ("main tasks completed share", ("tasks", "main", "completed_share")),
    ("subagent completed share", ("tasks", "subagent", "completed_share")),
]


def text_of(content: Any) -> str:
    if isinstance(content, str):
        return content
    if isinstance(content, list):
        return "\n".join(
            b.get("text", "")
            for b in content
            if isinstance(b, dict) and b.get("type") == "text"
        )
    return ""


def ts(row: dict[str, Any]) -> datetime | None:
    try:
        return datetime.fromisoformat(row["timestamp"])
    except (KeyError, AttributeError, ValueError):
        return None


def in_window(row: dict[str, Any], since: str, until: str) -> bool:
    stamp = (row.get("timestamp") or "")[:10]
    return bool(stamp) and since <= stamp <= until


def hook_of(command: str) -> str:
    tokens = command.strip().split()
    if not tokens:
        return "?"
    m = re.search(r"([\w.-]+)\.sh\b", command)
    if m:
        return m.group(1)
    first = tokens[0].strip("\"'")
    return Path(first).name or "?"


def model_tier(model: str | None) -> str:
    if not model:
        return "unknown"
    low = model.lower()
    if low == "<synthetic>":
        return "synthetic"
    for tier in MODEL_TIERS:
        if tier in low:
            return tier
    return "other"


def is_truthy_flag(val: Any) -> bool:
    if isinstance(val, bool):
        return val
    if isinstance(val, (int, float)):
        return val != 0
    if isinstance(val, str):
        return val.strip().lower() in ("true", "1", "yes")
    return False


def is_prompt(row: dict[str, Any]) -> bool:
    if row.get("type") != "user" or row.get("isMeta") or row.get("isSidechain"):
        return False
    content = (row.get("message") or {}).get("content")
    if isinstance(content, list) and any(
        isinstance(b, dict) and b.get("type") == "tool_result" for b in content
    ):
        return False
    text = text_of(content).lstrip()
    return bool(text) and not text.startswith(
        ("<task-notification", "[Request interrupted", "<system-reminder")
    )


def percentile(values: list[float], q: float) -> float | None:
    if not values:
        return None
    s = sorted(values)
    if len(s) == 1:
        return s[0]
    pos = q * (len(s) - 1)
    lo = math.floor(pos)
    hi = math.ceil(pos)
    if lo == hi:
        return s[lo]
    frac = pos - lo
    return s[lo] * (1.0 - frac) + s[hi] * frac


def group_assistant_messages(rows: list[dict[str, Any]]) -> list[dict[str, Any]]:
    messages: list[dict[str, Any]] = []
    by_id: dict[str, dict[str, Any]] = {}
    for idx, row in enumerate(rows):
        if row.get("type") != "assistant":
            continue
        msg = row.get("message") or {}
        raw_id = msg.get("id")
        key = raw_id if isinstance(raw_id, str) and raw_id else f"__row_{idx}"
        entry = by_id.get(key)
        if entry is None:
            entry = {
                "id": key,
                "model": msg.get("model"),
                "blocks": [],
                "rows": [],
                "in_window": False,
            }
            by_id[key] = entry
            messages.append(entry)
        if msg.get("model"):
            entry["model"] = msg.get("model")
        entry["rows"].append(row)
        content = msg.get("content")
        if isinstance(content, list):
            entry["blocks"].extend(b for b in content if isinstance(b, dict))
    return messages


def scan(root: Path, since: str, until: str) -> dict[str, Any]:
    cutoff = datetime.fromisoformat(since).timestamp()
    files = (
        [p for p in root.rglob("*.jsonl") if p.stat().st_mtime >= cutoff]
        if root.exists()
        else []
    )

    spawns = {
        "parent": {
            "messages": 0,
            "parallel_messages": 0,
            "calls": 0,
            "parallel_calls": 0,
            "background_calls": 0,
            "requested_tiers": Counter(),
        },
        "all": {
            "messages": 0,
            "parallel_messages": 0,
            "calls": 0,
            "parallel_calls": 0,
            "background_calls": 0,
            "requested_tiers": Counter(),
        },
    }
    turns = {
        "all": {"assistant_turns": 0, "tool_turns": 0, "single_tool_turns": 0, "multi_tool_turns": 0, "tool_calls": 0},
        "main": {"assistant_turns": 0, "tool_turns": 0, "single_tool_turns": 0, "multi_tool_turns": 0, "tool_calls": 0},
        "subagent": {"assistant_turns": 0, "tool_turns": 0, "single_tool_turns": 0, "multi_tool_turns": 0, "tool_calls": 0},
    }
    model_counts = {
        "assistant_turns": Counter(),
        "tool_calls": Counter(),
        "subagent_runs": Counter(),
    }
    denials_by_scope = Counter({"main": 0, "subagent": 0})
    denials_by_hook = Counter()
    tasks_main: list[dict[str, Any]] = []
    tasks_subagent: list[dict[str, Any]] = []

    for f in files:
        scope = "subagent" if "subagents" in f.parts else "main"
        rows: list[dict[str, Any]] = []
        with f.open(errors="replace") as fh:
            for line in fh:
                try:
                    rows.append(json.loads(line))
                except json.JSONDecodeError:
                    pass

        merged = group_assistant_messages(rows)
        msg_by_key = {m["id"]: m for m in merged}
        uses: dict[str, dict[str, Any]] = {}
        subagent_models: Counter = Counter()

        for m in merged:
            row_in_win = any(in_window(r, since, until) for r in m["rows"])
            m["window"] = row_in_win
            tools = [b for b in m["blocks"] if b.get("type") == "tool_use"]
            for b in tools:
                tid = b.get("id")
                if tid:
                    uses[tid] = {
                        "tool": b.get("name"),
                        "window": row_in_win,
                        "scope": scope,
                    }
            if not row_in_win:
                continue

            tier = model_tier(m["model"])
            turns["all"]["assistant_turns"] += 1
            turns[scope]["assistant_turns"] += 1
            if tier != "synthetic":
                model_counts["assistant_turns"][tier] += 1
                if scope == "subagent" and tier != "unknown":
                    subagent_models[tier] += 1

            n_tools = len(tools)
            if n_tools > 0:
                turns["all"]["tool_turns"] += 1
                turns[scope]["tool_turns"] += 1
                turns["all"]["tool_calls"] += n_tools
                turns[scope]["tool_calls"] += n_tools
                if tier != "synthetic":
                    model_counts["tool_calls"][tier] += n_tools
                if n_tools == 1:
                    turns["all"]["single_tool_turns"] += 1
                    turns[scope]["single_tool_turns"] += 1
                else:
                    turns["all"]["multi_tool_turns"] += 1
                    turns[scope]["multi_tool_turns"] += 1

            spawn_blocks = [b for b in tools if b.get("name") in ("Agent", "Task")]
            if spawn_blocks:
                buckets = ["all"]
                if scope == "main":
                    buckets.append("parent")
                for bucket in buckets:
                    spawns[bucket]["messages"] += 1
                    spawns[bucket]["calls"] += len(spawn_blocks)
                    if len(spawn_blocks) > 1:
                        spawns[bucket]["parallel_messages"] += 1
                        spawns[bucket]["parallel_calls"] += len(spawn_blocks)
                    for sb in spawn_blocks:
                        inp = sb.get("input") or {}
                        if is_truthy_flag(inp.get("run_in_background")):
                            spawns[bucket]["background_calls"] += 1
                        req_model = inp.get("model")
                        req_tier = model_tier(req_model) if req_model else "unspecified"
                        spawns[bucket]["requested_tiers"][req_tier] += 1

        file_denials = 0
        for r in rows:
            msg = r.get("message") or {}
            if r.get("type") != "user" or not isinstance(msg.get("content"), list):
                continue
            for b in msg["content"]:
                if not (isinstance(b, dict) and b.get("type") == "tool_result"):
                    continue
                match = DENIAL.match(text_of(b.get("content")).strip())
                use = uses.get(b.get("tool_use_id") or "")
                if not match or not use or not use["window"]:
                    continue
                denials_by_scope[scope] += 1
                denials_by_hook[hook_of(match.group(1))] += 1
                file_denials += 1

        if scope == "subagent":
            stamps = [t for r in rows if in_window(r, since, until) and (t := ts(r))]
            if not stamps:
                continue
            window_msgs = [m for m in merged if m["window"]]
            last_msg = merged[-1] if merged else {"blocks": []}
            blocks = last_msg["blocks"]
            has_text = any(b.get("type") == "text" for b in blocks)
            has_tool = any(b.get("type") == "tool_use" for b in blocks)
            interrupted = any(
                r.get("type") == "user"
                and text_of((r.get("message") or {}).get("content")).startswith(
                    "[Request interrupted"
                )
                for r in rows
                if in_window(r, since, until)
            )
            outcome = (
                "interrupted"
                if interrupted
                else "completed"
                if (has_text and not has_tool)
                else "open"
            )
            dur_s = (max(stamps) - min(stamps)).total_seconds()
            primary_tier = (
                subagent_models.most_common(1)[0][0] if subagent_models else "unknown"
            )
            model_counts["subagent_runs"][primary_tier] += 1
            tasks_subagent.append(
                {
                    "seconds": dur_s,
                    "minutes": dur_s / 60.0,
                    "turns": len(window_msgs),
                    "outcome": outcome,
                    "denials": file_denials,
                    "tier": primary_tier,
                }
            )
            continue

        prompts = [
            i for i, r in enumerate(rows) if is_prompt(r) and in_window(r, since, until)
        ]
        for a, start in enumerate(prompts):
            end = prompts[a + 1] if a + 1 < len(prompts) else len(rows)
            span = rows[start:end]
            assistants = [r for r in span if r.get("type") == "assistant"]
            began = ts(rows[start])
            ended = ts(assistants[-1]) if assistants else None
            if not began or not ended:
                continue
            interrupted = any(
                r.get("type") == "user"
                and text_of((r.get("message") or {}).get("content")).startswith(
                    "[Request interrupted"
                )
                for r in span
            )
            last_msg_raw = assistants[-1].get("message") or {}
            last_key = last_msg_raw.get("id")
            if isinstance(last_key, str) and last_key in msg_by_key:
                last_blocks = msg_by_key[last_key]["blocks"]
            else:
                c = last_msg_raw.get("content")
                last_blocks = [b for b in (c or []) if isinstance(b, dict)] if isinstance(c, list) else []
            ended_in_text = any(b.get("type") == "text" for b in last_blocks) and not any(
                b.get("type") == "tool_use" for b in last_blocks
            )
            dur_s = (ended - began).total_seconds()
            tasks_main.append(
                {
                    "seconds": dur_s,
                    "minutes": dur_s / 60.0,
                    "outcome": "interrupted"
                    if interrupted
                    else "completed"
                    if ended_in_text
                    else "open",
                }
            )

    return {
        "files": len(files),
        "spawns": spawns,
        "turns": turns,
        "model_counts": model_counts,
        "denials_by_scope": denials_by_scope,
        "denials_by_hook": denials_by_hook,
        "tasks_main": tasks_main,
        "tasks_subagent": tasks_subagent,
    }


def summarize_spawns(raw: dict[str, Any]) -> dict[str, Any]:
    msgs = raw["messages"]
    calls = raw["calls"]
    return {
        "messages": msgs,
        "parallel_messages": raw["parallel_messages"],
        "parallel_message_share": round(raw["parallel_messages"] / msgs, 3) if msgs else None,
        "calls": calls,
        "parallel_calls": raw["parallel_calls"],
        "parallel_call_share": round(raw["parallel_calls"] / calls, 3) if calls else None,
        "background_calls": raw["background_calls"],
        "background_share": round(raw["background_calls"] / calls, 3) if calls else None,
        "requested_tiers": dict(raw["requested_tiers"].most_common()),
    }


def summarize_turns(raw: dict[str, int]) -> dict[str, Any]:
    at = raw["assistant_turns"]
    tt = raw["tool_turns"]
    tc = raw["tool_calls"]
    return {
        "assistant_turns": at,
        "tool_turns": tt,
        "single_tool_turns": raw["single_tool_turns"],
        "multi_tool_turns": raw["multi_tool_turns"],
        "tool_calls": tc,
        "tools_per_turn_mean": round(tc / tt, 3) if tt else None,
        "tools_per_assistant_turn_mean": round(tc / at, 3) if at else None,
        "single_tool_turn_share": round(raw["single_tool_turns"] / tt, 3) if tt else None,
    }


def summarize_model_tiers(counts: Counter) -> dict[str, Any]:
    total = sum(counts.values())
    tiers: dict[str, Any] = {}
    for tier in MODEL_TIERS:
        n = counts.get(tier, 0)
        tiers[tier] = {
            "count": n,
            "share": round(n / total, 3) if total else 0.0,
        }
    for extra in sorted(k for k in counts if k not in MODEL_TIERS):
        n = counts[extra]
        tiers[extra] = {
            "count": n,
            "share": round(n / total, 3) if total else 0.0,
        }
    return {"total": total, "tiers": tiers}


def decode_agy_arg(val: Any) -> Any:
    if isinstance(val, str):
        try:
            return json.loads(val)
        except json.JSONDecodeError:
            return val
    return val


def agy_spawn_count(tc: dict[str, Any]) -> int:
    name = tc.get("name") or tc.get("tool_name")
    if name == "invoke_subagent":
        return 1
    if name == "swarm":
        args = tc.get("args") or {}
        if not isinstance(args, dict):
            return 0
        if decode_agy_arg(args.get("action")) != "add":
            return 0
        tasks = decode_agy_arg(args.get("tasks"))
        if isinstance(tasks, list) and tasks:
            return len(tasks)
        n = decode_agy_arg(args.get("n"))
        if isinstance(n, int) and n > 1:
            return n
        return 1
    return 0


def agy_in_window(row: dict[str, Any], since: str, until: str) -> bool:
    stamp = (row.get("created_at") or row.get("timestamp") or "")[:10]
    return bool(stamp) and since <= stamp <= until


def scan_agy(roots: list[Path], since: str, until: str) -> dict[str, Any]:
    cutoff = datetime.fromisoformat(since).timestamp()
    files: list[Path] = []
    seen: set[Path] = set()
    for root in roots:
        if not root.exists():
            continue
        try:
            candidates = list(root.glob("*/.system_generated/logs/transcript.jsonl"))
        except OSError:
            continue
        for p in candidates:
            try:
                resolved = p.resolve()
                if resolved in seen:
                    continue
                if p.stat().st_mtime >= cutoff:
                    seen.add(resolved)
                    files.append(p)
            except OSError:
                continue

    sessions = 0
    parent_sessions = 0
    subagent_sessions = 0
    subagent_spawns = 0
    spawn_messages = 0
    parallel_spawn_messages = 0
    parallel_spawns = 0
    assistant_turns = 0
    tool_turns = 0
    single_tool_turns = 0
    multi_tool_turns = 0
    tool_calls = 0
    models: Counter = Counter()

    for f in files:
        active = False
        has_user_input = False
        try:
            fh = f.open(errors="replace")
        except OSError:
            continue
        with fh:
            for line in fh:
                try:
                    row = json.loads(line)
                except json.JSONDecodeError:
                    continue
                if not isinstance(row, dict):
                    continue
                rtype = row.get("type")
                if rtype == "USER_INPUT":
                    has_user_input = True
                if rtype != "PLANNER_RESPONSE" or not agy_in_window(row, since, until):
                    continue
                active = True
                assistant_turns += 1
                model = row.get("model")
                if isinstance(model, str) and model:
                    models[model] += 1
                raw_tcs = row.get("tool_calls")
                tcs = [tc for tc in raw_tcs if isinstance(tc, dict)] if isinstance(raw_tcs, list) else []
                n_tools = len(tcs)
                if n_tools > 0:
                    tool_turns += 1
                    tool_calls += n_tools
                    if n_tools == 1:
                        single_tool_turns += 1
                    else:
                        multi_tool_turns += 1
                spawns_in_msg = sum(agy_spawn_count(tc) for tc in tcs)
                if spawns_in_msg > 0:
                    spawn_messages += 1
                    subagent_spawns += spawns_in_msg
                    if spawns_in_msg > 1 or sum(1 for tc in tcs if agy_spawn_count(tc) > 0) > 1:
                        parallel_spawn_messages += 1
                        parallel_spawns += spawns_in_msg
        if active:
            sessions += 1
            if has_user_input:
                parent_sessions += 1
            else:
                subagent_sessions += 1

    return {
        "sessions": sessions,
        "parent_sessions": parent_sessions,
        "subagent_sessions": subagent_sessions,
        "subagent_spawns": subagent_spawns,
        "spawn_messages": spawn_messages,
        "parallel_spawn_messages": parallel_spawn_messages,
        "parallel_spawn_share": round(parallel_spawn_messages / spawn_messages, 3) if spawn_messages else None,
        "parallel_spawns": parallel_spawns,
        "assistant_turns": assistant_turns,
        "tool_turns": tool_turns,
        "single_tool_turns": single_tool_turns,
        "multi_tool_turns": multi_tool_turns,
        "tool_calls": tool_calls,
        "tools_per_turn_mean": round(tool_calls / tool_turns, 3) if tool_turns else None,
        "single_tool_turn_share": round(single_tool_turns / tool_turns, 3) if tool_turns else None,
        "models": dict(models.most_common()),
    }


def summarize(since: str, until: str, data: dict[str, Any], agy_summary: dict[str, Any] | None = None) -> dict[str, Any]:
    main_tasks = data["tasks_main"]
    sub_tasks = data["tasks_subagent"]

    main_outcomes = Counter(t["outcome"] for t in main_tasks)
    main_mins = [t["minutes"] for t in main_tasks]
    main_summary: dict[str, Any] = {"n": len(main_tasks)}
    if main_tasks:
        main_summary.update(
            {
                "completed_share": round(main_outcomes["completed"] / len(main_tasks), 3),
                "interrupted_share": round(main_outcomes["interrupted"] / len(main_tasks), 3),
                "open_share": round(main_outcomes["open"] / len(main_tasks), 3),
                "median_min": round(statistics.median(main_mins), 2),
                "p90_min": round(percentile(main_mins, 0.90) or 0.0, 2),
            }
        )

    sub_outcomes = Counter(t["outcome"] for t in sub_tasks)
    sub_secs = [t["seconds"] for t in sub_tasks]
    sub_mins = [t["minutes"] for t in sub_tasks]
    sub_turns = [float(t["turns"]) for t in sub_tasks]
    sub_summary: dict[str, Any] = {"n": len(sub_tasks)}
    if sub_tasks:
        sub_summary.update(
            {
                "completed_share": round(sub_outcomes["completed"] / len(sub_tasks), 3),
                "interrupted_share": round(sub_outcomes["interrupted"] / len(sub_tasks), 3),
                "open_share": round(sub_outcomes["open"] / len(sub_tasks), 3),
                "median_s": round(statistics.median(sub_secs), 2),
                "p90_s": round(percentile(sub_secs, 0.90) or 0.0, 2),
                "median_min": round(statistics.median(sub_mins), 2),
                "p90_min": round(percentile(sub_mins, 0.90) or 0.0, 2),
                "median_turns": round(statistics.median(sub_turns), 1),
                "p90_turns": round(percentile(sub_turns, 0.90) or 0.0, 1),
                "mean_turns": round(statistics.mean(sub_turns), 2),
            }
        )

    denials_scope = data["denials_by_scope"]
    sub_denials = denials_scope["subagent"]
    sub_tools = data["turns"]["subagent"]["tool_calls"]
    all_tools = data["turns"]["all"]["tool_calls"]
    total_denials = sum(denials_scope.values())

    out: dict[str, Any] = {
        "window": {"since": since, "until": until, "files": data["files"]},
    }
    if agy_summary is not None:
        out["antigravity"] = agy_summary
    out.update({
        "spawns": {
            "parent": summarize_spawns(data["spawns"]["parent"]),
            "all": summarize_spawns(data["spawns"]["all"]),
        },
        "turns": {
            "all": summarize_turns(data["turns"]["all"]),
            "main": summarize_turns(data["turns"]["main"]),
            "subagent": summarize_turns(data["turns"]["subagent"]),
        },
        "denials": {
            "total": total_denials,
            "subagent": sub_denials,
            "by_scope": {"main": denials_scope["main"], "subagent": sub_denials},
            "per_1k_all_tools": round(1000 * total_denials / all_tools, 2) if all_tools else None,
            "per_1k_subagent_tools": round(1000 * sub_denials / sub_tools, 2) if sub_tools else None,
            "by_hook": dict(data["denials_by_hook"].most_common()),
        },
        "models": {
            "assistant_turns": summarize_model_tiers(data["model_counts"]["assistant_turns"]),
            "tool_calls": summarize_model_tiers(data["model_counts"]["tool_calls"]),
            "subagent_runs": summarize_model_tiers(data["model_counts"]["subagent_runs"]),
        },
        "tasks": {
            "main": main_summary,
            "subagent": sub_summary,
        },
    })
    return out


def dig(obj: Any, path: tuple[str, ...]) -> Any:
    for key in path:
        obj = (obj or {}).get(key)
    return obj


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--since", default="2026-09-28")
    ap.add_argument("--until", default=datetime.now(UTC).strftime("%Y-%m-%d"))
    ap.add_argument("--out", type=Path)
    ap.add_argument("--compare", type=Path)
    ap.add_argument("--root", type=Path, default=ROOT)
    ap.add_argument("--agy-root", type=Path, action="append")
    ap.add_argument("--agy", action="store_true")
    args = ap.parse_args()

    agy_roots = args.agy_root if args.agy_root else AGY_ROOTS
    agy_summary = scan_agy(agy_roots, args.since, args.until)

    if args.agy and not args.compare:
        summary: dict[str, Any] = {
            "window": {"since": args.since, "until": args.until},
            "antigravity": agy_summary,
        }
    else:
        data = scan(args.root, args.since, args.until)
        summary = summarize(args.since, args.until, data, agy_summary)

    if args.out:
        args.out.mkdir(parents=True, exist_ok=True)
        (args.out / "summary.json").write_text(json.dumps(summary, indent=1) + "\n")

    if args.compare:
        base = json.loads(args.compare.read_text())
        print(f"{'metric':34} {'baseline':>10} {'now':>10}")
        for label, path in HEADLINE:
            print(f"{label:34} {dig(base, path)!s:>10} {dig(summary, path)!s:>10}")
        print(f"\n{'tier (subagent_runs)':34} {'baseline':>10} {'now':>10}")
        for tier in MODEL_TIERS:
            b_n = dig(base, ("models", "subagent_runs", "tiers", tier, "count")) or 0
            n_n = dig(summary, ("models", "subagent_runs", "tiers", tier, "count")) or 0
            print(f"  {tier:32} {b_n!s:>10} {n_n!s:>10}")
    else:
        print(json.dumps(summary, indent=1))


if __name__ == "__main__":
    main()

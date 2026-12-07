# /// script
# requires-python = ">=3.12"
# dependencies = []
# ///

import argparse
import json
import os
import re
import selectors
import statistics
import subprocess
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import asdict, dataclass, field
from pathlib import Path

HOME = Path.home()
DEFAULT_REPO = HOME / "devv/InvoiceAssistant"
ARMS = ("native", "cli-guard", "mcp-eager")
AGY_PRIVATE = {
    "mcp",
    "conversations",
    "conversation_summaries.db",
    "conversation_summaries.db-shm",
    "conversation_summaries.db-wal",
    "brain",
    "history.jsonl",
    "cli.log",
    "log",
    "annotations",
    "implicit",
    "knowledge",
    "presence",
    "crashes",
    "jetbox_summaries_proto.pb",
}


@dataclass(frozen=True)
class Server:
    name: str
    command: str
    args: tuple[str, ...]


SERVERS = (
    Server("fff", "/etc/profiles/per-user/martinfan/bin/fff-mcp", ()),
    Server("codedb", str(HOME / "bin/codedb"), ("mcp",)),
    Server("vesalius", "/etc/profiles/per-user/martinfan/bin/vesalius", ("mcp",)),
)


@dataclass(frozen=True)
class Case:
    name: str
    prompt: str
    expect: tuple[tuple[str, ...], ...]


CASES = (
    Case(
        "approval_flow",
        "Trace how an invoice record becomes auto_approved versus manually approved, and explain which function schedules triggerApprovalWebhook. Name every file and exported function in the path. Do not edit anything.",
        (
            ("intake.ts",),
            ("records.ts",),
            ("approval.ts",),
            ("approveRecord",),
            ("triggerApprovalWebhook",),
        ),
    ),
    Case(
        "shipping_form",
        "Trace how a shipping payment approval request is validated and turned into a Feishu approval form. Name the HTTP validation file, the form builder file and function, the Convex action file, and the approvalCode constant. Do not edit anything.",
        (
            ("http.ts",),
            ("shippingApprovalForm.ts",),
            ("buildShippingApprovalForm",),
            ("feishuSetup.ts",),
            ("AF9B2AA5-9B41-413A-89C8-47386F5F0116",),
        ),
    ),
    Case(
        "decision_gate",
        "Trace where decisionGateEnabled is computed and checked during invoice extraction, and name every file that imports recomputeBundleState. Do not edit anything.",
        (
            ("pipeline.ts",),
            ("isDecisionGateEnabled",),
            ("providers.ts",),
            ("intake.ts",),
            ("records.ts",),
            ("invoiceApi.ts",),
        ),
    ),
    Case(
        "identifier_lookup",
        "List every file that references buildShippingApprovalForm. Give each file path. Do not edit anything.",
        (
            ("feishuSetup.ts",),
            ("invoiceApi.ts",),
            ("shippingApprovalForm.ts",),
        ),
    ),
    Case(
        "filename_lookup",
        "Which source file has bundle match in its file name? Give its path from the repo root. Do not edit anything.",
        (("convex/lib/bundleMatch.ts",),),
    ),
)


@dataclass
class Catalog:
    server: Server
    tools: list[str]
    schema_bytes: int
    error: str = ""


@dataclass
class Row:
    arm: str
    case: str
    run: int
    correct: bool
    input_tokens: int
    cache_read_tokens: int
    output_tokens: int
    total_tokens: int
    uncached_tokens: int
    seconds: float
    total_tools: int
    mcp_calls: int
    cli_search_calls: int
    rg_calls: int
    read_calls: int
    guard_denies: int
    dirty: bool
    error: str = ""
    labels: list[str] = field(default_factory=list)


def list_tools(server: Server, repo: Path, timeout_s: float = 15.0) -> Catalog:
    messages = [
        {
            "jsonrpc": "2.0",
            "id": 1,
            "method": "initialize",
            "params": {
                "protocolVersion": "2025-06-18",
                "capabilities": {},
                "clientInfo": {"name": "agy-search-arms-trial", "version": "1"},
            },
        },
        {"jsonrpc": "2.0", "method": "notifications/initialized"},
        {"jsonrpc": "2.0", "id": 2, "method": "tools/list"},
    ]
    try:
        proc = subprocess.Popen(
            [server.command, *server.args],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            cwd=repo,
        )
    except OSError as exc:
        return Catalog(server, [], 0, str(exc))
    assert proc.stdin and proc.stdout
    try:
        for message in messages:
            proc.stdin.write(json.dumps(message) + "\n")
            proc.stdin.flush()
        sel = selectors.DefaultSelector()
        sel.register(proc.stdout, selectors.EVENT_READ)
        deadline = time.monotonic() + timeout_s
        while time.monotonic() < deadline:
            remaining = max(0.05, deadline - time.monotonic())
            if not sel.select(timeout=remaining):
                break
            line = proc.stdout.readline()
            if not line:
                break
            try:
                reply = json.loads(line)
            except json.JSONDecodeError:
                continue
            if reply.get("id") == 2 and "result" in reply:
                tools = reply["result"]["tools"]
                return Catalog(
                    server,
                    [t["name"] for t in tools],
                    len(json.dumps(tools)),
                )
            if reply.get("id") == 2 and "error" in reply:
                return Catalog(server, [], 0, str(reply["error"]))
        err = (proc.stderr.read() if proc.poll() is not None else "") or ""
        return Catalog(server, [], 0, err.strip()[:200] or "no tools/list reply")
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        return Catalog(server, [], 0, str(exc))
    finally:
        proc.kill()
        proc.wait()


def matches(case: Case, answer: str) -> bool:
    text = answer.lower()
    return all(any(alt.lower() in text for alt in group) for group in case.expect)


def command_heads(command: str) -> list[str]:
    heads: list[str] = []
    for part in re.split(r"&&|\|\||[;\n|]", command):
        tokens = part.strip().split()
        i = 0
        while i < len(tokens):
            tok = tokens[i]
            if tok in ("cd", "z") and i + 1 < len(tokens):
                i += 2
                continue
            if "=" in tok and not tok.startswith("-"):
                i += 1
                continue
            heads.append(Path(tok).name)
            break
    return heads


def is_dirty(repo: Path) -> bool:
    out = subprocess.run(
        ["git", "-C", str(repo), "status", "--porcelain"],
        capture_output=True,
        text=True,
        check=False,
    )
    return bool(out.stdout.strip())


def strip_search_section(text: str) -> str:
    start = text.find("\n## Search\n")
    if start == -1:
        start = text.find("## Search\n")
    end = text.find("\n## Shell\n")
    if start != -1 and end != -1 and end > start:
        return text[:start] + text[end:]
    return text


def strip_read_file_hook(hooks: dict) -> dict:
    updated = json.loads(json.dumps(hooks))
    for group in updated.values():
        if not isinstance(group, dict):
            continue
        for entry in group.get("PreToolUse", []):
            matcher = entry.get("matcher")
            if isinstance(matcher, str) and "read_file" in matcher:
                parts = [p for p in matcher.split("|") if p and p != "read_file"]
                entry["matcher"] = "|".join(parts)
    return updated


def use_guard(hooks: dict, guard: Path) -> dict:
    updated = json.loads(json.dumps(hooks))

    def visit(node: object) -> None:
        if isinstance(node, dict):
            command = node.get("command")
            if isinstance(command, str) and command.split(" ")[0].endswith("/agy-guard"):
                node["command"] = str(guard)
            for value in node.values():
                visit(value)
        elif isinstance(node, list):
            for value in node:
                visit(value)

    visit(updated)
    return updated


def agy_home(root: Path, arm: str, catalogs: list[Catalog], guard: Path | None) -> Path:
    fake = root / f"agy-home-{arm}"
    gemini, real = fake / ".gemini", HOME / ".gemini"
    (gemini / "config").mkdir(parents=True, exist_ok=True)
    (gemini / "antigravity").mkdir(parents=True, exist_ok=True)
    (gemini / "antigravity-cli").mkdir(parents=True, exist_ok=True)
    links = [
        *[
            (e, gemini / e.name)
            for e in real.iterdir()
            if e.name not in ("config", "antigravity", "antigravity-cli")
        ],
        *[
            (e, gemini / "config" / e.name)
            for e in (real / "config").iterdir()
            if e.name not in ("mcp_config.json", "AGENTS.md", "hooks.json")
        ],
        *[
            (e, gemini / "antigravity" / e.name)
            for e in (real / "antigravity").iterdir()
            if e.name not in ("mcp_config.json", "mcp")
        ],
        *[
            (e, gemini / "antigravity-cli" / e.name)
            for e in (real / "antigravity-cli").iterdir()
            if e.name not in AGY_PRIVATE
        ],
        *[(e, fake / e.name) for e in HOME.iterdir() if e.name != ".gemini"],
    ]
    for source, target in links:
        if not target.exists() and not target.is_symlink():
            target.symlink_to(source)

    servers: dict[str, dict] = {}
    if arm == "mcp-eager":
        for catalog in catalogs:
            if not catalog.tools:
                continue
            servers[catalog.server.name] = {
                "command": catalog.server.command,
                "args": list(catalog.server.args),
                "env": {"HOME": str(HOME)},
                "tools": {tool: {"eager": True} for tool in catalog.tools},
            }
    mcp_payload = json.dumps({"mcpServers": servers}, indent=1)
    (gemini / "config" / "mcp_config.json").write_text(mcp_payload)
    (gemini / "antigravity" / "mcp_config.json").write_text(mcp_payload)

    agents_text = (real / "config" / "AGENTS.md").read_text()
    if arm == "native":
        agents_text = strip_search_section(agents_text)
    (gemini / "config" / "AGENTS.md").write_text(agents_text)

    hooks_data = json.loads((real / "config" / "hooks.json").read_text())
    if arm == "native":
        hooks_data = strip_read_file_hook(hooks_data)
    if guard:
        hooks_data = use_guard(hooks_data, guard)
    (gemini / "config" / "hooks.json").write_text(json.dumps(hooks_data))
    return fake


def classify_tool(
    info: dict, eager_names: dict[str, str]
) -> tuple[str, int, int, int, int]:
    name = info.get("name", "")
    params = info.get("parameters", {}) or {}
    if name == "call_mcp_tool":
        srv = params.get("ServerName", "")
        tn = params.get("ToolName", "")
        return f"mcp:{srv}:{tn}", 1, 0, 0, 0
    if name in eager_names:
        return f"mcp:{eager_names[name]}", 1, 0, 0, 0
    if name == "run_command":
        heads = command_heads(str(params.get("CommandLine", "")))
        cli = sum(1 for h in heads if h in ("codedb", "vesalius"))
        rg = sum(1 for h in heads if h == "rg")
        tag = "+".join(heads[:3]) if heads else "cmd"
        return f"shell:{tag}", 0, cli, rg, 0
    if name in ("read_file", "view_file"):
        path = str(params.get("Path", ""))
        if "/mcp/" in path:
            return "schema", 0, 0, 0, 0
        return f"read:{Path(path).name}", 0, 0, 0, 1
    return name or "unknown", 0, 0, 0, 0


def run_agy(
    arm: str,
    case: Case,
    index: int,
    repo: Path,
    model: str,
    homes: dict[str, Path],
    eager_names: dict[str, str],
) -> Row:
    command = [
        "agy",
        "-p",
        case.prompt,
        "--output-format",
        "stream-json",
        "--dangerously-skip-permissions",
        "--model",
        model,
        "--print-timeout",
        "900s",
    ]
    started = time.monotonic()
    env = {**os.environ, "HOME": str(homes[arm])}
    proc = subprocess.run(
        command,
        cwd=repo,
        capture_output=True,
        text=True,
        timeout=960,
        env=env,
        check=False,
    )
    labels: list[str] = []
    answer = ""
    error = ""
    in_tok = cache_tok = out_tok = 0
    total_tools = mcp_calls = cli_calls = rg_calls = read_calls = 0
    seen_tools: set[str] = set()
    guard_steps: set[str] = set()
    guard_fallback = 0

    for line_no, line in enumerate(proc.stdout.splitlines()):
        try:
            event = json.loads(line)
        except json.JSONDecodeError:
            continue
        step = event.get("step_update") or {}
        if step:
            step_id = str(step.get("step_index", f"line-{line_no}"))
            state = step.get("state")
            if "search-guard" in json.dumps(step) and state in ("DONE", "ERROR", None):
                if "step_index" in step:
                    guard_steps.add(step_id)
                else:
                    guard_fallback += 1
            if step.get("step_type") == "tool" and state in ("DONE", "ERROR"):
                if "step_index" in step and step_id in seen_tools:
                    pass
                else:
                    if "step_index" in step:
                        seen_tools.add(step_id)
                    total_tools += 1
                    label, m, c, r, rd = classify_tool(
                        step.get("tool_info") or {}, eager_names
                    )
                    labels.append(label)
                    mcp_calls += m
                    cli_calls += c
                    rg_calls += r
                    read_calls += rd
        if result := event.get("result"):
            answer = result.get("response", "") or ""
            usage = result.get("usage", {}) or {}
            in_tok = int(usage.get("input_tokens", 0) or 0)
            cache_tok = int(usage.get("cache_read_tokens", 0) or 0)
            out_tok = int(usage.get("output_tokens", 0) or 0)
            if result.get("status") != "SUCCESS":
                error = str(result.get("status"))

    if proc.returncode and not error:
        error = (proc.stderr or proc.stdout).strip()[-300:]

    return Row(
        arm=arm,
        case=case.name,
        run=index,
        correct=matches(case, answer),
        input_tokens=in_tok,
        cache_read_tokens=cache_tok,
        output_tokens=out_tok,
        total_tokens=in_tok + cache_tok + out_tok,
        uncached_tokens=in_tok + out_tok,
        seconds=round(time.monotonic() - started, 1),
        total_tools=total_tools,
        mcp_calls=mcp_calls,
        cli_search_calls=cli_calls,
        rg_calls=rg_calls,
        read_calls=read_calls,
        guard_denies=len(guard_steps) + guard_fallback,
        dirty=is_dirty(repo),
        error=error,
        labels=labels,
    )


def prepare_repo(source: Path, root: Path) -> Path:
    repo = root / "repo"
    subprocess.run(
        [
            "git",
            "-c",
            "advice.detachedHead=false",
            "clone",
            "-q",
            "--local",
            str(source),
            str(repo),
        ],
        check=True,
    )
    subprocess.run(
        [str(HOME / "bin/codedb"), str(repo), "tree"],
        capture_output=True,
        check=False,
    )
    subprocess.run(
        ["vesalius", "outline", "convex", "--repo", str(repo)],
        capture_output=True,
        check=False,
    )
    return repo


def report(rows: list[Row], catalogs: list[Catalog], arms: list[str]) -> None:
    print("\nservers:")
    for c in catalogs:
        status = (
            f"{len(c.tools)} tools, {c.schema_bytes} B"
            if c.tools
            else f"FAILED ({c.error})"
        )
        print(f"  {c.server.name}: {status}")

    print("\nruns:")
    for row in rows:
        flag = " DIRTY" if row.dirty else ""
        print(
            f"{row.arm:9} {row.case:13} #{row.run} correct={row.correct} "
            f"tok={row.total_tokens} (uncached={row.uncached_tokens}) {row.seconds}s "
            f"tools={row.total_tools} mcp={row.mcp_calls} cli={row.cli_search_calls} "
            f"rg={row.rg_calls} read={row.read_calls} deny={row.guard_denies}{flag} {row.error}"
        )

    print(
        "\n| arm | correct | med total tok | med uncached tok | med s | med tools | "
        "mcp | cli | rg | read | deny |"
    )
    print("|---|---|---|---|---|---|---|---|---|---|---|")
    for arm in arms:
        mine = [r for r in rows if r.arm == arm]
        if not mine:
            continue
        print(
            f"| {arm} | {sum(r.correct for r in mine)}/{len(mine)} | "
            f"{int(statistics.median(r.total_tokens for r in mine))} | "
            f"{int(statistics.median(r.uncached_tokens for r in mine))} | "
            f"{statistics.median(r.seconds for r in mine):.1f} | "
            f"{statistics.median(r.total_tools for r in mine):.1f} | "
            f"{sum(r.mcp_calls for r in mine)} | {sum(r.cli_search_calls for r in mine)} | "
            f"{sum(r.rg_calls for r in mine)} | {sum(r.read_calls for r in mine)} | "
            f"{sum(r.guard_denies for r in mine)} |"
        )


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--arms", default=",".join(ARMS))
    parser.add_argument("--cases", default=",".join(c.name for c in CASES))
    parser.add_argument("--runs", type=int, default=2)
    parser.add_argument("--workers", type=int, default=3)
    parser.add_argument("--repo", type=Path, default=DEFAULT_REPO)
    parser.add_argument("--agy-model", default="Gemini 4 Neon (Medium)")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--guard", type=Path)
    args = parser.parse_args()

    arms = args.arms.split(",")
    cases = [c for c in CASES if c.name in args.cases.split(",")]
    root = Path(tempfile.mkdtemp(prefix="agy-search-arms-trial-"))
    repo = prepare_repo(args.repo, root)
    catalogs = [list_tools(s, repo) for s in SERVERS]
    homes = {arm: agy_home(root, arm, catalogs, args.guard) for arm in arms}
    eager_names = {}
    for c in catalogs:
        for t in c.tools:
            eager_names[f"mcp_{c.server.name}_{t}"] = f"{c.server.name}:{t}"
            if t not in eager_names:
                eager_names[t] = f"{c.server.name}:{t}"

    jobs = [
        (arm, case, i)
        for i in range(args.runs)
        for case in cases
        for arm in arms
    ]
    print(f"workdir {root}, {len(jobs)} runs, model={args.agy_model}", flush=True)

    def execute(job: tuple[str, Case, int]) -> Row:
        arm, case, i = job
        try:
            row = run_agy(arm, case, i, repo, args.agy_model, homes, eager_names)
        except subprocess.TimeoutExpired:
            row = Row(arm, case.name, i, False, 0, 0, 0, 0, 0, 0.0, 0, 0, 0, 0, 0, 0, False, "timeout")
        print(
            f"done {arm} {case.name} #{i} correct={row.correct} {row.seconds}s "
            f"mcp={row.mcp_calls} cli={row.cli_search_calls} rg={row.rg_calls} "
            f"read={row.read_calls} deny={row.guard_denies}",
            flush=True,
        )
        return row

    with ThreadPoolExecutor(args.workers) as pool:
        rows = list(pool.map(execute, jobs))
    report(rows, catalogs, arms)
    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(
            json.dumps(
                {
                    "servers": [asdict(c) for c in catalogs],
                    "rows": [asdict(r) for r in rows],
                },
                indent=1,
            )
        )


if __name__ == "__main__":
    main()

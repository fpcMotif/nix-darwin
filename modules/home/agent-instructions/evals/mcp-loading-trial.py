# /// script
# requires-python = ">=3.12"
# dependencies = []
# ///

import argparse
import json
import os
import statistics
import subprocess
import tempfile
import time
from collections.abc import Callable
from concurrent.futures import ThreadPoolExecutor
from dataclasses import asdict, dataclass, field
from pathlib import Path

HOME = Path.home()
DEFAULT_REPO = HOME / "devv/outlook-feishu-bridge-pr427"
ARMS = ("eager", "lazy")
SHELL_SEARCH = (
    "rg",
    "fd",
    "find",
    "grep",
    "ls",
    "eza",
    "codedb",
    "vesalius",
    "tree",
    "bat",
    "cat",
)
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
        "symbol",
        "Where is isOversizeAttachment defined (file:line), and which non-test functions call it? Do not edit anything.",
        (("attachmentPolicy.ts",), ("useDiscoveredMailAttachments",)),
    ),
    Case(
        "file",
        "Which script enforces the JSDoc policy in CI? Give its path. Do not edit anything.",
        (("check-jsdoc-policy.ts",),),
    ),
    Case(
        "constant",
        "What value is MAX_ATTACHMENT_BYTES set to, and in which file? Do not edit anything.",
        (
            ("attachmentPolicy.ts",),
            ("20 * 1024 * 1024", "20971520", "20 MiB", "20 MB", "20MB", "20 megabytes"),
        ),
    ),
    Case(
        "control",
        "What is 17 * 23? Reply with the number only and do not use any tools.",
        (("391",),),
    ),
)


@dataclass
class Catalog:
    server: Server
    tools: list[str]
    schema_bytes: int


@dataclass
class Row:
    client: str
    arm: str
    case: str
    run: int
    correct: bool
    first: str | None
    routed: int
    schema_loads: int
    searches: int
    input_tokens: int
    cost_usd: float | None
    seconds: float
    dirty: bool
    error: str = ""
    calls: list[str] = field(default_factory=list)


def list_tools(server: Server, repo: Path) -> Catalog:
    messages = [
        {
            "jsonrpc": "2.0",
            "id": 1,
            "method": "initialize",
            "params": {
                "protocolVersion": "2025-06-18",
                "capabilities": {},
                "clientInfo": {"name": "mcp-loading-trial", "version": "1"},
            },
        },
        {"jsonrpc": "2.0", "method": "notifications/initialized"},
        {"jsonrpc": "2.0", "id": 2, "method": "tools/list"},
    ]
    proc = subprocess.Popen(
        [server.command, *server.args],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.DEVNULL,
        text=True,
        cwd=repo,
    )
    assert proc.stdin and proc.stdout
    try:
        for message in messages:
            proc.stdin.write(json.dumps(message) + "\n")
            proc.stdin.flush()
        for line in proc.stdout:
            reply = json.loads(line)
            if reply.get("id") == 2:
                tools = reply["result"]["tools"]
                return Catalog(
                    server, [t["name"] for t in tools], len(json.dumps(tools))
                )
    finally:
        proc.kill()
    raise RuntimeError(f"{server.name}: no tools/list reply")


def matches(case: Case, answer: str) -> bool:
    text = answer.lower()
    return all(any(alt.lower() in text for alt in group) for group in case.expect)


def shell_label(command: str) -> str | None:
    words = command.replace("&&", " ").replace(";", " ").split()
    head = next(
        (
            w
            for w in words
            if w not in ("cd", "z") and not w.startswith(("/", "~", "."))
        ),
        "",
    )
    return f"shell:{head}" if head in SHELL_SEARCH else None


def summarize(labels: list[str]) -> tuple[str | None, int, int, int]:
    servers = tuple(f"{s.name}:" for s in SERVERS)
    searches = [l for l in labels if l != "schema"]
    return (
        searches[0] if searches else None,
        sum(l.startswith(servers) for l in labels),
        labels.count("schema"),
        len(searches),
    )


def is_dirty(repo: Path) -> bool:
    out = subprocess.run(
        ["git", "-C", str(repo), "status", "--porcelain"],
        capture_output=True,
        text=True,
        check=False,
    )
    return bool(out.stdout.strip())


def claude_config(arm: str) -> dict:
    return {
        "mcpServers": {
            s.name: {
                "type": "stdio",
                "command": s.command,
                "args": list(s.args),
                "alwaysLoad": arm == "eager",
            }
            for s in SERVERS
        }
    }


def claude_label(block: dict) -> str | None:
    name = block["name"]
    if name.startswith("mcp__"):
        _, server, tool = name.split("__", 2)
        return f"{server}:{tool}"
    if name == "ToolSearch":
        return "schema"
    if name == "Bash":
        return shell_label(block["input"].get("command", ""))
    if name in ("Read", "Glob", "Grep"):
        return f"builtin:{name}"
    return None


def run_claude(
    arm: str, case: Case, index: int, repo: Path, model: str, workdir: Path
) -> Row:
    command = [
        "claude",
        "-p",
        case.prompt,
        "--model",
        model,
        "--output-format",
        "stream-json",
        "--verbose",
        "--strict-mcp-config",
        "--mcp-config",
        str(workdir / f"claude-{arm}.json"),
        "--disallowedTools",
        "Edit",
        "Write",
        "NotebookEdit",
        "--max-turns",
        "25",
    ]
    started = time.monotonic()
    proc = subprocess.run(
        command, cwd=repo, capture_output=True, text=True, timeout=900, check=False
    )
    labels: list[str] = []
    answer, tokens, cost, error = "", 0, None, ""
    for line in proc.stdout.splitlines():
        try:
            event = json.loads(line)
        except json.JSONDecodeError:
            continue
        if event.get("type") == "assistant":
            for block in event["message"].get("content", []):
                if block.get("type") == "tool_use" and (label := claude_label(block)):
                    labels.append(label)
        elif event.get("type") == "result":
            answer = event.get("result", "") or ""
            usage = event.get("usage", {})
            tokens = sum(
                usage.get(k, 0)
                for k in (
                    "input_tokens",
                    "cache_creation_input_tokens",
                    "cache_read_input_tokens",
                )
            )
            cost = event.get("total_cost_usd")
            if event.get("is_error"):
                error = event.get("subtype", "error")
    if proc.returncode and not error:
        error = proc.stderr.strip()[-300:]
    first, routed, schema, searches = summarize(labels)
    return Row(
        "claude",
        arm,
        case.name,
        index,
        matches(case, answer),
        first,
        routed,
        schema,
        searches,
        tokens,
        cost,
        round(time.monotonic() - started, 1),
        is_dirty(repo),
        error,
        labels,
    )


def agy_home(root: Path, arm: str, catalogs: list[Catalog]) -> Path:
    fake = root / f"agy-home-{arm}"
    gemini, real = fake / ".gemini", HOME / ".gemini"
    (gemini / "config").mkdir(parents=True, exist_ok=True)
    (gemini / "antigravity-cli").mkdir(parents=True, exist_ok=True)
    links = [
        *[
            (e, gemini / e.name)
            for e in real.iterdir()
            if e.name not in ("config", "antigravity-cli")
        ],
        *[
            (e, gemini / "config" / e.name)
            for e in (real / "config").iterdir()
            if e.name != "mcp_config.json"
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
    servers = {}
    for catalog in catalogs:
        entry: dict = {
            "command": catalog.server.command,
            "args": list(catalog.server.args),
            "env": {"HOME": str(HOME)},
        }
        if arm == "eager":
            entry["tools"] = {tool: {"eager": True} for tool in catalog.tools}
        servers[catalog.server.name] = entry
    (gemini / "config" / "mcp_config.json").write_text(
        json.dumps({"mcpServers": servers}, indent=1)
    )
    return fake


def agy_label(info: dict, eager_names: dict[str, str]) -> str | None:
    name, params = info.get("name", ""), info.get("parameters", {}) or {}
    if name == "call_mcp_tool":
        return f"{params.get('ServerName')}:{params.get('ToolName')}"
    if name in eager_names:
        return eager_names[name]
    if name == "read_file" and "/mcp/" in str(params.get("Path", "")):
        return "schema"
    if name == "run_command":
        return shell_label(str(params.get("CommandLine", "")))
    if name in (
        "grep_search",
        "find_by_name",
        "list_dir",
        "read_file",
        "view_file",
        "codebase_search",
    ):
        return f"builtin:{name}"
    return None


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
    answer, tokens, error = "", 0, ""
    for line in proc.stdout.splitlines():
        try:
            event = json.loads(line)
        except json.JSONDecodeError:
            continue
        step = event.get("step_update") or {}
        if (
            step.get("step_type") == "tool"
            and step.get("state") == "DONE"
            and (label := agy_label(step.get("tool_info") or {}, eager_names))
        ):
            labels.append(label)
        if result := event.get("result"):
            answer = result.get("response", "") or ""
            usage = result.get("usage", {})
            tokens = usage.get("input_tokens", 0) + usage.get("cache_read_tokens", 0)
            if result.get("status") != "SUCCESS":
                error = str(result.get("status"))
    if proc.returncode and not error:
        error = (proc.stderr or proc.stdout).strip()[-300:]
    first, routed, schema, searches = summarize(labels)
    return Row(
        "agy",
        arm,
        case.name,
        index,
        matches(case, answer),
        first,
        routed,
        schema,
        searches,
        tokens,
        None,
        round(time.monotonic() - started, 1),
        is_dirty(repo),
        error,
        labels,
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
        [str(HOME / "bin/codedb"), str(repo), "tree"], capture_output=True, check=False
    )
    subprocess.run(
        ["vesalius", "outline", "src", "--repo", str(repo)],
        capture_output=True,
        check=False,
    )
    return repo


def report(rows: list[Row], catalogs: list[Catalog]) -> None:
    print(
        "\nservers:",
        ", ".join(
            f"{c.server.name} {len(c.tools)} tools {c.schema_bytes} B" for c in catalogs
        ),
    )
    for row in rows:
        flag = " DIRTY" if row.dirty else ""
        print(
            f"{row.client:6} {row.arm:5} {row.case:8} #{row.run} correct={row.correct} first={row.first} "
            f"routed={row.routed}/{row.searches} schema={row.schema_loads} tokens={row.input_tokens} "
            f"{row.seconds}s{flag} {row.error}"
        )
    print(
        "\n| client | arm | correct | first call routed | routed / searches | schema loads | "
        "median input tokens | control input tokens | median s | cost USD |"
    )
    print("|---|---|---|---|---|---|---|---|---|---|")
    for client in sorted({r.client for r in rows}):
        for arm in ARMS:
            mine = [r for r in rows if r.client == client and r.arm == arm]
            work = [r for r in mine if r.case != "control"]
            if not work:
                continue
            control = [r.input_tokens for r in mine if r.case == "control"]
            servers = tuple(f"{s.name}:" for s in SERVERS)
            first = sum((r.first or "").startswith(servers) for r in work)
            costs = [r.cost_usd for r in mine if r.cost_usd is not None]
            print(
                f"| {client} | {arm} | {sum(r.correct for r in mine)}/{len(mine)} | {first}/{len(work)} | "
                f"{sum(r.routed for r in work)}/{sum(r.searches for r in work)} | "
                f"{sum(r.schema_loads for r in work)} | {int(statistics.median(r.input_tokens for r in work))} | "
                f"{int(statistics.median(control)) if control else '-'} | "
                f"{statistics.median(r.seconds for r in work):.0f} | {sum(costs):.2f} |"
            )


def main() -> None:
    parser = argparse.ArgumentParser(
        description="A/B trial of eager versus lazy MCP tool loading for fff, codedb, and vesalius "
        "on headless Claude Code and the Antigravity CLI. Usage: uv run mcp-loading-trial.py "
        "[--clients claude,agy] [--runs 2] [--cases symbol,file,constant,control] [--out results.json]"
    )
    parser.add_argument("--clients", default="claude,agy")
    parser.add_argument("--arms", default=",".join(ARMS))
    parser.add_argument("--cases", default=",".join(c.name for c in CASES))
    parser.add_argument("--runs", type=int, default=2)
    parser.add_argument("--workers", type=int, default=4)
    parser.add_argument("--repo", type=Path, default=DEFAULT_REPO)
    parser.add_argument("--claude-model", default="sonnet")
    parser.add_argument("--agy-model", default="Gemini 4 Carbon (Medium)")
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()

    clients, arms = args.clients.split(","), args.arms.split(",")
    cases = [c for c in CASES if c.name in args.cases.split(",")]
    root = Path(tempfile.mkdtemp(prefix="mcp-loading-trial-"))
    repo = prepare_repo(args.repo, root)
    catalogs = [list_tools(s, repo) for s in SERVERS]
    for arm in arms:
        (root / f"claude-{arm}.json").write_text(json.dumps(claude_config(arm)))
    homes = (
        {arm: agy_home(root, arm, catalogs) for arm in arms} if "agy" in clients else {}
    )
    eager_names = {
        f"mcp_{c.server.name}_{t}": f"{c.server.name}:{t}"
        for c in catalogs
        for t in c.tools
    }

    runners: dict[str, Callable[[str, Case, int], Row]] = {
        "claude": lambda arm, case, i: run_claude(
            arm, case, i, repo, args.claude_model, root
        ),
        "agy": lambda arm, case, i: run_agy(
            arm, case, i, repo, args.agy_model, homes, eager_names
        ),
    }
    jobs = [
        (client, arm, case, i)
        for i in range(args.runs)
        for case in cases
        for arm in arms
        for client in clients
    ]
    print(f"workdir {root}, {len(jobs)} runs")

    def execute(job: tuple[str, str, Case, int]) -> Row:
        client, arm, case, i = job
        try:
            row = runners[client](arm, case, i)
        except subprocess.TimeoutExpired:
            row = Row(
                client,
                arm,
                case.name,
                i,
                False,
                None,
                0,
                0,
                0,
                0,
                None,
                0.0,
                False,
                "timeout",
            )
        print(
            f"done {client} {arm} {case.name} #{i} correct={row.correct} {row.seconds}s",
            flush=True,
        )
        return row

    with ThreadPoolExecutor(args.workers) as pool:
        rows = list(pool.map(execute, jobs))
    report(rows, catalogs)
    if args.out:
        args.out.write_text(json.dumps([asdict(r) for r in rows], indent=1))


if __name__ == "__main__":
    main()

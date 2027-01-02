import { existsSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { homedir, tmpdir } from "node:os";
import { basename, join } from "node:path";
import { parseArgs } from "node:util";

type Call = { tool: string; input: Record<string, unknown>; id: string; cwd: string; at: number; failed: boolean | null };
type Verdict = { kind: "allow" | "deny" | "rewrite" | "crash"; text: string };
type Change = { call: Call; before: Verdict; after: Verdict };
type Side = { bin: string; session: string };

const HOOKS: Record<string, { bin: string; field: string }> = {
  Bash: { bin: "pre-bash", field: "command" },
  REPL: { bin: "repl-guard", field: "code" },
  Read: { bin: "read-guard", field: "file_path" },
};
const WORKERS = 8;
const TIMEOUT_MS = 5000;

const { values, positionals } = parseArgs({
  allowPositionals: true,
  options: {
    days: { type: "string", default: "7" },
    root: { type: "string", default: join(homedir(), ".claude/projects") },
    examples: { type: "string", default: "5" },
  },
});
const [oldDir, newDir] = positionals;
const days = Number(values.days);
const examples = Number(values.examples);
if (!oldDir || !newDir || !(days > 0) || !(examples > 0)) {
  console.error("usage: bun scripts/try-rules.ts OLD_BIN_DIR NEW_BIN_DIR [--days 7] [--examples 5] [--root DIR]");
  process.exit(64);
}
for (const dir of [oldDir, newDir]) {
  for (const { bin } of Object.values(HOOKS)) {
    if (!existsSync(join(dir, bin))) {
      console.error(`try-rules: no ${bin} in ${dir}`);
      process.exit(66);
    }
  }
}

const since = Date.now() - days * 86_400_000;
const work = mkdtempSync(join(tmpdir(), "try-rules-"));
process.on("exit", () => rmSync(work, { recursive: true, force: true }));

async function readCalls(path: string, seen: Set<string>): Promise<Call[]> {
  const calls = new Map<string, Call>();
  let last = 0;
  for (const line of (await Bun.file(path).text()).split("\n")) {
    if (!line.includes('"tool_')) continue;
    let row;
    try {
      row = JSON.parse(line);
    } catch {
      continue;
    }
    last = Date.parse(row.timestamp) || last;
    const blocks = row.message?.content;
    if (!Array.isArray(blocks)) continue;
    for (const block of blocks) {
      if (block?.type === "tool_result") {
        const call = calls.get(block.tool_use_id);
        if (call) call.failed = block.is_error === true;
      } else if (block?.type === "tool_use" && last >= since && !seen.has(block.id)) {
        const hook = HOOKS[block.name];
        if (!hook || typeof block.input?.[hook.field] !== "string") continue;
        seen.add(block.id);
        calls.set(block.id, { tool: block.name, input: block.input, id: block.id, cwd: row.cwd ?? work, at: last, failed: null });
      }
    }
  }
  return [...calls.values()].sort((a, b) => a.at - b.at);
}

async function ask(side: Side, call: Call): Promise<Verdict> {
  const proc = Bun.spawn([join(side.bin, HOOKS[call.tool]!.bin)], {
    cwd: existsSync(call.cwd) ? call.cwd : work,
    stdin: Buffer.from(
      JSON.stringify({
        hook_event_name: "PreToolUse",
        tool_name: call.tool,
        tool_use_id: call.id,
        transcript_path: `${side.session}.jsonl`,
        tool_input: call.input,
        cwd: call.cwd,
      }),
    ),
    stdout: "pipe",
    stderr: "pipe",
    timeout: TIMEOUT_MS,
  });
  const [out, err] = await Promise.all([new Response(proc.stdout).text(), new Response(proc.stderr).text(), proc.exited]);
  if (proc.exitCode === 2) return { kind: "deny", text: err.trim() };
  if (proc.exitCode !== 0) return { kind: "crash", text: `exit ${proc.exitCode ?? proc.signalCode}: ${err.trim()}` };
  if (!out.trim()) return { kind: "allow", text: "" };
  let answer;
  try {
    answer = JSON.parse(out).hookSpecificOutput;
  } catch {
    return { kind: "crash", text: `unreadable answer: ${out.trim()}` };
  }
  if (answer?.permissionDecision === "deny") return { kind: "deny", text: answer.permissionDecisionReason ?? "" };
  if (answer?.updatedInput) return { kind: "rewrite", text: String(answer.updatedInput[HOOKS[call.tool]!.field] ?? "") };
  return { kind: "allow", text: "" };
}

function ageWaits(session: string, seconds: number) {
  if (!existsSync(session)) return;
  for (const name of readdirSync(session)) {
    if (!name.startsWith("short-waits")) continue;
    const path = join(session, name);
    const aged = readFileSync(path, "utf8").replace(/^\d+/gm, (at) => String(Number(at) - seconds));
    writeFileSync(path, aged);
  }
}

const changes: Change[] = [];
let tried = 0;

async function compare(call: Call, before: Side, after: Side) {
  const [was, now] = await Promise.all([ask(before, call), ask(after, call)]);
  tried++;
  if (was.kind !== now.kind || (was.kind === "rewrite" && was.text !== now.text) || now.kind === "crash") {
    changes.push({ call, before: was, after: now });
  }
}

async function compareWaits(calls: Call[], name: string) {
  const sides = [oldDir!, newDir!].map((bin, i) => ({ bin, session: join(work, `${name}-${i}`) }));
  let past = calls[0]!.at;
  let wall = Date.now();
  for (const call of calls) {
    const started = Date.now();
    const gap = Math.max(0, Math.round((call.at - past - (started - wall)) / 1000));
    for (const side of sides) ageWaits(side.session, gap);
    await compare(call, sides[0]!, sides[1]!);
    past = call.at;
    wall = started;
  }
}

const jobs: (() => Promise<void>)[] = [];
const seenIds = new Set<string>();
const seenCalls = new Set<string>();
const plain: Side[] = [oldDir, newDir].map((bin, i) => ({ bin, session: join(work, `plain-${i}`) }));
let sessions = 0;
for (const path of new Bun.Glob("**/*.jsonl").scanSync({ cwd: values.root, absolute: true })) {
  if (Bun.file(path).lastModified < since) continue;
  const calls = await readCalls(path, seenIds);
  if (calls.length === 0) continue;
  sessions++;
  const waits: Call[] = [];
  for (const call of calls) {
    if (call.tool === "Bash" && String(call.input.command).includes("sleep")) {
      waits.push(call);
      continue;
    }
    const key = Bun.hash(JSON.stringify([call.tool, call.input, call.cwd, call.id.startsWith("repl_")])).toString();
    if (seenCalls.has(key)) continue;
    seenCalls.add(key);
    jobs.push(() => compare(call, plain[0]!, plain[1]!));
  }
  if (waits.length > 0) {
    const name = `session-${sessions}`;
    jobs.push(() => compareWaits(waits, name));
  }
}
await Promise.all(
  Array.from({ length: WORKERS }, async () => {
    for (let job = jobs.pop(); job; job = jobs.pop()) await job();
  }),
);

const SECRET = /\b(?:sk-|gh[pousr]_|github_pat_|xox[a-z]-|AKIA|eyJ)[\w.-]{8,}|((?:token|secret|password|passwd|api_?key|authorization)["']?\s*[=:]\s*)(?:bearer\s+)?[^\s"']+/gi;
const short = (text: string, max = 150) => {
  const line = text.replace(SECRET, (_, label) => `${label ?? ""}[hidden]`).replace(/\s+/g, " ").trim();
  return line.length > max ? `${line.slice(0, max)}...` : line;
};
const around = (text: string, other: string) => {
  let at = 0;
  while (at < text.length && text[at] === other[at]) at++;
  const from = Math.max(0, at - 40);
  return `${from > 0 ? "..." : ""}${short(text.replace(SECRET, (_, label) => `${label ?? ""}[hidden]`).slice(from))}`;
};
const typed = (call: Call) => short(String(call.input[HOOKS[call.tool]!.field]));
const place = (call: Call) => `${new Date(call.at).toISOString().slice(0, 10)} ${basename(call.cwd)}`;
const ruleOf = (reason: string) => short(reason, 90).replace(/\d+/g, "N");

function report(title: string, list: Change[], group: (change: Change) => string, detail: (change: Change) => string[]) {
  if (list.length === 0) return;
  console.log(`\n${title}: ${list.length}`);
  const groups = Map.groupBy(list, group);
  for (const [name, members] of [...groups].sort((a, b) => b[1].length - a[1].length)) {
    console.log(`  ${members.length} x ${name}`);
    const recent = members.sort((a, b) => b.call.at - a.call.at);
    for (const change of recent.slice(0, examples)) {
      console.log(`      ${place(change.call)}  ${typed(change.call)}`);
      for (const line of detail(change)) console.log(`        ${line}`);
    }
    if (members.length > examples) console.log(`      and ${members.length - examples} more`);
  }
}

const crashed = changes.filter((change) => change.after.kind === "crash");
const blocked = changes.filter((change) => change.after.kind === "deny" && change.before.kind !== "deny");
const freed = changes.filter((change) => change.before.kind === "deny" && (change.after.kind === "allow" || change.after.kind === "rewrite"));
const rewritten = changes.filter((change) => !crashed.includes(change) && !blocked.includes(change) && !freed.includes(change));
const worked = blocked.filter((change) => change.call.failed === false).length;

console.log(`Tried ${tried} past calls from ${sessions} sessions in the last ${days} days. Nothing was run, only judged.`);
if (changes.length === 0) console.log("No change on these calls. If the new rule is about something rare, try more days.");
report("CRASHED", crashed, (change) => short(change.after.text, 90), () => []);
report("NEWLY BLOCKED", blocked, (change) => ruleOf(change.after.text), () => []);
if (blocked.length > 0) console.log(`  ${worked} of these ${blocked.length} ran without an error back then. Check that blocking them is fair.`);
report("NO LONGER BLOCKED", freed, (change) => ruleOf(change.before.text), () => []);
report("REWRITTEN DIFFERENTLY", rewritten, (change) => `${change.before.kind} -> ${change.after.kind}`, (change) => {
  const source = String(change.call.input[HOOKS[change.call.tool]!.field]);
  const was = change.before.kind === "rewrite" ? change.before.text : source;
  const now = change.after.kind === "rewrite" ? change.after.text : source;
  return [`old: ${around(was, now)}`, `new: ${around(now, was)}`];
});
process.exit(crashed.length > 0 ? 1 : 0);

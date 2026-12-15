import { spawnSync } from "node:child_process";
import { randomUUID } from "node:crypto";
import { lstatSync, readFileSync } from "node:fs";
import { dirname, isAbsolute, join } from "node:path";

const executable = "@atel@";
const instancesKey = Symbol.for("atel.omp.auto.instances");

type AgentContext = { id?: string; parentId?: string };
type ExtensionContext = {
  cwd: string;
  sessionManager: { getSessionId(): string };
  agent?: AgentContext;
};
type ExtensionEvent = { type: string; [key: string]: unknown };
type ExtensionAPI = {
  on(event: string, handler: (event: ExtensionEvent, ctx: ExtensionContext) => unknown): unknown;
};

function discover(cwd: string): string {
  for (let root = cwd; isAbsolute(root); root = dirname(root)) {
    const dir = join(root, ".atel");
    const marker = lstatSync(dir, { throwIfNoEntry: false });
    if (marker && !marker.isDirectory()) return "";
    const db = marker && lstatSync(join(dir, "events.sqlite"), { throwIfNoEntry: false });
    if (db) return db.isFile() ? root : "";
    if (dirname(root) === root) break;
  }
  return "";
}

function localAdapter(cwd: string): boolean {
  const path = join(cwd, ".omp", "extensions", "atel.ts");
  return (
    !!lstatSync(path, { throwIfNoEntry: false })?.isFile() &&
    readFileSync(path, "utf8").startsWith("// atel-adapter=1\n")
  );
}

export default function atelAuto(pi: ExtensionAPI) {
  if (process.env.ATEL_CAPTURE_STATUS_DIR) return;
  const globals = globalThis as typeof globalThis & { [instancesKey]?: WeakSet<object> };
  const seen = (globals[instancesKey] ??= new WeakSet<object>());
  if (seen.has(pi)) return;
  seen.add(pi);

  let checked = false;
  let project = "";
  let session = randomUUID();

  function resolveProject(cwd: string) {
    checked = true;
    project = discover(cwd);
    if (project && localAdapter(cwd)) project = "";
  }

  function record(event: ExtensionEvent, ctx: ExtensionContext) {
    if (!checked) resolveProject(ctx.cwd);
    if (!project) return;
    const args = [
      "--project",
      project,
      "ingest",
      "--harness",
      "omp",
      "--session",
      session,
      "--source-session",
      ctx.sessionManager.getSessionId(),
      "--cwd",
      ctx.cwd,
    ];
    if (ctx.agent?.id) args.push("--agent", ctx.agent.id);
    if (ctx.agent?.parentId) args.push("--parent-agent", ctx.agent.parentId);
    const result = spawnSync(executable, args, {
      input: JSON.stringify(event),
      encoding: "utf8",
      timeout: 10000,
      maxBuffer: 1024 * 1024,
      stdio: ["pipe", "ignore", "pipe"],
      shell: false,
    });
    if (result.error || result.status !== 0) {
      process.stderr.write(`atel: failed to record omp ${event.type}\n`);
    }
  }

  pi.on("session_start", (event, ctx) => {
    resolveProject(ctx.cwd);
    if (!project) return;
    session = randomUUID();
    record(event, ctx);
  });

  const events = [
    "session_before_switch",
    "session_switch",
    "session_before_branch",
    "session_branch",
    "session_before_tree",
    "session_tree",
    "session_before_compact",
    "session.compacting",
    "session_compact",
    "session_shutdown",
    "before_provider_request",
    "after_provider_response",
    "before_agent_start",
    "before_subagent_spawn",
    "agent_start",
    "agent_end",
    "session_stop",
    "turn_start",
    "turn_end",
    "message_start",
    "message_end",
    "tool_call",
    "tool_result",
    "tool_execution_start",
    "tool_execution_update",
    "tool_execution_end",
    "tool_approval_requested",
    "tool_approval_resolved",
    "auto_compaction_start",
    "auto_compaction_end",
    "auto_retry_start",
    "auto_retry_end",
    "input",
    "user_bash",
    "user_python",
  ];
  if (process.env.ATEL_FULL_CONTEXT === "1") events.push("context");
  for (const name of events) pi.on(name, record);
}

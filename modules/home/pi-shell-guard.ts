import { spawnSync } from "node:child_process";

const AGY_GUARD = "@agyGuard@";
const DIRECT_BATCH_THRESHOLD = 3;
const BATCHABLE = new Set(["read", "bash"]);

type ToolCallEvent = {
  toolName: string;
  input?: Record<string, unknown>;
  parentToolCallId?: string;
};
type ToolResultEvent = {
  toolName: string;
  parentToolCallId?: string;
  content?: Array<{ type: string; text?: string }>;
  isError?: boolean;
};
type Context = { cwd?: string };

function runGuard(cwd: string, payload: object) {
  const result = spawnSync(AGY_GUARD, [], {
    cwd,
    input: JSON.stringify(payload),
    encoding: "utf8",
    timeout: 10_000,
  });
  if (result.error) return null;
  const out = (result.stdout || "").trim();
  if (!out) return null;
  try {
    return JSON.parse(out);
  } catch {
    return null;
  }
}

export default function (pi: {
  on(event: string, handler: (event: any, ctx: Context) => unknown): unknown;
}) {
  let directCount = 0;
  let nudgedThisTurn = false;

  pi.on("session_start", (_event: unknown, ctx: Context) => {
    const cwd = ctx.cwd ?? process.cwd();
    runGuard(cwd, { hookEventName: "SessionStart", workspacePaths: [cwd] });
  });

  pi.on("turn_start", () => {
    directCount = 0;
    nudgedThisTurn = false;
  });

  pi.on("tool_call", (event: ToolCallEvent, ctx: Context) => {
    if (!event.parentToolCallId && BATCHABLE.has(event.toolName)) {
      directCount += 1;
    }
    if (event.toolName !== "bash") return;
    const command = event.input?.command;
    if (typeof command !== "string" || !command) return;

    const cwd = ctx.cwd ?? process.cwd();
    const verdict = runGuard(cwd, {
      toolCall: { name: "run_command", args: { CommandLine: command } },
      workspacePaths: [cwd],
    });
    if (!verdict) return;

    if (verdict.decision === "deny") {
      return {
        block: true,
        reason: verdict.reason || "Blocked by shell-guard",
      };
    }
    let rewritten = verdict.overwrite?.CommandLine;
    if (typeof rewritten === "string" && rewritten) {
      if (/(^|[;&|(\n]\s*)cd(?=\s)/.test(command)) {
        rewritten = rewritten.replace(/(^|[;&|(\n]\s*)z(?=\s)/g, "$1cd");
      }
      if (rewritten !== command && event.input) {
        event.input.command = rewritten;
      }
    }
  });

  pi.on("tool_result", (event: ToolResultEvent) => {
    if (
      event.parentToolCallId ||
      event.isError ||
      nudgedThisTurn ||
      !BATCHABLE.has(event.toolName) ||
      directCount < DIRECT_BATCH_THRESHOLD
    ) {
      return;
    }
    nudgedThisTurn = true;
    const note = {
      type: "text",
      text: "\n[codemode] Multiple serial direct calls in one turn: batch remaining independent reads, searches (fff/codedb/vesalius), or bash checks in one codemode Promise.allSettled script.",
    };
    return {
      content: [...(event.content ?? []), note],
    };
  });
}

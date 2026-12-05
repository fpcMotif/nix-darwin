import { spawnSync } from "node:child_process";
import { appendFileSync, existsSync, mkdirSync, readFileSync, readdirSync } from "node:fs";
import { dirname, join } from "node:path";

export type Skill = { name: string; description: string };
export type RepoKind = "vesalius" | "codedb";
export type Pick = { name: string; p: number };
export type Route = { skills: Pick[]; search: { intent: CodeIntent; p: number }[] };

type NoulAnswer = { type: "noul"; noul: number };
type ChoiceAnswer = { type: "choice"; choice: string; probabilities: Record<string, number> };
type Answer = NoulAnswer | ChoiceAnswer;

const ENDPOINT = "https://generativelanguage.googleapis.com/v1beta/decisions";
const MODEL = "gemini-decision-1";
const KEYCHAIN_SERVICE = "gemini-api-key";
const TIMEOUT_MS = 2_500;
const MAX_PROMPT_CHARS = 8_000;
const MAX_DESCRIPTION_CHARS = 400;
const MIN_PROMPT_CHARS = 12;
export const SKILL_THRESHOLD = 0.6;
export const NONE_CEILING = 0.5;
export const INTENT_THRESHOLD = 0.2;
export const MAX_SKILLS = 3;
export const MAX_INTENTS = 2;

export const SEARCH_INTENTS = {
  none: "The request does not need to read or understand code in this repository.",
  recon: "Survey, audit, or get an overview of an unfamiliar codebase or a whole repository.",
  file_name: "Find a file whose name or path is known or partly known.",
  identifier: "Find where an identifier, string, config key, or error message appears.",
  symbol: "Explain one named function, type, or module: its definition, callers, or imports.",
  feature: "Find all code behind a feature or behavior described in plain words.",
  call_chain: "Trace how control flows from one function to another.",
} as const;
export type SearchIntent = keyof typeof SEARCH_INTENTS;
export type CodeIntent = Exclude<SearchIntent, "none">;

const SEARCH_HINTS: Record<CodeIntent, Record<RepoKind, string>> = {
  recon: {
    vesalius: "Vesalius `architecture`, then `outline` on long files.",
    codedb: "CodeDB `codedb_list_dir` (or `codedb <repo> tree`), then `outline` on long files.",
  },
  file_name: {
    vesalius: "FFF `find_files` with one or two terms.",
    codedb: "FFF `find_files` with one or two terms.",
  },
  identifier: {
    vesalius: "FFF `grep`, with spellings batched in one `multi_grep`.",
    codedb: "FFF `grep`, with spellings batched in one `multi_grep`.",
  },
  symbol: {
    vesalius: "Vesalius `usages` for callers and imports, CodeDB `codedb_explain` for the definition.",
    codedb: "CodeDB `codedb_explain` with `project=<repo>`.",
  },
  feature: {
    vesalius: "Vesalius `feature_map` with the question in plain words.",
    codedb: "CodeDB `codedb_context` with `semantic=local`.",
  },
  call_chain: {
    vesalius: "CodeDB `codedb_callpath`.",
    codedb: "CodeDB `codedb_callpath`.",
  },
};

const isRecord = (value: unknown): value is Record<string, unknown> =>
  typeof value === "object" && value !== null && !Array.isArray(value);

export function parseSkill(markdown: string): Skill | undefined {
  const match = /^---\r?\n([\s\S]*?)\r?\n---/.exec(markdown);
  if (!match) return undefined;
  const front: unknown = Bun.YAML.parse(match[1]);
  if (!isRecord(front) || typeof front.name !== "string" || typeof front.description !== "string") return undefined;
  return { name: front.name, description: front.description.trim().slice(0, MAX_DESCRIPTION_CHARS) };
}

export function loadSkills(dir: string): Skill[] {
  if (!existsSync(dir)) return [];
  return readdirSync(dir)
    .filter((entry) => !entry.startsWith("."))
    .flatMap((entry) => {
      const file = join(dir, entry, "SKILL.md");
      if (!existsSync(file)) return [];
      const skill = parseSkill(readFileSync(file, "utf8"));
      return skill ? [skill] : [];
    })
    .sort((a, b) => a.name.localeCompare(b.name));
}

export function repoKind(cwd: string): RepoKind {
  for (let dir = cwd; ; dir = dirname(dir)) {
    if (["tsconfig.json", "package.json", "Package.swift"].some((marker) => existsSync(join(dir, marker)))) return "vesalius";
    if (existsSync(join(dir, ".git")) || existsSync(join(dir, ".jj")) || dirname(dir) === dir) return "codedb";
  }
}

export function shouldRoute(prompt: string): boolean {
  const text = prompt.trim();
  return text.length >= MIN_PROMPT_CHARS && !text.startsWith("/");
}

export function buildRequest(prompt: string, skills: Skill[]) {
  const questions: Record<string, unknown> = {
    search: {
      type: "choice",
      instructions: "Which code search does a coding agent need first to answer this request?",
      criteria: SEARCH_INTENTS,
    },
  };
  skills.forEach((skill, index) => {
    questions[`skill_${index}`] = {
      type: "noul",
      instructions: `Should a coding agent load the "${skill.name}" skill for this request? The skill says: ${skill.description}`,
    };
  });
  return {
    model: MODEL,
    input: `Request a user sent to a coding agent:\n${prompt.slice(0, MAX_PROMPT_CHARS)}`,
    questions,
  };
}

function isAnswer(value: unknown): value is Answer {
  if (!isRecord(value)) return false;
  if (value.type === "noul") return typeof value.noul === "number";
  return value.type === "choice" && typeof value.choice === "string" && isRecord(value.probabilities);
}

export function interpret(response: unknown, skills: Skill[]): Route {
  const answers = isRecord(response) && isRecord(response.answers) ? response.answers : {};
  const picks = skills
    .flatMap((skill, index) => {
      const answer = answers[`skill_${index}`];
      return isAnswer(answer) && answer.type === "noul" && answer.noul >= SKILL_THRESHOLD
        ? [{ name: skill.name, p: answer.noul }]
        : [];
    })
    .sort((a, b) => b.p - a.p)
    .slice(0, MAX_SKILLS);
  const search = answers.search;
  if (!isAnswer(search) || search.type !== "choice") return { skills: picks, search: [] };
  const probability = (intent: SearchIntent) => {
    const p = search.probabilities[intent];
    return typeof p === "number" ? p : 0;
  };
  if (probability("none") >= NONE_CEILING) return { skills: picks, search: [] };
  const intents = (Object.keys(SEARCH_HINTS) as CodeIntent[])
    .map((intent) => ({ intent, p: probability(intent) }))
    .filter((pick) => pick.p >= INTENT_THRESHOLD)
    .sort((a, b) => b.p - a.p)
    .slice(0, MAX_INTENTS);
  return { skills: picks, search: intents };
}

export function render(route: Route, kind: RepoKind): string | undefined {
  const lines: string[] = [];
  if (route.skills.length > 0) {
    const names = route.skills.map((pick) => `${pick.name} (${pick.p.toFixed(2)})`).join(", ");
    lines.push(`- Skills that may fit: ${names}. Load one only if it matches the task.`);
  }
  for (const pick of route.search) {
    lines.push(`- Code search (${pick.intent}, ${pick.p.toFixed(2)}): ${SEARCH_HINTS[pick.intent][kind]}`);
  }
  return lines.length > 0 ? ["prompt-router (Gemini Decision 1) suggests:", ...lines].join("\n") : undefined;
}

function apiKey(): string | undefined {
  const env = process.env.GEMINI_API_KEY?.trim();
  if (env) return env;
  const result = spawnSync("security", ["find-generic-password", "-s", KEYCHAIN_SERVICE, "-w"], { encoding: "utf8" });
  const key = result.status === 0 ? result.stdout.trim() : "";
  return key || undefined;
}

function log(entry: Record<string, unknown>) {
  const dir = join(process.env.XDG_STATE_HOME || join(process.env.HOME ?? "", ".local/state"), "prompt-router");
  try {
    mkdirSync(dir, { recursive: true });
    appendFileSync(join(dir, "log.jsonl"), `${JSON.stringify({ at: new Date().toISOString(), ...entry })}\n`);
  } catch {}
}

export type Deps = {
  key: () => string | undefined;
  skillsDir: string;
  fetch: typeof fetch;
  log: (entry: Record<string, unknown>) => void;
};

export async function run(stdin: string, deps: Deps): Promise<string | undefined> {
  const hook: unknown = JSON.parse(stdin);
  if (!isRecord(hook) || typeof hook.prompt !== "string" || !shouldRoute(hook.prompt)) return undefined;
  const key = deps.key();
  if (!key) return undefined;
  const skills = loadSkills(deps.skillsDir);
  const started = performance.now();
  const response = await deps.fetch(ENDPOINT, {
    method: "POST",
    headers: { "content-type": "application/json", "x-goog-api-key": key },
    body: JSON.stringify(buildRequest(hook.prompt, skills)),
    signal: AbortSignal.timeout(TIMEOUT_MS),
  });
  const ms = Math.round(performance.now() - started);
  if (!response.ok) {
    deps.log({ ms, status: response.status });
    return undefined;
  }
  const route = interpret(await response.json(), skills);
  deps.log({ ms, status: response.status, skills: route.skills, search: route.search });
  const cwd = typeof hook.cwd === "string" ? hook.cwd : process.cwd();
  const context = render(route, repoKind(cwd));
  return context
    ? JSON.stringify({ hookSpecificOutput: { hookEventName: "UserPromptSubmit", additionalContext: context } })
    : undefined;
}

if (import.meta.main && process.env.PROMPT_ROUTER_OFF !== "1") {
  const deps: Deps = {
    key: apiKey,
    skillsDir: join(process.env.HOME ?? "", ".claude/skills"),
    fetch,
    log,
  };
  try {
    const output = await run(await Bun.stdin.text(), deps);
    if (output) process.stdout.write(output);
  } catch (error) {
    log({ error: error instanceof Error ? error.message : String(error) });
  }
}

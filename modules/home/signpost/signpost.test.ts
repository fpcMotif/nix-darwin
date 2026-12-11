import { afterAll, describe, expect, test } from "bun:test";
import { chmodSync, mkdirSync, mkdtempSync, readFileSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const binary = process.env.SIGNPOST_BIN!;

let reply: () => Response = () => Response.json({});
const requests: Record<string, any>[] = [];
const server = Bun.serve({
  port: 0,
  async fetch(req) {
    requests.push({ key: req.headers.get("x-goog-api-key"), body: JSON.parse(await req.text()) });
    return reply();
  },
});
afterAll(() => server.stop(true));

const noul = (p: number) => ({ type: "noul", noul: p, confidence: p });
const choice = (probabilities: Record<string, number>) => {
  const [top] = Object.entries(probabilities).sort((a, b) => b[1] - a[1]);
  return { type: "choice", choice: top[0], probabilities, confidence: top[1] };
};

function tempDir(): string {
  return mkdtempSync(join(tmpdir(), "signpost-"));
}

function writeSkill(root: string, dir: string, front: string) {
  mkdirSync(join(root, dir), { recursive: true });
  writeFileSync(join(root, dir, "SKILL.md"), `---\n${front}\n---\n\n# Body\n`);
}

function homeWith(skills: Record<string, string>): string {
  const home = tempDir();
  for (const [dir, front] of Object.entries(skills)) writeSkill(join(home, ".claude/skills"), dir, front);
  mkdirSync(join(home, ".claude/skills"), { recursive: true });
  return home;
}

const noKeychain = tempDir();
writeFileSync(join(noKeychain, "security"), "#!/bin/sh\nexit 44\n");
chmodSync(join(noKeychain, "security"), 0o755);

const fourSkills = homeWith(Object.fromEntries(["alpha", "beta", "gamma", "delta"].map((name) => [name, `name: ${name}\ndescription: ${name} skill`])));
const codedbRepo = tempDir();
mkdirSync(join(codedbRepo, ".git"));
mkdirSync(join(codedbRepo, "modules"));

type Call = { output: string; requests: Record<string, any>[]; log: Record<string, any>[] };

async function route(prompt: string, opts: { home?: string; cwd?: string; key?: string | null; answer?: unknown; status?: number } = {}): Promise<Call> {
  const home = opts.home ?? fourSkills;
  const state = tempDir();
  reply = () => new Response(JSON.stringify(opts.answer ?? {}), { status: opts.status ?? 200 });
  requests.length = 0;
  const env: Record<string, string> = { HOME: home, XDG_STATE_HOME: state, SIGNPOST_ENDPOINT: server.url.href, PATH: `${noKeychain}:/usr/bin:/bin` };
  if (opts.key !== null) env.GEMINI_API_KEY = opts.key ?? "test-key";
  const proc = Bun.spawn([binary], {
    stdin: Buffer.from(JSON.stringify({ hook_event_name: "UserPromptSubmit", prompt, cwd: opts.cwd ?? codedbRepo })),
    stdout: "pipe",
    env,
  });
  const output = await new Response(proc.stdout).text();
  expect(await proc.exited).toBe(0);
  let log: Record<string, any>[] = [];
  try {
    log = readFileSync(join(state, "signpost/log.jsonl"), "utf8").trim().split("\n").map((line) => JSON.parse(line));
  } catch {}
  return { output, requests: [...requests], log };
}

const context = (call: Call): string | undefined =>
  call.output ? JSON.parse(call.output).hookSpecificOutput.additionalContext : undefined;

const skillNames = (call: Call): string[] =>
  Object.entries(call.requests[0].body.questions)
    .filter(([key]) => key.startsWith("skill_"))
    .map(([, q]: [string, any]) => /load the "(.*)" skill/.exec(q.instructions)![1]);

const question = "what does parseSkill return for folded YAML?";

describe("skill frontmatter", () => {
  test("reads quoted and folded descriptions", async () => {
    const home = homeWith({
      how: 'name: how\ndescription: "Use for \\"how\\" questions."',
      clean: "name: clean\ndescription: >-\n  Polish your\n  own diff.",
    });
    const call = await route(question, { home });
    const instructions = Object.values(call.requests[0].body.questions).map((q: any) => q.instructions);
    expect(instructions).toContain('Should a coding agent load the "how" skill for this request? The skill says: Use for "how" questions.');
    expect(instructions).toContain('Should a coding agent load the "clean" skill for this request? The skill says: Polish your own diff.');
  });

  test("skips files without frontmatter or description, hidden folders, and folders without SKILL.md", async () => {
    const home = homeWith({ zeta: "name: zeta\ndescription: z", eta: "name: eta\ndescription: e", ".trash": "name: trashed\ndescription: t", nodesc: "name: x" });
    mkdirSync(join(home, ".claude/skills/empty"));
    mkdirSync(join(home, ".claude/skills/plain"));
    writeFileSync(join(home, ".claude/skills/plain/SKILL.md"), "# no frontmatter");
    expect(skillNames(await route(question, { home }))).toEqual(["eta", "zeta"]);
  });

  test("sorts names the way localeCompare does", async () => {
    const home = homeWith({ "a-b": "name: a-b\ndescription: h", a_b: "name: a_b\ndescription: u", ab: "name: ab\ndescription: p", Up: "name: Up\ndescription: c" });
    expect(skillNames(await route(question, { home }))).toEqual(["a_b", "a-b", "ab", "Up"]);
  });
});

test("the request asks one yes/no question per skill and one search choice", async () => {
  const call = await route("fix it now, the build fails");
  const { body, key } = call.requests[0];
  expect(key).toBe("test-key");
  expect(body.model).toBe("gemini-decision-1");
  expect(Object.keys(body.questions).sort()).toEqual(["search", "skill_0", "skill_1", "skill_2", "skill_3"]);
  expect(body.questions.skill_2.type).toBe("noul");
  expect(body.questions.search.type).toBe("choice");
  expect(body.input).toContain("fix it now, the build fails");
});

describe("interpreting the answer", () => {
  test("keeps at most three skills at or above the threshold, best first", async () => {
    const call = await route(question, {
      answer: { answers: { skill_0: noul(0.65), skill_1: noul(0.99), skill_2: noul(0.8), skill_3: noul(0.7), search: choice({ none: 0.9, feature: 0.1 }) } },
    });
    expect(skillNames(call)).toEqual(["alpha", "beta", "delta", "gamma"]);
    expect(context(call)).toContain("- Skills that may fit: beta (0.99), delta (0.80), gamma (0.70). Load one only if it matches the task.");
  });

  test("drops skills below the threshold", async () => {
    expect(context(await route(question, { answer: { answers: { skill_0: noul(0.3), skill_1: noul(0.59) } } }))).toBeUndefined();
  });

  test("gives no search hint when the prompt does not need code", async () => {
    expect(context(await route(question, { answer: { answers: { search: choice({ none: 0.8, symbol: 0.2 }) } } }))).toBeUndefined();
  });

  test("lists up to two code intents when code is needed, even if none of them wins outright", async () => {
    const call = await route(question, { answer: { answers: { search: choice({ none: 0.01, feature: 0.46, identifier: 0.25, symbol: 0.16, recon: 0.12 }) } } });
    const lines = context(call)!.split("\n").filter((line) => line.startsWith("- Code search"));
    expect(lines.map((line) => /\((\w+),/.exec(line)![1])).toEqual(["feature", "identifier"]);
  });

  test("tolerates a malformed response", async () => {
    expect((await route(question, { answer: { error: "x" } })).output).toBe("");
    expect((await route(question, { answer: { answers: { skill_0: "yes", search: { type: "choice" } } } })).output).toBe("");
  });

  test("rounds half up like toFixed", async () => {
    expect(context(await route(question, { answer: { answers: { skill_0: noul(0.625) } } }))).toContain("alpha (0.63)");
  });
});

test("names Vesalius in a TypeScript repo and CodeDB elsewhere", async () => {
  const ts = tempDir();
  writeFileSync(join(ts, "package.json"), "{}");
  mkdirSync(join(ts, "src/deep"), { recursive: true });
  const answer = { answers: { search: choice({ none: 0.1, feature: 0.6 }) } };
  expect(context(await route(question, { cwd: join(ts, "src/deep"), answer }))).toContain("`vesalius feature-map --repo <repo>`");
  expect(context(await route(question, { cwd: join(codedbRepo, "modules"), answer }))).toContain("`codedb <repo> context --local`");
});

describe("running as a hook", () => {
  const answer = { answers: { skill_0: noul(0.9), search: choice({ none: 0.05, symbol: 0.9, identifier: 0.05 }) } };

  test("emits additionalContext for a code question and logs the route", async () => {
    const call = await route(question, { answer });
    const parsed = JSON.parse(call.output);
    expect(parsed.hookSpecificOutput.hookEventName).toBe("UserPromptSubmit");
    expect(parsed.hookSpecificOutput.additionalContext).toContain("alpha (0.90)");
    expect(parsed.hookSpecificOutput.additionalContext).toContain("`codedb <repo> explain NAME`");
    expect(call.log).toHaveLength(1);
    expect(call.log[0].at).toMatch(/^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z$/);
    expect(call.log[0]).toMatchObject({ status: 200, skills: [{ name: "alpha", p: 0.9 }], search: [{ intent: "symbol", p: 0.9 }] });
  });

  test("skips slash commands and short prompts without calling the API", async () => {
    for (const prompt of ["/code-review since main, both axes please", "ok thanks", "为什么这个钩子很慢"]) {
      const call = await route(prompt, { answer });
      expect(call.output).toBe("");
      expect(call.requests).toHaveLength(0);
    }
  });

  test("counts prompt length in UTF-16 units", async () => {
    expect((await route("为什么这个钩子这么慢呢请帮我", { answer })).requests).toHaveLength(1);
  });

  test("stays silent without a key or on an API error", async () => {
    const noKey = await route("explain how the router works please", { key: null, answer });
    expect(noKey.output).toBe("");
    expect(noKey.requests).toHaveLength(0);
    const failing = await route("explain how the router works please", { status: 429, answer: "quota" });
    expect(failing.output).toBe("");
    expect(failing.log[0]).toMatchObject({ status: 429 });
  });
});

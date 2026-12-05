import { describe, expect, test } from "bun:test";
import { mkdirSync, mkdtempSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { buildRequest, interpret, loadSkills, parseSkill, render, repoKind, run, type Deps, type Skill } from "./prompt-router.ts";

const skills: Skill[] = ["alpha", "beta", "gamma", "delta"].map((name) => ({ name, description: `${name} skill` }));

const noul = (p: number) => ({ type: "noul", noul: p, confidence: p });
const choice = (probabilities: Record<string, number>) => {
  const [top] = Object.entries(probabilities).sort((a, b) => b[1] - a[1]);
  return { type: "choice", choice: top[0], probabilities, confidence: top[1] };
};

function tempDir(): string {
  return mkdtempSync(join(tmpdir(), "prompt-router-"));
}

function writeSkill(root: string, dir: string, front: string) {
  mkdirSync(join(root, dir), { recursive: true });
  writeFileSync(join(root, dir, "SKILL.md"), `---\n${front}\n---\n\n# Body\n`);
}

describe("parseSkill", () => {
  test("reads quoted and folded descriptions", () => {
    expect(parseSkill('---\nname: how\ndescription: "Use for \\"how\\" questions."\n---\n')).toEqual({
      name: "how",
      description: 'Use for "how" questions.',
    });
    expect(parseSkill("---\nname: clean\ndescription: >-\n  Polish your\n  own diff.\n---\n")).toEqual({
      name: "clean",
      description: "Polish your own diff.",
    });
  });

  test("rejects a file without frontmatter or description", () => {
    expect(parseSkill("# no frontmatter")).toBeUndefined();
    expect(parseSkill("---\nname: x\n---\n")).toBeUndefined();
  });
});

test("loadSkills skips hidden folders and folders without SKILL.md", () => {
  const root = tempDir();
  writeSkill(root, "zeta", "name: zeta\ndescription: z");
  writeSkill(root, "eta", "name: eta\ndescription: e");
  writeSkill(root, ".trash", "name: trashed\ndescription: t");
  mkdirSync(join(root, "empty"));
  expect(loadSkills(root).map((skill) => skill.name)).toEqual(["eta", "zeta"]);
});

test("buildRequest asks one yes/no question per skill and one search choice", () => {
  const request = buildRequest("fix it", skills);
  expect(Object.keys(request.questions).sort()).toEqual(["search", "skill_0", "skill_1", "skill_2", "skill_3"]);
  expect(request.questions.skill_2).toMatchObject({ type: "noul" });
  expect(request.questions.search).toMatchObject({ type: "choice" });
  expect(request.input).toContain("fix it");
});

describe("interpret", () => {
  test("keeps at most three skills at or above the threshold, best first", () => {
    const route = interpret(
      { answers: { skill_0: noul(0.65), skill_1: noul(0.99), skill_2: noul(0.8), skill_3: noul(0.7), search: choice({ none: 0.9, feature: 0.1 }) } },
      skills,
    );
    expect(route.skills.map((pick) => pick.name)).toEqual(["beta", "gamma", "delta"]);
  });

  test("drops skills below the threshold", () => {
    const route = interpret({ answers: { skill_0: noul(0.3), skill_1: noul(0.59) } }, skills);
    expect(route.skills).toEqual([]);
  });

  test("gives no search hint when the prompt does not need code", () => {
    expect(interpret({ answers: { search: choice({ none: 0.8, symbol: 0.2 }) } }, skills).search).toEqual([]);
  });

  test("lists up to two code intents when code is needed, even if none of them wins outright", () => {
    const route = interpret(
      { answers: { search: choice({ none: 0.01, feature: 0.46, identifier: 0.25, symbol: 0.16, recon: 0.12 }) } },
      skills,
    );
    expect(route.search.map((pick) => pick.intent)).toEqual(["feature", "identifier"]);
  });

  test("tolerates a malformed response", () => {
    expect(interpret({ error: "x" }, skills)).toEqual({ skills: [], search: [] });
    expect(interpret({ answers: { skill_0: "yes", search: { type: "choice" } } }, skills)).toEqual({ skills: [], search: [] });
  });
});

describe("render", () => {
  test("names Vesalius in a TypeScript repo and CodeDB elsewhere", () => {
    const route = { skills: [], search: [{ intent: "feature" as const, p: 0.6 }] };
    expect(render(route, "vesalius")).toContain("Vesalius `feature_map`");
    expect(render(route, "codedb")).toContain("CodeDB `codedb_context`");
  });

  test("returns nothing when there is nothing to suggest", () => {
    expect(render({ skills: [], search: [] }, "codedb")).toBeUndefined();
  });
});

test("repoKind detects a TypeScript or Swift project up to the repository root", () => {
  const ts = tempDir();
  writeFileSync(join(ts, "package.json"), "{}");
  mkdirSync(join(ts, "src/deep"), { recursive: true });
  expect(repoKind(join(ts, "src/deep"))).toBe("vesalius");

  const nix = tempDir();
  mkdirSync(join(nix, ".git"));
  mkdirSync(join(nix, "modules"));
  expect(repoKind(join(nix, "modules"))).toBe("codedb");
});

describe("run", () => {
  const skillsDir = tempDir();
  writeSkill(skillsDir, "how", "name: how\ndescription: explains code");
  const repo = tempDir();
  mkdirSync(join(repo, ".git"));

  function deps(overrides: Partial<Deps> = {}): Deps & { calls: number } {
    const state = { calls: 0 };
    return Object.assign(state, {
      key: () => "test-key",
      skillsDir,
      log: () => {},
      fetch: (async () => {
        state.calls += 1;
        return Response.json({ answers: { skill_0: noul(0.9), search: choice({ none: 0.05, symbol: 0.9, identifier: 0.05 }) } });
      }) as unknown as typeof fetch,
      ...overrides,
    });
  }

  const hook = (prompt: string) => JSON.stringify({ hook_event_name: "UserPromptSubmit", prompt, cwd: repo });

  test("emits additionalContext for a code question", async () => {
    const output = await run(hook("what does parseSkill return for folded YAML?"), deps());
    const parsed = JSON.parse(output ?? "{}");
    expect(parsed.hookSpecificOutput.hookEventName).toBe("UserPromptSubmit");
    expect(parsed.hookSpecificOutput.additionalContext).toContain("how (0.90)");
    expect(parsed.hookSpecificOutput.additionalContext).toContain("CodeDB `codedb_explain`");
  });

  test("skips slash commands and short prompts without calling the API", async () => {
    const d = deps();
    expect(await run(hook("/code-review since main, both axes please"), d)).toBeUndefined();
    expect(await run(hook("ok thanks"), d)).toBeUndefined();
    expect(d.calls).toBe(0);
  });

  test("stays silent without a key or on an API error", async () => {
    const noKey = deps({ key: () => undefined });
    expect(await run(hook("explain how the router works please"), noKey)).toBeUndefined();
    expect(noKey.calls).toBe(0);
    const failing = deps({ fetch: (async () => new Response("quota", { status: 429 })) as unknown as typeof fetch });
    expect(await run(hook("explain how the router works please"), failing)).toBeUndefined();
  });
});

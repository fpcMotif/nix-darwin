import { afterEach, expect, test } from "bun:test";
import { lstat, mkdir, mkdtemp, readFile, readlink, rm, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { defaultRuntime, resolveContext } from "../src/config.ts";
import { loadSkill } from "../src/load.ts";
import { addPack, listPacks, removePack } from "../src/pack.ts";
import { makeRecordingRunner } from "./support/doubles.ts";

const createdRoots: string[] = [];

afterEach(async () => {
  while (createdRoots.length > 0) {
    const root = createdRoots.pop();
    if (root) await rm(root, { recursive: true, force: true });
  }
});

async function makePackFixture() {
  const root = await mkdtemp(join(tmpdir(), "skill-pack-"));
  createdRoots.push(root);
  const home = join(root, "home");
  const repo = join(root, "repo");
  const gitCommon = join(repo, ".git");
  const packBase = join(home, ".local", "share", "skill-packs", "design");
  const configPath = join(home, ".config", "skill-router", "config.json");

  await Promise.all([
    mkdir(join(gitCommon, "info"), { recursive: true }),
    mkdir(join(packBase, "claude", "apple-design"), { recursive: true }),
    mkdir(join(packBase, "agents", "apple-design"), { recursive: true }),
    mkdir(join(packBase, "claude", "emil-prototype"), { recursive: true }),
    mkdir(join(packBase, "agents", "emil-prototype"), { recursive: true }),
    mkdir(join(home, ".config", "skill-router"), { recursive: true }),
  ]);

  await Promise.all([
    writeFile(join(gitCommon, "info", "exclude"), "# git exclude\n"),
    writeFile(
      join(packBase, "claude", "apple-design", "SKILL.md"),
      "---\nname: apple-design\ndescription: Apple web UI\n---\n# Apple\n",
    ),
    writeFile(
      join(packBase, "agents", "apple-design", "SKILL.md"),
      "---\nname: apple-design\ndescription: Apple web UI\n---\n# Apple\n",
    ),
    writeFile(
      join(packBase, "claude", "emil-prototype", "SKILL.md"),
      "---\nname: emil-prototype\ndescription: Prototype UI\ndisable-model-invocation: true\n---\n# Proto\n",
    ),
    writeFile(
      join(packBase, "agents", "emil-prototype", "SKILL.md"),
      "---\nname: emil-prototype\ndescription: Prototype UI\n---\n# Proto\n",
    ),
    writeFile(
      configPath,
      JSON.stringify({
        scopes: {
          repo: { precedence: 3, dirs: [".claude/skills", ".agents/skills"] },
          workspace: { precedence: 2, dirs: [] },
          user: { precedence: 1, dirs: [] },
        },
        agents: {},
        catalog: { maxEntries: 48, maxDescriptionChars: 220 },
      }),
    ),
  ]);

  const { runner, calls } = makeRecordingRunner((argv) => {
    if (argv.includes("--show-toplevel")) return { exitCode: 0, stdout: `${repo}\n` };
    if (argv.includes("--git-common-dir")) return { exitCode: 0, stdout: `${gitCommon}\n` };
    return { exitCode: 1, stdout: "" };
  });

  const ctx = await resolveContext(
    defaultRuntime({
      run: runner,
      env: { HOME: home },
      configPath,
    }),
  );

  return { root, home, repo, gitCommon, packBase, ctx, calls };
}

test("addPack links Claude and agents copies, updates git info exclude, and preserves committed repo skills", async () => {
  const fx = await makePackFixture();
  const committedDir = join(fx.repo, ".claude", "skills", "apple-design");
  await mkdir(committedDir, { recursive: true });
  await writeFile(join(committedDir, "SKILL.md"), "# Committed override\n");

  const added = await addPack(fx.repo, "design", { ctx: fx.ctx });

  expect(added.linked).toContain(".claude/skills/emil-prototype");
  expect(added.linked).toContain(".agents/skills/apple-design");
  expect(added.linked).toContain(".agents/skills/emil-prototype");
  expect(added.preserved).toEqual([".claude/skills/apple-design"]);

  expect((await lstat(committedDir)).isSymbolicLink()).toBe(false);
  expect(await readlink(join(fx.repo, ".claude", "skills", "emil-prototype"))).toBe(
    join(fx.packBase, "claude", "emil-prototype"),
  );
  expect(await readlink(join(fx.repo, ".agents", "skills", "emil-prototype"))).toBe(
    join(fx.packBase, "agents", "emil-prototype"),
  );

  const exclude = await readFile(join(fx.gitCommon, "info", "exclude"), "utf8");
  expect(exclude).toContain(".claude/skills/emil-prototype");
  expect(exclude).toContain(".agents/skills/apple-design");
  expect(exclude).not.toContain(".claude/skills/apple-design");

  const packs = await listPacks(fx.repo, fx.ctx);
  expect(packs).toEqual([
    {
      name: "design",
      skills: ["apple-design", "emil-prototype"],
      active: true,
    },
  ]);

  const removed = await removePack(fx.repo, "design", { ctx: fx.ctx });
  expect(removed.removed).toContain(".claude/skills/emil-prototype");
  expect(removed.removed).toContain(".agents/skills/apple-design");
  expect((await lstat(committedDir)).isDirectory()).toBe(true);

  const excludeAfter = await readFile(join(fx.gitCommon, "info", "exclude"), "utf8");
  expect(excludeAfter).not.toContain(".claude/skills/emil-prototype");
  expect(excludeAfter).not.toContain(".agents/skills/apple-design");
});

test("plugin pack toggles enabledPlugins in repo .claude/settings.local.json and loadSkill resolves unattached pack skills", async () => {
  const fx = await makePackFixture();

  const midSession = await loadSkill(fx.repo, "emil-prototype", fx.ctx);
  expect(midSession?.source).toBe("pack:emil-prototype");
  expect(midSession?.content).not.toContain("disable-model-invocation");

  await addPack(fx.repo, "stately", { ctx: fx.ctx });
  const localSettingsPath = join(fx.repo, ".claude", "settings.local.json");
  const enabledObj = JSON.parse(await readFile(localSettingsPath, "utf8")) as {
    enabledPlugins?: Record<string, boolean>;
  };
  expect(enabledObj.enabledPlugins?.["stately@stately"]).toBe(true);

  await removePack(fx.repo, "stately", { ctx: fx.ctx });
  const disabledObj = JSON.parse(await readFile(localSettingsPath, "utf8")) as {
    enabledPlugins?: Record<string, boolean>;
  };
  expect(disabledObj.enabledPlugins?.["stately@stately"]).toBeUndefined();

  const convexAgentsDir = join(fx.home, ".local", "share", "skill-packs", "convex", "agents", "design");
  await mkdir(convexAgentsDir, { recursive: true });
  await writeFile(join(convexAgentsDir, "SKILL.md"), "---\nname: design\ndescription: Convex\n---\n");
  await mkdir(join(fx.repo, ".claude"), { recursive: true });
  await writeFile(
    join(fx.repo, ".claude", "settings.json"),
    JSON.stringify({ enabledPlugins: { "convex@convex": true } }),
  );
  const packsWithProjectPlugin = await listPacks(fx.repo, fx.ctx);
  expect(packsWithProjectPlugin.find((p) => p.name === "convex")?.active).toBe(true);
});

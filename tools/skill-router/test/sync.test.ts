import { afterEach, expect, test } from "bun:test";
import { lstat, mkdir, mkdtemp, readdir, readFile, readlink, rm, symlink, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { defaultRuntime, resolveContext } from "../src/config.ts";
import { syncAgents } from "../src/sync.ts";
import { makeRecordingRunner } from "./support/doubles.ts";

type Fixture = { root: string; home: string; cwd: string; destRoot: string; configPath: string };

const createdRoots: string[] = [];

afterEach(async () => {
  while (createdRoots.length > 0) {
    const root = createdRoots.pop();
    if (root) await rm(root, { recursive: true, force: true });
  }
});

async function writeRepoSkill(fixture: Fixture, dirName: string, frontmatterName: string): Promise<string> {
  const dir = join(fixture.cwd, "skills", dirName);
  await mkdir(dir, { recursive: true });
  await writeFile(join(dir, "SKILL.md"), `---\nname: ${frontmatterName}\ndescription: Fixture skill\n---\n\n# Fixture\n`);
  return dir;
}

async function makeFixture(): Promise<Fixture> {
  const root = await mkdtemp(join(tmpdir(), "skill-router-sync-"));
  createdRoots.push(root);

  const home = join(root, "home");
  const cwd = join(root, "project");
  const destRoot = join(home, "agent-skills");
  const configDir = join(home, ".config", "skill-router");

  await mkdir(cwd, { recursive: true });
  await mkdir(destRoot, { recursive: true });
  await mkdir(configDir, { recursive: true });
  await writeFile(
    join(configDir, "config.json"),
    JSON.stringify({
      scopes: {
        repo: { precedence: 4, dirs: ["skills"] },
        workspace: { precedence: 3, dirs: [] },
        user: { precedence: 2, dirs: [] },
        package: { precedence: 1, provider: "intent" },
      },
      agents: { fixture: { dir: "${HOME}/agent-skills", mode: "filesystem" } },
      catalog: { maxEntries: 48, maxDescriptionChars: 220, intentRunner: "bunx @tanstack/intent@0.0.41", packageScope: false },
    }),
  );

  return { root, home, cwd, destRoot, configPath: join(configDir, "config.json") };
}

async function ctxOutsideGitRepo(fixture: Fixture) {
  const { runner } = makeRecordingRunner(() => ({ exitCode: 1, stdout: "" }));
  return resolveContext(
    defaultRuntime({
      run: runner,
      env: { HOME: fixture.home },
      configPath: fixture.configPath,
    }),
  );
}

async function pathExists(path: string): Promise<boolean> {
  try {
    await lstat(path);
    return true;
  } catch {
    return false;
  }
}

test("sync links a repo skill into the agent skills dir", async () => {
  const fixture = await makeFixture();
  const skillDir = await writeRepoSkill(fixture, "alpha", "alpha");

  const results = await syncAgents(fixture.cwd, { agents: ["fixture"], ctx: await ctxOutsideGitRepo(fixture) });

  expect(results).toEqual([{ agent: "fixture", linked: ["alpha"], skipped: [], refused: [] }]);
  expect(await readlink(join(fixture.destRoot, "alpha"))).toBe(skillDir);
});

test("sync replaces a stale symlink", async () => {
  const fixture = await makeFixture();
  const skillDir = await writeRepoSkill(fixture, "alpha", "alpha");
  const elsewhere = join(fixture.root, "elsewhere");
  await mkdir(elsewhere, { recursive: true });
  await symlink(elsewhere, join(fixture.destRoot, "alpha"), "dir");

  const results = await syncAgents(fixture.cwd, { agents: ["fixture"], ctx: await ctxOutsideGitRepo(fixture) });

  expect(results[0]?.linked).toEqual(["alpha"]);
  expect(await readlink(join(fixture.destRoot, "alpha"))).toBe(skillDir);
  expect(await pathExists(elsewhere)).toBe(true);
});

test("sync refuses a skill id that escapes the agent skills dir", async () => {
  const fixture = await makeFixture();
  await writeRepoSkill(fixture, "evil", "../../victim");
  const victim = join(fixture.root, "victim");
  await mkdir(victim, { recursive: true });
  await writeFile(join(victim, "keep.txt"), "keep");

  const results = await syncAgents(fixture.cwd, { agents: ["fixture"], ctx: await ctxOutsideGitRepo(fixture) });

  expect(results[0]?.linked).toEqual([]);
  expect(results[0]?.refused).toEqual(["../../victim"]);
  expect((await lstat(victim)).isDirectory()).toBe(true);
  expect(await pathExists(join(victim, "keep.txt"))).toBe(true);
});

test("sync refuses to replace a real directory", async () => {
  const fixture = await makeFixture();
  await writeRepoSkill(fixture, "alpha", "alpha");
  const existing = join(fixture.destRoot, "alpha");
  await mkdir(existing, { recursive: true });
  await writeFile(join(existing, "keep.txt"), "keep");

  const results = await syncAgents(fixture.cwd, { agents: ["fixture"], ctx: await ctxOutsideGitRepo(fixture) });

  expect(results[0]?.linked).toEqual([]);
  expect(results[0]?.refused).toEqual(["alpha"]);
  expect((await lstat(existing)).isSymbolicLink()).toBe(false);
  expect(await pathExists(join(existing, "keep.txt"))).toBe(true);
});

test("sync --dry-run reports the link without creating it", async () => {
  const fixture = await makeFixture();
  await writeRepoSkill(fixture, "alpha", "alpha");

  const results = await syncAgents(fixture.cwd, { agents: ["fixture"], dryRun: true, ctx: await ctxOutsideGitRepo(fixture) });

  expect(results[0]?.linked).toEqual(["alpha"]);
  expect(await pathExists(join(fixture.destRoot, "alpha"))).toBe(false);
});

test("sync refuses a skill named by an absolute path outside the agent skills dir", async () => {
  const fixture = await makeFixture();
  const victim = join(fixture.root, "victim");
  await mkdir(victim, { recursive: true });
  await writeFile(join(victim, "keep.txt"), "keep");
  await writeRepoSkill(fixture, "evil", victim);

  const results = await syncAgents(fixture.cwd, { agents: ["fixture"], ctx: await ctxOutsideGitRepo(fixture) });

  expect(results).toEqual([{ agent: "fixture", linked: [], skipped: [], refused: [victim] }]);
  expect((await lstat(victim)).isDirectory()).toBe(true);
  expect(await readdir(victim)).toEqual(["keep.txt"]);
  expect(await readdir(fixture.destRoot)).toEqual([]);
});

test("sync --dry-run reports unsafe names and real folders as refused and changes nothing", async () => {
  const fixture = await makeFixture();
  await writeRepoSkill(fixture, "alpha", "alpha");
  await writeRepoSkill(fixture, "evil", "../../victim");
  const victim = join(fixture.root, "victim");
  const existing = join(fixture.destRoot, "alpha");
  for (const dir of [victim, existing]) {
    await mkdir(dir, { recursive: true });
    await writeFile(join(dir, "keep.txt"), "keep");
  }

  const results = await syncAgents(fixture.cwd, { agents: ["fixture"], dryRun: true, ctx: await ctxOutsideGitRepo(fixture) });

  expect(results[0]?.linked).toEqual([]);
  expect(results[0]?.skipped).toEqual([]);
  expect(results[0]?.refused.toSorted()).toEqual(["../../victim", "alpha"]);
  expect(await readdir(fixture.destRoot)).toEqual(["alpha"]);
  expect(await readdir(existing)).toEqual(["keep.txt"]);
  expect(await readdir(victim)).toEqual(["keep.txt"]);
});

test("sync leaves the files in the old link target alone when it replaces a link", async () => {
  const fixture = await makeFixture();
  const skillDir = await writeRepoSkill(fixture, "alpha", "alpha");
  const elsewhere = join(fixture.root, "elsewhere");
  await mkdir(elsewhere, { recursive: true });
  await writeFile(join(elsewhere, "keep.txt"), "keep");
  await symlink(elsewhere, join(fixture.destRoot, "alpha"), "dir");

  await syncAgents(fixture.cwd, { agents: ["fixture"], ctx: await ctxOutsideGitRepo(fixture) });

  expect(await readlink(join(fixture.destRoot, "alpha"))).toBe(skillDir);
  expect(await readdir(elsewhere)).toEqual(["keep.txt"]);
  expect(await readFile(join(elsewhere, "keep.txt"), "utf8")).toBe("keep");
});

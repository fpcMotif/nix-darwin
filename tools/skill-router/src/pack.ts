import { lstat, mkdir, readdir, readlink, rm, symlink, writeFile } from "node:fs/promises";
import { dirname, join } from "node:path";
import { resolveContext } from "./config.ts";
import { findGitCommonDir, findGitRoot } from "./git.ts";
import type { RouterContext, RouterRuntime } from "./types.ts";

export type PackSummary = {
  name: string;
  skills: string[];
  active: boolean;
};

export type AddPackResult = {
  pack: string;
  repoRoot: string;
  linked: string[];
  preserved: string[];
  pluginToggled?: string;
};

export type RemovePackResult = {
  pack: string;
  repoRoot: string;
  removed: string[];
  pluginToggled?: string;
};

const PLUGIN_PACKS: Record<string, string> = {
  convex: "convex@convex",
  interfaces: "interfaces@interfaces",
  stately: "stately@stately",
};

function packsRoot(env: Record<string, string | undefined>): string {
  return join(env.HOME ?? "", ".local", "share", "skill-packs");
}

function isRecord(val: unknown): val is Record<string, unknown> {
  return typeof val === "object" && val !== null && !Array.isArray(val);
}

async function safeDirEntries(dir: string): Promise<string[]> {
  try {
    const entries = await readdir(dir);
    return entries.filter((name) => !name.startsWith(".")).sort();
  } catch {
    return [];
  }
}

async function pathKind(path: string): Promise<"missing" | "symlink" | "real"> {
  try {
    const st = await lstat(path);
    return st.isSymbolicLink() ? "symlink" : "real";
  } catch {
    return "missing";
  }
}

async function updateGitExclude(
  gitCommonDir: string | null,
  runtime: RouterRuntime,
  addEntries: string[],
  removeEntries: Set<string>,
  dryRun: boolean,
): Promise<void> {
  if (!gitCommonDir || dryRun) return;
  const excludePath = join(gitCommonDir, "info", "exclude");
  const current = (await runtime.readText(excludePath)) ?? "";
  const lines = current
    .split("\n")
    .filter((ln) => !removeEntries.has(ln.trim()));
  const existing = new Set(lines.map((ln) => ln.trim()));
  let changed = removeEntries.size > 0;

  for (const entry of addEntries) {
    if (!existing.has(entry)) {
      if (lines.length > 0 && lines[lines.length - 1] === "") {
        lines.splice(lines.length - 1, 0, entry);
      } else {
        lines.push(entry);
      }
      existing.add(entry);
      changed = true;
    }
  }

  if (!changed) return;
  await mkdir(dirname(excludePath), { recursive: true });
  const normalized = lines.join("\n").replace(/\n*$/, "\n");
  await writeFile(excludePath, normalized);
}

async function toggleLocalPlugin(
  repoRoot: string,
  runtime: RouterRuntime,
  pluginKey: string,
  enable: boolean,
  dryRun: boolean,
): Promise<void> {
  if (dryRun) return;
  const settingsPath = join(repoRoot, ".claude", "settings.local.json");
  const raw = await runtime.readText(settingsPath);
  let rootObj: Record<string, unknown> = {};
  if (raw !== null) {
    const parsed: unknown = JSON.parse(raw);
    if (isRecord(parsed)) rootObj = { ...parsed };
  }
  const existingPlugins = isRecord(rootObj.enabledPlugins) ? { ...rootObj.enabledPlugins } : {};
  if (enable) {
    existingPlugins[pluginKey] = true;
  } else {
    delete existingPlugins[pluginKey];
  }
  rootObj.enabledPlugins = existingPlugins;
  await mkdir(dirname(settingsPath), { recursive: true });
  await writeFile(settingsPath, `${JSON.stringify(rootObj, null, 2)}\n`);
}

async function isRepoPluginEnabled(
  repoRoot: string,
  runtime: RouterRuntime,
  pluginKey: string,
): Promise<boolean> {
  const [localRaw, projectRaw] = await Promise.all([
    runtime.readText(join(repoRoot, ".claude", "settings.local.json")),
    runtime.readText(join(repoRoot, ".claude", "settings.json")),
  ]);
  for (const raw of [localRaw, projectRaw]) {
    if (raw === null) continue;
    try {
      const parsed: unknown = JSON.parse(raw);
      if (
        isRecord(parsed) &&
        isRecord(parsed.enabledPlugins) &&
        parsed.enabledPlugins[pluginKey] === true
      ) {
        return true;
      }
    } catch {}
  }
  return false;
}

export async function listPacks(cwd: string, ctx?: RouterContext): Promise<PackSummary[]> {
  const resolved = ctx ?? (await resolveContext());
  const root = packsRoot(resolved.runtime.env);
  const repoRoot = (await findGitRoot(cwd, resolved.runtime.run)) ?? cwd;
  const names = await safeDirEntries(root);
  const summaries: PackSummary[] = [];

  for (const name of names) {
    const claudeDir = join(root, name, "claude");
    const agentsDir = join(root, name, "agents");
    const skillIds = Array.from(
      new Set([...(await safeDirEntries(claudeDir)), ...(await safeDirEntries(agentsDir))]),
    ).sort();
    if (skillIds.length === 0) continue;

    let active = false;
    for (const id of skillIds) {
      for (const rel of [join(".claude", "skills", id), join(".agents", "skills", id)]) {
        try {
          const target = await readlink(join(repoRoot, rel));
          if (target.startsWith(join(root, name))) {
            active = true;
            break;
          }
        } catch {}
      }
      if (active) break;
    }
    const pluginKey = PLUGIN_PACKS[name];
    if (!active && pluginKey) {
      active = await isRepoPluginEnabled(repoRoot, resolved.runtime, pluginKey);
    }

    summaries.push({ name, skills: skillIds, active });
  }

  return summaries;
}

export async function addPack(
  cwd: string,
  packName: string,
  opts: { dryRun?: boolean; ctx?: RouterContext } = {},
): Promise<AddPackResult> {
  const resolved = opts.ctx ?? (await resolveContext());
  const dryRun = opts.dryRun ?? false;
  const repoRoot = (await findGitRoot(cwd, resolved.runtime.run)) ?? cwd;
  const gitCommonDir = await findGitCommonDir(repoRoot, resolved.runtime.run);
  const packDir = join(packsRoot(resolved.runtime.env), packName);

  const [claudeIds, agentsIds] = await Promise.all([
    safeDirEntries(join(packDir, "claude")),
    safeDirEntries(join(packDir, "agents")),
  ]);
  const pluginKey = PLUGIN_PACKS[packName];

  if (claudeIds.length === 0 && agentsIds.length === 0 && !pluginKey) {
    const available = (await listPacks(cwd, resolved)).map((p) => p.name);
    const allNames = Array.from(new Set([...available, ...Object.keys(PLUGIN_PACKS)])).sort();
    throw new Error(`unknown skill pack '${packName}' (available: ${allNames.join(", ") || "none"})`);
  }

  const linked: string[] = [];
  const preserved: string[] = [];

  const pairs: Array<{ rel: string; src: string }> = [
    ...claudeIds.map((id) => ({ rel: `.claude/skills/${id}`, src: join(packDir, "claude", id) })),
    ...agentsIds.map((id) => ({ rel: `.agents/skills/${id}`, src: join(packDir, "agents", id) })),
  ];

  for (const { rel, src } of pairs) {
    const dest = join(repoRoot, rel);
    const kind = await pathKind(dest);
    if (kind === "real") {
      preserved.push(rel);
      continue;
    }
    if (!dryRun) {
      await mkdir(dirname(dest), { recursive: true });
      if (kind === "symlink") await rm(dest, { force: true });
      await symlink(src, dest, "dir");
    }
    linked.push(rel);
  }

  await updateGitExclude(gitCommonDir, resolved.runtime, linked, new Set(), dryRun);

  if (pluginKey) {
    await toggleLocalPlugin(repoRoot, resolved.runtime, pluginKey, true, dryRun);
  }

  return { pack: packName, repoRoot, linked, preserved, pluginToggled: pluginKey };
}

export async function removePack(
  cwd: string,
  packName: string,
  opts: { dryRun?: boolean; ctx?: RouterContext } = {},
): Promise<RemovePackResult> {
  const resolved = opts.ctx ?? (await resolveContext());
  const dryRun = opts.dryRun ?? false;
  const repoRoot = (await findGitRoot(cwd, resolved.runtime.run)) ?? cwd;
  const gitCommonDir = await findGitCommonDir(repoRoot, resolved.runtime.run);
  const packDir = join(packsRoot(resolved.runtime.env), packName);

  const [claudeIds, agentsIds] = await Promise.all([
    safeDirEntries(join(packDir, "claude")),
    safeDirEntries(join(packDir, "agents")),
  ]);
  const pluginKey = PLUGIN_PACKS[packName];

  const removed: string[] = [];
  const candidates = [
    ...claudeIds.map((id) => `.claude/skills/${id}`),
    ...agentsIds.map((id) => `.agents/skills/${id}`),
  ];

  for (const rel of candidates) {
    const dest = join(repoRoot, rel);
    try {
      const target = await readlink(dest);
      if (target.startsWith(packDir)) {
        if (!dryRun) await rm(dest, { force: true });
        removed.push(rel);
      }
    } catch {}
  }

  if (removed.length > 0) {
    await updateGitExclude(gitCommonDir, resolved.runtime, [], new Set(removed), dryRun);
  }

  if (pluginKey) {
    await toggleLocalPlugin(repoRoot, resolved.runtime, pluginKey, false, dryRun);
  }

  return { pack: packName, repoRoot, removed, pluginToggled: pluginKey };
}

export async function findPackSkillPath(query: string, runtime: RouterRuntime): Promise<string | null> {
  const bare = query.startsWith("pack:") ? query.slice(5) : query.includes(":") ? "" : query;
  if (!bare) return null;
  const root = packsRoot(runtime.env);
  const packs = await safeDirEntries(root);
  for (const pack of packs) {
    for (const variant of ["agents", "claude"]) {
      const candidate = join(root, pack, variant, bare, "SKILL.md");
      const text = await runtime.readText(candidate);
      if (text !== null) return candidate;
    }
  }
  return null;
}

import { lstat, mkdir, readlink, symlink, unlink } from "node:fs/promises";
import { basename, dirname, join } from "node:path";
import { expandPath, resolveContext } from "./config.ts";
import { discoverSkills } from "./discover.ts";
import type { RouterContext, SkillRecord } from "./types.ts";

type SyncOutcome = "linked" | "skipped" | "refused";

type SyncResult = {
  agent: string;
  linked: string[];
  skipped: string[];
  refused: string[];
};

async function exists(path: string): Promise<boolean> {
  try {
    await lstat(path);
    return true;
  } catch {
    return false;
  }
}

async function isSymlink(path: string): Promise<boolean | null> {
  try {
    return (await lstat(path)).isSymbolicLink();
  } catch {
    return null;
  }
}

function isSafeSkillId(id: string): boolean {
  return id !== "" && id !== "." && id !== ".." && id === basename(id) && !id.includes("\\");
}

async function ensureSymlink(target: string, linkPath: string, dryRun: boolean): Promise<SyncOutcome> {
  if (!(await exists(target))) return "skipped";

  const linkIsSymlink = await isSymlink(linkPath);
  if (linkIsSymlink === false) return "refused";
  if (linkIsSymlink && (await readlink(linkPath)) === target) return "skipped";

  if (dryRun) return "linked";

  await mkdir(dirname(linkPath), { recursive: true });
  if (linkIsSymlink) await unlink(linkPath);
  await symlink(target, linkPath, "dir");
  return "linked";
}

function skillsForAgent(skills: SkillRecord[], scopes: Set<string>): SkillRecord[] {
  return skills.filter((s) => scopes.has(s.scope) && s.path);
}

export async function syncAgents(
  cwd: string,
  opts: { agents?: string[]; scopes?: string[]; dryRun?: boolean; ctx?: RouterContext },
): Promise<SyncResult[]> {
  const ctx = opts.ctx ?? (await resolveContext());
  const { runtime, config } = ctx;
  const skills = await discoverSkills({ cwd, ctx });
  const scopeSet = new Set(opts.scopes ?? ["repo", "workspace"]);
  const agentNames = opts.agents ?? Object.keys(config.agents);
  const dryRun = opts.dryRun ?? false;
  const results: SyncResult[] = [];

  for (const agent of agentNames) {
    const agentConfig = config.agents[agent];
    if (!agentConfig || agentConfig.mode !== "filesystem") continue;

    const destRoot = expandPath(agentConfig.dir, runtime.env);
    const linked: string[] = [];
    const skipped: string[] = [];
    const refused: string[] = [];

    for (const skill of skillsForAgent(skills, scopeSet)) {
      if (!isSafeSkillId(skill.id)) {
        refused.push(skill.id);
        continue;
      }
      const linkPath = join(destRoot, skill.id);
      const outcome = await ensureSymlink(skill.path.replace(/\/SKILL\.md$/, ""), linkPath, dryRun);
      if (outcome === "linked") linked.push(skill.id);
      else if (outcome === "refused") refused.push(skill.id);
      else skipped.push(skill.id);
    }

    results.push({ agent, linked, skipped, refused });
  }

  return results;
}

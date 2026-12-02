import { resolveContext } from "./config.ts";
import { discoverAllSkills, discoverSkills, resolveSkill } from "./discover.ts";
import { findPackSkillPath } from "./pack.ts";
import type { RouterContext } from "./types.ts";

export async function loadSkill(
  cwd: string,
  query: string,
  ctx?: RouterContext,
): Promise<{ content: string; path: string; source: string } | null> {
  const resolved = ctx ?? (await resolveContext());
  const { runtime } = resolved;

  if (!query.startsWith("pack:")) {
    const localOptions = { cwd, ctx: resolved };
    const skills = query.includes(":")
      ? await discoverAllSkills(localOptions)
      : await discoverSkills(localOptions);
    const match = resolveSkill(skills, query);
    if (match?.path) {
      const content = await runtime.readText(match.path);
      if (content !== null) {
        return {
          content,
          path: match.path,
          source: `${match.scope}:${match.id}`,
        };
      }
    }
  }

  const packPath = await findPackSkillPath(query, runtime);
  if (!packPath) return null;
  const packContent = await runtime.readText(packPath);
  if (packContent === null) return null;
  const bareId = query.startsWith("pack:") ? query.slice(5) : query;
  return {
    content: packContent,
    path: packPath,
    source: `pack:${bareId}`,
  };
}

export async function loadSkillPathOnly(
  cwd: string,
  query: string,
  ctx?: RouterContext,
): Promise<string | null> {
  const result = await loadSkill(cwd, query, ctx);
  return result?.path ?? null;
}

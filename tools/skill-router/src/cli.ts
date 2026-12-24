#!/usr/bin/env bun
import { buildCatalog } from "./catalog.ts";
import { resolveContext } from "./config.ts";
import { discoverSkills, toLogicalId } from "./discover.ts";
import { loadSkill, loadSkillPathOnly } from "./load.ts";
import { defaultAgentsPath, installAgentsMd } from "./install-agents.ts";
import { addPack, listPacks, removePack } from "./pack.ts";
import { syncAgents } from "./sync.ts";

const USAGE = `skill-router - unified agent skill discovery and loading

Usage:
  skill-router discover [--json] [--cwd <path>]
  skill-router catalog [--map] [--format compact|agents|all] [--cwd <path>]
  skill-router load <id> [--path] [--cwd <path>]
  skill-router pack [list | add <pack>... | remove <pack>...] [--dry-run] [--cwd <path>]
  skill-router sync [--agent <name>] [--scope repo,workspace] [--dry-run] [--cwd <path>]
  skill-router install-agents [--map] [--dry-run] [--target <AGENTS.md>] [--cwd <path>]

Identity formats:
  user:diagnose          local scope skill
  repo:jj                repository skill (highest precedence)
  pack:apple-design      unattached pack skill

Precedence: repo > workspace > user
`;

function parseArgs(argv: string[]) {
  const args = [...argv];
  const flags: Record<string, string | boolean> = {};
  const positionals: string[] = [];

  while (args.length > 0) {
    const arg = args.shift()!;
    if (arg === "--json") flags.json = true;
    else if (arg === "--map") flags.map = true;
    else if (arg === "--dry-run") flags.dryRun = true;
    else if (arg === "--path") flags.path = true;
    else if (arg === "--cwd") flags.cwd = args.shift() ?? process.cwd();
    else if (arg === "--format") flags.format = args.shift() ?? "all";
    else if (arg === "--agent") flags.agent = args.shift() ?? "all";
    else if (arg === "--scope") flags.scope = args.shift() ?? "repo,workspace";
    else if (arg === "--target") flags.target = args.shift() ?? "";
    else if (arg.startsWith("-")) throw new Error(`Unknown flag: ${arg}`);
    else positionals.push(arg);
  }

  return {
    cmd: positionals[0] ?? "help",
    rest: positionals.slice(1),
    flags,
  };
}

async function main() {
  const { cmd, rest, flags } = parseArgs(process.argv.slice(2));
  const cwd = (flags.cwd as string | undefined) ?? process.cwd();
  const ctx = await resolveContext();

  switch (cmd) {
    case "discover": {
      const skills = await discoverSkills({ cwd, ctx });
      if (flags.json) {
        console.log(JSON.stringify(skills.map((s) => ({ ...s, logical: toLogicalId(s) })), null, 2));
      } else {
        for (const skill of skills) {
          const logical = toLogicalId(skill);
          const lines = skill.lines ? ` (${skill.lines} lines)` : "";
          console.log(`${logical.padEnd(36)} [${skill.scope}]${lines}`);
          if (skill.description) console.log(`  ${skill.description.slice(0, 120)}`);
        }
        console.log(`\n${skills.length} skills`);
      }
      break;
    }

    case "catalog": {
      const { text, skills } = await buildCatalog(cwd, {
        map: !!flags.map,
        format: (flags.format as "compact" | "agents" | "all" | undefined) ?? "all",
        ctx,
      });
      console.log(text);
      if (!flags.json) {
        console.error(`\n# ${skills.length} routable skills`);
      }
      break;
    }

    case "load": {
      const query = rest[0];
      if (!query) throw new Error("load requires a skill id");

      if (flags.path) {
        const path = await loadSkillPathOnly(cwd, query, ctx);
        if (!path) {
          console.error(`skill not found: ${query}`);
          process.exit(1);
        }
        console.log(path);
        break;
      }

      const loaded = await loadSkill(cwd, query, ctx);
      if (!loaded) {
        console.error(`skill not found: ${query}`);
        process.exit(1);
      }
      console.log(loaded.content);
      break;
    }

    case "pack": {
      const sub = rest[0] ?? "list";
      const names = rest.slice(1);
      if (sub === "list") {
        const packs = await listPacks(cwd, ctx);
        if (flags.json) {
          console.log(JSON.stringify(packs, null, 2));
        } else {
          for (const pack of packs) {
            const state = pack.active ? "active" : "available";
            console.log(`${pack.name.padEnd(16)} [${state}] ${pack.skills.join(", ")}`);
          }
        }
        break;
      }
      if (sub === "add") {
        if (names.length === 0) throw new Error("pack add requires at least one pack name");
        for (const name of names) {
          const res = await addPack(cwd, name, { dryRun: !!flags.dryRun, ctx });
          console.log(
            `${res.pack}: linked=${res.linked.length} preserved=${res.preserved.length}${res.pluginToggled ? ` plugin=${res.pluginToggled}` : ""}`,
          );
        }
        break;
      }
      if (sub === "remove" || sub === "rm") {
        if (names.length === 0) throw new Error("pack remove requires at least one pack name");
        for (const name of names) {
          const res = await removePack(cwd, name, { dryRun: !!flags.dryRun, ctx });
          console.log(
            `${res.pack}: removed=${res.removed.length}${res.pluginToggled ? ` plugin-off=${res.pluginToggled}` : ""}`,
          );
        }
        break;
      }
      throw new Error(`unknown pack subcommand: ${sub}`);
    }

    case "sync": {
      const agentFlag = flags.agent as string | undefined;
      const scopeFlag = flags.scope as string | undefined;
      const agents = agentFlag?.split(",").filter(Boolean);
      const scopes = scopeFlag?.split(",").filter(Boolean);
      const results = await syncAgents(cwd, {
        agents,
        scopes,
        dryRun: !!flags.dryRun,
        ctx,
      });
      for (const result of results) {
        console.log(
          `${result.agent}: linked=${result.linked.length} skipped=${result.skipped.length} refused=${result.refused.length}`,
        );
        if (result.linked.length) console.log(`  linked: ${result.linked.join(", ")}`);
        if (result.refused.length) console.log(`  refused: ${result.refused.join(", ")}`);
      }
      break;
    }

    case "install-agents": {
      const target = (flags.target as string) || defaultAgentsPath(cwd);
      const result = await installAgentsMd(cwd, target, {
        map: !!flags.map,
        dryRun: !!flags.dryRun,
        ctx,
      });
      if (flags.dryRun) {
        console.log(result.text);
      } else {
        console.log(`updated ${result.path}`);
      }
      break;
    }

    case "help":
    default:
      console.log(USAGE);
      if (cmd !== "help") process.exit(1);
  }
}

main().catch((err) => {
  console.error(err instanceof Error ? err.message : err);
  process.exit(1);
});

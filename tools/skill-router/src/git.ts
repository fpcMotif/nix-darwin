import { resolve } from "node:path";
import { bunCommandRunner, type CommandRunner } from "./command-runner.ts";

export async function findGitRoot(start: string, run: CommandRunner = bunCommandRunner): Promise<string | null> {
  const { exitCode, stdout } = await run(["git", "-C", start, "rev-parse", "--show-toplevel"]);
  if (exitCode !== 0) return null;
  return stdout.trim() || null;
}

export async function findGitCommonDir(start: string, run: CommandRunner = bunCommandRunner): Promise<string | null> {
  const { exitCode, stdout } = await run(["git", "-C", start, "rev-parse", "--git-common-dir"]);
  if (exitCode !== 0) return null;
  const raw = stdout.trim();
  if (!raw) return null;
  return resolve(start, raw);
}

/// <reference types="@types/bun" />

import { mkdir, rm } from "node:fs/promises";
import { dirname, resolve } from "node:path";

// Proves each layer of the lint baseline fires in THIS project, through the
// project's own config and `bun lint`. A green `bun lint` alone cannot tell a
// running rule from a plugin that silently failed to load.
//
//   bun lint/prove.ts --styling tailwind|stylex [--config .oxlintrc.json]
//
// Fixtures go under src/__lint_proof__/ and convex/__lint_proof__/ so the
// layers' path globs match, and are deleted afterwards. The Convex layer is
// proved only when convex/ exists.

interface Fixture {
  readonly path: string;
  readonly source: string;
  readonly mustFire: readonly string[];
  readonly mustStaySilent: readonly string[] | "all";
}

const args = Bun.argv.slice(2);
const option = (name: string): string | undefined => {
  const at = args.indexOf(name);
  return at === -1 ? undefined : args[at + 1];
};
const styling = option("--styling");
if (styling !== "tailwind" && styling !== "stylex") {
  console.error("prove: pass --styling tailwind or --styling stylex");
  process.exit(2);
}
const config = option("--config") ?? ".oxlintrc.json";
const root = process.cwd();
const hasConvex = await Bun.file(resolve(root, "convex/schema.ts")).exists() ||
  (await Array.fromAsync(new Bun.Glob("convex/*.ts").scan({ cwd: root }))).length > 0;

const base: Fixture[] = [
  {
    path: "src/__lint_proof__/bad.ts",
    source: `const lookup = new Map<string, number>();\n\nexport function first(key: string): number {\n  console.log(key);\n  return lookup.get(key)!;\n}\n`,
    mustFire: ["eslint(no-console)", "typescript(no-non-null-assertion)"],
    mustStaySilent: [],
  },
  {
    path: "src/__lint_proof__/clean.ts",
    source: `const lookup = new Map<string, number>();\n\nexport function first(key: string): number {\n  return lookup.get(key) ?? 0;\n}\n`,
    mustFire: [],
    mustStaySilent: "all",
  },
  {
    // Tests may use `!`; test-honesty rules still run there.
    path: "src/__lint_proof__/sleep.test.ts",
    source: `import { expect, test } from "bun:test";\n\nconst lookup = new Map<string, number>([["a", 1]]);\n\ntest("settles", async () => {\n  await new Promise((done) => setTimeout(done, 500));\n  expect(lookup.get("a")!).toBe(1);\n});\n`,
    mustFire: ["landmines(no-fixed-sleep)"],
    mustStaySilent: ["typescript(no-non-null-assertion)"],
  },
];

const tailwind: Fixture = {
  path: "src/__lint_proof__/styled.tsx",
  source: `import type { ReactNode } from "react";\n\nexport function Promo(): ReactNode {\n  return <div className="bg-pink-500 p-[13px] rounded-huge" style={{ color: "red" }}>Buy</div>;\n}\n`,
  mustFire: [
    "shadcn(no-raw-colors)",
    "shadcn(no-arbitrary-values)",
    "shadcn(no-unknown-classes)",
    "shadcn(no-inline-styles)",
  ],
  mustStaySilent: [],
};

const stylex: Fixture = {
  path: "src/__lint_proof__/styled.tsx",
  source: `import * as stylex from "@stylexjs/stylex";\nimport type { ReactNode } from "react";\n\nconst styles = stylex.create({\n  box: { margin: "10px 20px", colr: "red" },\n  unused: { padding: 4 },\n});\n\nexport function Promo(): ReactNode {\n  return <div {...stylex.props(styles.box)} style={{ color: "red" }}>Buy</div>;\n}\n`,
  mustFire: [
    "stylex(valid-styles)",
    "stylex(valid-shorthands)",
    "stylex(sort-keys)",
    "stylex(no-unused)",
    "stylex(no-conflicting-props)",
    "design-system(no-inline-style)",
  ],
  mustStaySilent: [],
};

const convex: Fixture = {
  path: "convex/__lint_proof__/bad.ts",
  source: `import { query } from "../_generated/server";\n\nexport const leaky = query({\n  handler: async (ctx) => {\n    const rows = await ctx.db.query("notes").collect();\n    return { count: rows.length, key: process.env.SECRET };\n  },\n});\n`,
  mustFire: [
    "@convex-dev(require-args-validator)",
    "@convex-dev(require-access-control)",
    "@convex-dev(no-collect-in-query)",
    "@convex-dev(no-process-env)",
  ],
  mustStaySilent: [],
};

const fixtures = [...base, styling === "tailwind" ? tailwind : stylex, ...(hasConvex ? [convex] : [])];

function lint(paths: readonly string[]): Map<string, Set<string>> {
  const run = Bun.spawnSync(
    [process.execPath, "lint", "--no-script", "-c", config, "--format", "json", ...paths],
    { cwd: root, stdout: "pipe", stderr: "pipe" },
  );
  const stdout = run.stdout.toString();
  const start = stdout.indexOf("{");
  if (start === -1) {
    console.error(`prove: bun lint produced no JSON report.\n${stdout}\n${run.stderr.toString()}`);
    process.exit(1);
  }
  const report: { diagnostics: { code: string; filename: string }[] } = JSON.parse(stdout.slice(start));
  const codes = new Map<string, Set<string>>();
  for (const { code, filename } of report.diagnostics) {
    const key = filename.replaceAll("\\", "/");
    if (!codes.has(key)) codes.set(key, new Set());
    codes.get(key)?.add(code);
  }
  return codes;
}

function failuresOf(fixture: Fixture, codes: ReadonlySet<string>): string[] {
  const failures = fixture.mustFire
    .filter((code) => !codes.has(code))
    .map((code) => `${fixture.path}: expected ${code} to fire, it did not`);
  const silent = fixture.mustStaySilent === "all" ? [...codes] : fixture.mustStaySilent.filter((code) => codes.has(code));
  for (const code of silent) failures.push(`${fixture.path}: expected ${code} to stay silent, it fired`);
  return failures;
}

const dirs = new Set(fixtures.map((fixture) => resolve(root, dirname(fixture.path))));
let failures: string[] = [];
try {
  for (const fixture of fixtures) {
    await mkdir(resolve(root, dirname(fixture.path)), { recursive: true });
    await Bun.write(resolve(root, fixture.path), fixture.source);
  }
  const codes = lint(fixtures.map((fixture) => fixture.path));
  failures = fixtures.flatMap((fixture) => failuresOf(fixture, codes.get(fixture.path) ?? new Set()));
} finally {
  for (const dir of dirs) await rm(dir, { recursive: true, force: true });
}

if (failures.length > 0) {
  console.error(`prove: ${failures.length} failure(s)`);
  for (const failure of failures) console.error(`  ${failure}`);
  process.exit(1);
}
console.log(`prove: base, ${styling}${hasConvex ? ", convex" : ""} layers fire; the clean file lints clean.`);

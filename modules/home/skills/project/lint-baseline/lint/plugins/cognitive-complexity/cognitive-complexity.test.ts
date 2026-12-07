// @vitest-environment node

import { spawnSync } from "node:child_process";
import { mkdirSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { basename, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { describe, expect, it } from "vitest";
import { z } from "zod";

// The fixtures run through the real linter (`bun lint`, which loads oxlint
// configs and JS plugins), not a parser stand-in: visitor order, parent
// pointers and `:exit` events are exactly what the rule depends on.

const HERE = fileURLToPath(new URL(".", import.meta.url));
const ROOT = resolve(HERE, "../../..");
const FIXTURES = resolve(HERE, "fixtures");
const ORACLE = resolve(ROOT, "tools/oxlint-plugin-cognitive-complexity/tests");
const RULE_CODE = "readability(cognitive-complexity)";
const SCORE_MARKER = /\/\/ cc: (\d+)\s*$/;
const SCORE_MESSAGE = /^Excessive complexity of (\d+) detected \(max: (\d+)\)\./;

const Diagnostic = z.object({
  message: z.string(),
  code: z.string(),
  filename: z.string(),
  labels: z.array(z.object({ span: z.object({ line: z.number() }) })),
});
type Diagnostic = z.infer<typeof Diagnostic>;
const Report = z.object({ diagnostics: z.array(Diagnostic) });

type ScoresByLine = ReadonlyMap<number, number>;

function fixtureFiles(dir: string): string[] {
  return readdirSync(dir)
    .filter((name) => /\.(ts|tsx|js|jsx)$/.test(name))
    .map((name) => resolve(dir, name));
}

function lint(configDir: string, files: readonly string[]): Diagnostic[] {
  // Vitest runs under Node, so process.execPath is node, not bun.
  const run = spawnSync(
    "bun",
    ["lint", "--no-script", "--no-ignore", "-c", resolve(configDir, ".oxlintrc.json"), "--format", "json", ...files],
    { cwd: ROOT, encoding: "utf8" },
  );
  const start = run.stdout.indexOf("{");
  if (start === -1) {
    throw new Error(`bun lint produced no JSON report.\n${run.stdout}\n${run.stderr}`);
  }
  return Report.parse(JSON.parse(run.stdout.slice(start))).diagnostics;
}

function ownDiagnostics(diagnostics: readonly Diagnostic[], file: string): Diagnostic[] {
  return diagnostics.filter(
    (d) => d.code === RULE_CODE && basename(d.filename) === basename(file),
  );
}

function scoreOf(diagnostic: Diagnostic): number {
  const parsed = SCORE_MESSAGE.exec(diagnostic.message);
  if (parsed === null) throw new Error(`unexpected message: ${diagnostic.message}`);
  return Number(parsed[1]);
}

function lineOf(diagnostic: Diagnostic): number {
  const line = diagnostic.labels[0]?.span.line;
  if (line === undefined) throw new Error(`diagnostic without a label: ${diagnostic.message}`);
  return line;
}

function expectedScores(file: string): ScoresByLine {
  const scores = new Map<number, number>();
  readFileSync(file, "utf8")
    .split("\n")
    .forEach((text, index) => {
      const marker = SCORE_MARKER.exec(text);
      if (marker === null) return;
      const score = Number(marker[1]);
      if (score > 0) scores.set(index + 1, score);
    });
  return scores;
}

function reportedScores(diagnostics: readonly Diagnostic[], file: string): ScoresByLine {
  const scores = new Map<number, number>();
  for (const diagnostic of ownDiagnostics(diagnostics, file)) {
    scores.set(lineOf(diagnostic), scoreOf(diagnostic));
  }
  return scores;
}

describe("readability/cognitive-complexity", () => {
  const files = fixtureFiles(FIXTURES);
  // maxAllowedComplexity: 0 makes every scored function report, so each
  // `// cc: N` marker is checked for its exact value and exact line.
  const diagnostics = lint(FIXTURES, files);

  it("reports something at all (the plugin loaded)", () => {
    expect(diagnostics.some((d) => d.code === RULE_CODE)).toBe(true);
  });

  it("raises nothing but its own diagnostic on the fixtures", () => {
    expect(diagnostics.filter((d) => d.code !== RULE_CODE)).toEqual([]);
  });

  for (const file of files) {
    it(`scores every function in ${basename(file)} as marked`, () => {
      expect(Object.fromEntries(reportedScores(diagnostics, file))).toEqual(
        Object.fromEntries(expectedScores(file)),
      );
    });
  }

  it("gates strictly above the default of 15 with Biome's wording", () => {
    const dir = resolve(FIXTURES, "threshold");
    const own = lint(dir, fixtureFiles(dir)).filter((d) => d.code === RULE_CODE);
    expect(own).toHaveLength(1);
    expect(own[0]?.message.startsWith("Excessive complexity of 16 detected (max: 15).")).toBe(true);
    expect(own[0]?.labels[0]?.span.line).toBe(
      [...expectedScores(resolve(dir, "limits.ts")).keys()][0],
    );
  });

  it("marks the tenth nested function as too deep to score, with Biome's wording", () => {
    const capped = ownDiagnostics(diagnostics, "edge-cases.ts").filter((d) => scoreOf(d) === 255);
    expect(capped).toHaveLength(1);
    expect(capped[0]?.message).toBe(
      "Excessive complexity of 255 detected (max: 0). This function is too complex or too deeply nested to calculate an accurate score.",
    );
  });

  it("appends a contribution ledger under explain: true, largest increments first", () => {
    const dir = resolve(FIXTURES, "explain");
    const own = lint(dir, fixtureFiles(dir)).filter((d) => d.code === RULE_CODE);
    expect(own).toHaveLength(1);
    expect(own[0]?.message).toContain(
      "Excessive complexity of 7 detected (max: 0). Contributions: if@8:7 +3, for@7:5 +2, for@6:8 +1, continue label@9:9 +1.",
    );
  });
});

// The vendored oxlint-plugin-cognitive-complexity (tools/oxlint-plugin-…) is
// kept as an ORACLE, not a second gate: its expected `sonar` scores come from
// Biome's committed snapshots and from the real Biome CLI, and this suite runs
// our rule against every one of them. The tables are read out of its test
// files, so its data stays the single source of truth.

type QuirkCase = [name: string, code: string, sonar: [token: string, score: number][], biome: unknown];
type CompatCase = [name: string, code: string, sonar: number, biome: number];
type BiomeFixture = [file: string, max: number, expected: { line: number; score: number }[]];

function literalTable<T>(file: string, marker: string): T[] {
  const source = readFileSync(resolve(ORACLE, file), "utf8");
  const start = source.indexOf(marker);
  const end = source.indexOf("\n];", start);
  if (start === -1 || end === -1) throw new Error(`${file}: table ${marker} not found`);
  const body = source.slice(start + marker.length, end);
  // A pure literal array of strings, numbers and arrays; evaluated as data.
  return new Function(`return [${body}]`)() as T[];
}

function scoresAbove(diagnostics: readonly Diagnostic[], file: string, max: number): number[] {
  return ownDiagnostics(diagnostics, file)
    .map(scoreOf)
    .filter((score) => score > max)
    .sort((a, b) => a - b);
}

describe("oracle: oxlint-plugin-cognitive-complexity sonar expectations", () => {
  const biomeDir = resolve(ORACLE, "fixtures/biome");
  const biomeDiagnostics = lint(FIXTURES, fixtureFiles(biomeDir));
  const invalidFixtures = literalTable<BiomeFixture>("biome-fixtures.test.js", "const invalidFixtures = [");
  const validFixtures = literalTable<[string, number]>("biome-fixtures.test.js", "const validFixtures = [");

  it("read the Biome fixture tables", () => {
    expect(invalidFixtures.length).toBeGreaterThanOrEqual(9);
    expect(validFixtures.length).toBeGreaterThanOrEqual(2);
  });

  for (const [file, max, expected] of invalidFixtures) {
    it(`Biome fixture ${file}: same (line, score) set above max ${max}`, () => {
      const actual = ownDiagnostics(biomeDiagnostics, file)
        .map((d) => ({ line: lineOf(d), score: scoreOf(d) }))
        .filter((d) => d.score > max)
        .sort((a, b) => a.line - b.line);
      expect(actual).toEqual(expected.map(({ line, score }) => ({ line, score })));
    });
  }

  for (const [file, max] of validFixtures) {
    it(`Biome fixture ${file}: nothing above max ${max}`, () => {
      expect(scoresAbove(biomeDiagnostics, file, max)).toEqual([]);
    });
  }

  it("Biome fixture excessiveNesting.js: the tenth nested function is 255 at line 10", () => {
    const capped = ownDiagnostics(biomeDiagnostics, "excessiveNesting.js").filter((d) => scoreOf(d) === 255);
    expect(capped.map(lineOf)).toEqual([10]);
  });

  const quirks = literalTable<QuirkCase>("biome-quirks.test.js", "const cases = [");
  const compat = literalTable<CompatCase>("compat.test.js", "const cases = [");
  const inline: { name: string; code: string; expected: number[] }[] = [
    ...quirks.map(([name, code, sonar]) => ({
      name,
      code,
      expected: sonar.map(([, score]) => score).filter((s) => s > 1).sort((a, b) => a - b),
    })),
    ...compat.map(([name, code, sonar]) => ({ name, code, expected: sonar > 1 ? [sonar] : [] })),
  ];

  it("read the inline quirk and compat tables", () => {
    expect(quirks.length).toBeGreaterThanOrEqual(18);
    expect(compat.length).toBeGreaterThanOrEqual(21);
  });

  // Each inline case becomes a one-file fixture; anchors differ between the
  // two rules (`=>` token vs. name), so the multiset of scores is compared.
  const tmp = resolve(FIXTURES, "oracle-tmp");
  rmSync(tmp, { recursive: true, force: true });
  mkdirSync(tmp);
  inline.forEach(({ code }, index) => writeFileSync(resolve(tmp, `case-${index}.ts`), `${code}\n`));
  let inlineDiagnostics: Diagnostic[];
  try {
    inlineDiagnostics = lint(FIXTURES, fixtureFiles(tmp));
  } finally {
    rmSync(tmp, { recursive: true, force: true });
  }

  inline.forEach(({ name, expected }, index) => {
    it(`sonar: ${name}`, () => {
      expect(scoresAbove(inlineDiagnostics, `case-${index}.ts`, 1)).toEqual(expected);
    });
  });
});

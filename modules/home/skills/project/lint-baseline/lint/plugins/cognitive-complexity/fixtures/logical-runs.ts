// Runs of one logical operator cost 1; each operator change costs 1 more.
// Parentheses are transparent. `??` is a default value, not a path, and is
// free (SonarJS's reading; Biome charges it). Optional chaining is free.

export const singleRun = (a: boolean, b: boolean, c: boolean): boolean => a && b && c; // cc: 1

export const twoRuns = (a: boolean, b: boolean, c: boolean): boolean => (a && b) || c; // cc: 2

export const threeRuns = (a: boolean, b: boolean, c: boolean, d: boolean): boolean => (a && b) || (c && d); // cc: 3

export const parensTransparent = (a: boolean, b: boolean, c: boolean): boolean => a || (b || c); // cc: 1

export const nullishRun = (a: number | null, b: number | null, c: number): number => a ?? b ?? c; // cc: 0

export const nullishThenOr = (a: number | null, b: number, c: number): number => (a ?? b) || c; // cc: 1

export const manyDefaults = (o: { a?: number; b?: number; c?: number }): number[] => [o.a ?? 1, o.b ?? 2, o.c ?? 3]; // cc: 0

// One `&&` chain interrupted by a parenthesised `||`: two runs, not three.
// Flattening the operator sequence left to right (`&&`, `||`, `&&`) over-counts.
export const mixedParenChain = (a: boolean, b: boolean, c: boolean, d: boolean): boolean => a && (b || c) && d; // cc: 2

export const optionalChain = (a: { b?: { c?: number } }): number | undefined => a.b?.c; // cc: 0

export const runsInsideTernary = (a: boolean, b: boolean, c: boolean): boolean => (a && b ? c : a || b); // cc: 3

// Every function-like is scored on its own. A nested function starts one
// level deeper than the structures around it, but its structures never leak
// into the enclosing function's score.

export function outerIsolatedFromInner(items: readonly number[]): number[] { // cc: 1
  if (items.length === 0) return []; // +1
  return items.map((item) => { // cc: 4
    if (item > 1) return item; // +2 (nested function body is depth 1)
    return item > 0 ? 1 : 0; // +2
  });
}

export function callbackInsideBranch(items: readonly number[], flag: boolean): number[] { // cc: 1
  if (flag) { // +1
    return items.map((item) => { // cc: 6
      if (item > 1) return item; // +3 (if body + nested function body)
      return item > 0 ? 1 : 0; // +3
    });
  }
  return [];
}

export const expressionBodyAtTopLevel = (flag: boolean): number => (flag ? 1 : 2); // cc: 1

export function expressionBodyNested(items: readonly boolean[]): number[] { // cc: 0
  return items.map(
    (flag) => (flag ? 1 : 2), // cc: 2
  );
}

export function deeplyNestedCallbacks(items: readonly number[]): void { // cc: 0
  items.forEach((a) => { // cc: 0
    items.forEach((b) => { // cc: 3
      if (a === b) return; // +3 (two nested function bodies)
    });
  });
}

export class Widget {
  private count = 0;

  method(flag: boolean): number { // cc: 2
    if (flag) return this.count || 1; // +1 if, +1 `||`
    return 0;
  }

  get value(): number { // cc: 1
    return this.count > 0 ? this.count : 0; // +1
  }

  handler = (flag: boolean): void => { // cc: 1
    if (flag) this.count += 1; // +1
  };

  static create(flag: boolean): Widget { // cc: 1
    return flag ? new Widget() : new Widget(); // +1
  }
}

export const registry = {
  run(flag: boolean): number { // cc: 1
    if (flag) return 1; // +1
    return 0;
  },
  check: (flag: boolean): number => (flag ? 1 : 0), // cc: 1
};

export const iife = (function () { // cc: 1
  if (registry.run(true)) return 1; // +1
  return 0;
})();

export function recursionIsFree(n: number): number { // cc: 1
  return n <= 1 ? 1 : n * recursionIsFree(n - 1); // +1 (no recursion penalty)
}

export async function asyncAndAwait(load: () => Promise<boolean>): Promise<number> { // cc: 1
  const ok = await load();
  if (ok) return 1; // +1
  return 0;
}

export function* generatorYields(flag: boolean): Generator<number> { // cc: 1
  if (flag) yield 1; // +1
}

export function noBranches(a: number, b: number): number { // cc: 0
  return a + b;
}

// Module-level control flow belongs to no function and is not scored.
if (registry.run(false) > 0) {
  registry.check(true);
}

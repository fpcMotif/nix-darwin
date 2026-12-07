// Constructs that sit near the metric's edges: module-level wrappers, TS-only
// declarations with no body, defaults in parameters, logical assignment.

declare const dev: boolean;

// Module-level control flow is not something a reader of `inner` holds open.
if (dev) {
  function inner(x: boolean): number { // cc: 1
    if (x) return 1; // +1
    return 0;
  }
  inner(true);
}

export function defaultParameter(a = dev ? 1 : 2): number { // cc: 1
  return a;
}

export function logicalAssignmentIsFree(a: number | null): number { // cc: 0
  let b = a;
  b ??= 1;
  b ||= 2;
  return b;
}

export async function forAwait(xs: AsyncIterable<number>): Promise<number> { // cc: 3
  let n = 0;
  for await (const x of xs) { // +1
    if (x > 0) n += 1; // +2
  }
  return n;
}

export function nestedSwitch(a: number, b: number): number { // cc: 3
  switch (a) { // +1
    case 1:
      switch (b) { // +2
        case 1:
          return 11;
        default:
          return 10;
      }
    default:
      return 0;
  }
}

// Ten nested functions is the cap (Biome's). Entering the eleventh marks the
// tenth as 255 "too deep to score"; the eleventh and deeper are not scored.
export const depthCap = // cc: 0
  () => // cc: 0
    () => // cc: 0
      () => // cc: 0
        () => // cc: 0
          () => // cc: 0
            () => // cc: 0
              () => // cc: 0
                () => // cc: 0
                  () => // cc: 0
                    () => // cc: 255
                      () => 0; // cc: 0

// Bodiless declarations are never scored.
export declare function overload(a: string): string;
export declare function overload(a: number): number;

export abstract class Base {
  abstract run(): void;

  method(): number { // cc: 1
    return dev ? 1 : 0; // +1
  }
}

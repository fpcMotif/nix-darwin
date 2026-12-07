// Nesting is paid by structures sitting inside another structure's BODY.
// Conditions and loop headers are not bodies. `else if` and `else` cost 1
// flat and keep their branch at the same depth as the `if` branch.

export function elseIfChain(a: boolean, b: boolean): number { // cc: 3
  if (a) { // +1
    return 1;
  } else if (b) { // +1
    return 2;
  } else { // +1
    return 3;
  }
}

export function bodyInsideElseIf(a: boolean, b: boolean, c: boolean): number { // cc: 6
  let r = 0;
  if (a) { // +1
    if (c) r = 1; // +2
  } else if (b) { // +1
    if (c) r = 2; // +2 (same depth as the `if` branch)
  }
  return r;
}

export function elseBodyNests(a: boolean, b: boolean): number { // cc: 4
  let r = 0;
  if (a) { // +1
    r = 1;
  } else { // +1
    if (b) r = 2; // +2
  }
  return r;
}

export function siblingAfterElse(x: boolean, a: boolean, b: boolean): number { // cc: 6
  let r = 0;
  if (x) { // +1
    if (a) { // +2
      r = 1;
    } else { // +1
      r = 2;
    }
    if (b) r = 3; // +2 (still inside `x`, depth 1)
  }
  return r;
}

export function ternaryInCondition(a: boolean, b: boolean, c: boolean): number { // cc: 2
  if (a ? b : c) { // +1 if, +1 ternary (a condition is not a body)
    return 1;
  }
  return 0;
}

export function ternaryInBody(a: boolean, b: boolean): number { // cc: 3
  if (a) { // +1
    return b ? 1 : 2; // +2
  }
  return 0;
}

export const nestedTernary = (a: boolean, b: boolean): number => (a ? 1 : b ? 2 : 3); // cc: 3

export function loopHeaderIsNotNested(items: readonly number[], flag: boolean): number { // cc: 2
  let total = 0;
  for (let i = 0; i < (flag ? 1 : items.length); i++) { // +1 for, +1 ternary in the header
    total += i;
  }
  return total;
}

export function everyLoopKind(items: readonly number[], flag: boolean): number { // cc: 12
  let total = 0;
  for (const item of items) { // +1
    if (flag) total += item; // +2
  }
  for (const key in items) { // +1
    if (flag) total += Number(key); // +2
  }
  while (total > 100) { // +1
    if (flag) total -= 1; // +2
  }
  do { // +1
    if (flag) total += 1; // +2
  } while (total < 0);
  return total;
}

export function catchButNotFinally(run: () => void, log: (e: unknown) => void): void { // cc: 3
  try {
    run();
  } catch (error) { // +1
    if (error) log(error); // +2
  } finally {
    log("done");
  }
}

export function switchCaseBodiesNest(kind: number, flag: boolean): number { // cc: 3
  switch (kind) { // +1
    case 1:
      if (flag) return 1; // +2
      return 2;
    default:
      return 0;
  }
}

export function labeledBreak(rows: readonly (readonly number[])[]): number { // cc: 7
  let seen = 0;
  rows: for (const row of rows) { // +1
    for (const cell of row) { // +2
      if (cell === 0) break rows; // +3 if, +1 labelled jump
      seen += 1;
    }
  }
  return seen;
}

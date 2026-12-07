// Worked examples from SonarSource's white paper "Cognitive Complexity: A new
// way of measuring understandability" (Appendix B/C) and the Biome rule docs.
// `// cc: N` marks the line the diagnostic lands on and the expected score.
// `// +N` comments show how each line contributes.

export function sumOfPrimes(max: number): number { // cc: 7
  let total = 0;
  OUT: for (let i = 1; i <= max; ++i) { // +1
    for (let j = 2; j < i; ++j) { // +2 (nesting 1)
      if (i % j === 0) { // +3 (nesting 2)
        continue OUT; // +1 (labelled jump)
      }
    }
    total += i;
  }
  return total;
}

export function getWords(count: number): string { // cc: 1
  switch (count) { // +1
    case 1:
      return "one";
    case 2:
      return "a couple";
    default:
      return "lots";
  }
}

export function tooComplex(): void { // cc: 21
  for (let x = 0; x < 10; x++) { // +1
    for (let y = 0; y < 10; y++) { // +2
      for (let z = 0; z < 10; z++) { // +3
        if (x % 2 === 0) { // +4
          if (y % 2 === 0) { // +5
            console.log(x > y ? `${x} > ${y}` : `${y} > ${x}`); // +6
          }
        }
      }
    }
  }
}

export function mixedOperators(a: boolean, b: boolean, c: boolean, d: boolean, e: boolean): boolean { // cc: 3
  if ((a && b && c) || d || e) { // +1 if, +1 `&&` run, +1 `||` run
    return true;
  }
  return false;
}

export function negatedRun(a: boolean, b: boolean, c: boolean): boolean { // cc: 3
  if (a && !(b && c)) { // +1 if, +1 outer `&&`, +1 `&&` under the `!`
    return true;
  }
  return false;
}

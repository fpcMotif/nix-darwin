// With `explain: true` the message carries a contribution ledger, largest
// increments first, so the reader knows which branch to extract.

export function sumOfPrimes(max: number): number { // cc: 7
  let total = 0;
  OUT: for (let i = 1; i <= max; ++i) {
    for (let j = 2; j < i; ++j) {
      if (i % j === 0) {
        continue OUT;
      }
    }
    total += i;
  }
  return total;
}

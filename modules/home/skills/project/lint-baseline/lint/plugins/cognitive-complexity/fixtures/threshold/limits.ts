// The gate is strictly greater-than the default of 15.

export function exactlyFifteen(f: readonly boolean[]): number { // silent
  let n = 0;
  if (f[0]) n += 1;
  if (f[1]) n += 1;
  if (f[2]) n += 1;
  if (f[3]) n += 1;
  if (f[4]) n += 1;
  if (f[5]) n += 1;
  if (f[6]) n += 1;
  if (f[7]) n += 1;
  if (f[8]) n += 1;
  if (f[9]) n += 1;
  if (f[10]) n += 1;
  if (f[11]) n += 1;
  if (f[12]) n += 1;
  if (f[13]) n += 1;
  if (f[14]) n += 1;
  return n;
}

export function sixteen(f: readonly boolean[]): number { // cc: 16
  let n = 0;
  if (f[0]) n += 1;
  if (f[1]) n += 1;
  if (f[2]) n += 1;
  if (f[3]) n += 1;
  if (f[4]) n += 1;
  if (f[5]) n += 1;
  if (f[6]) n += 1;
  if (f[7]) n += 1;
  if (f[8]) n += 1;
  if (f[9]) n += 1;
  if (f[10]) n += 1;
  if (f[11]) n += 1;
  if (f[12]) n += 1;
  if (f[13]) n += 1;
  if (f[14]) n += 1;
  if (f[15]) n += 1;
  return n;
}

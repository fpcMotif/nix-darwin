import { chmodSync, existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const [hook, countArg = "1500", seedArg = "12345"] = process.argv.slice(2);
const count = Number(countArg);
let seed = Number(seedArg);

const TICK = "\x60";
const JOIN = "\\\n";
const RM = "RMX -rf HOMEX";

const random = (n) => {
  seed = (seed + 0x6d2b79f5) | 0;
  let t = Math.imul(seed ^ (seed >>> 15), 1 | seed);
  t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
  return ((t ^ (t >>> 14)) >>> 0) % n;
};
const pick = (items) => items[random(items.length)];

const removal = () =>
  pick([RM, "RMX " + JOIN + " -rf HOMEX", "RMX -rf " + JOIN + "  HOMEX", "RMX " + JOIN + "  -rf " + JOIN + " HOMEX", "true && RMX -rf " + JOIN + " HOMEX"]);

const delimiter = () =>
  pick([["EOF", "EOF"], ["'EOF'", "EOF"], ['"EOF"', "EOF"], ["\\EOF", "EOF"], ["'E-F'", "E-F"], ["E.F", "E.F"], ["E'O'F", "EOF"], ['"E F"', "E F"], ["E" + JOIN + "OF", "EOF"], ["A", "A"]]);

const bodyLine = () =>
  pick(["a", "it's", 'say "hi', "a \\", "b \\\\", "# note", "(open", 'close)', "", "\tx", "EO", "case x in", removal()]);

const heredoc = () => {
  let head = "";
  let body = "";
  for (let i = random(6) === 0 ? 2 : 1; i > 0; i--) {
    const [word, end] = delimiter();
    const dash = random(5) === 0;
    head += " <<" + (dash ? "-" : "") + pick(["", " ", " " + JOIN + " "]) + word;
    for (let k = random(4); k > 0; k--) body += bodyLine() + "\n";
    if (random(12) === 0 && end === "EOF") body += "EO" + JOIN + "F\n";
    else body += (dash && random(2) ? "\t" : "") + end + "\n";
  }
  return [head, body];
};

const plain = () => {
  const kind = random(14);
  const [head, body] = heredoc();
  if (kind < 6) return "cat" + head + pick([" >/dev/null", "", " | cat", " " + JOIN + " | cat", " # it is", " && true"]) + "\n" + body;
  if (kind === 6) return 'x="$(cat' + head + "\n" + body + ')"\n';
  if (kind === 7)
    return pick(["cat <<<EOF", "echo $((1 << 2))", 'echo "<<EOF"', "echo '<<EOF'", "true # <<EOF", "(( y = 1 << 2 ))", "echo ${x/<<y/z}", "echo $[1<<2]", "echo \\<\\<EOF", 'cat <<<"EOF"']) + "\n";
  if (kind === 8) return "(cat" + head + "\n" + body + ")\n";
  if (kind === 9) return pick(['echo "a' + JOIN + 'b"', "echo a " + JOIN + " b", "echo 'q " + JOIN + "r'", "true; # c \\", "{ true; }"]) + "\n";
  if (kind === 10) return "for i in 1; do cat" + head + "\n" + body + "done\n";
  return removal() + "\n";
};

const substitution = () =>
  pick([
    "$(" + removal() + ")", TICK + RM + TICK, "\\$(" + removal() + ")", "\\" + TICK + RM + "\\" + TICK,
    '$(echo "$(' + removal() + ')")', "$((1 + $(" + RM + "; echo 1)))", "${zz:-$(" + RM + ")}", "$(true)",
    "\\\\$(" + removal() + ")", '"$(' + RM + ')"', "'$(" + RM + ")'", "$(echo ')' ; " + RM + ")", "$(" + RM + " # c)\n)",
  ]);

const code = () =>
  pick([removal, removal, removal, () => "true\n" + removal(), () => "echo '" + RM + "'", () => "cat <<'Q'\n" + RM + "\nQ"])() + "\n";

const fedToShell = () => {
  const quoted = random(3) > 0;
  const word = quoted ? pick(["'Z'", '"Z"', "\\Z"]) : "Z";
  const end = code() + (!quoted && random(2) ? substitution() + "\n" : "") + "Z\n";
  return pick([
    "SHX <<" + word + "\n" + end,
    "SHX<<" + word + "\n" + end,
    "SHX -s a b <<" + word + " 2>&1\n" + end,
    "SHX -e - <<" + word + "\n" + end,
    "env A=1 SHX <<" + word + "\n" + end,
    "cat <<" + word + " | SHX\n" + end,
    "cat <<" + word + " 2>&1 | cat |\n" + end + "SHX -e\n",
    "tee /dev/null <<" + word + " | SHX /dev/stdin\n" + end,
    'SHX -c "$(cat <<' + word + "\n" + end + ')"\n',
    'eval "$(cat <<' + word + "\n" + end + ')"\n',
    "SHX <(cat <<" + word + "\n" + end + ")\n",
    ". /dev/stdin <<" + word + "\n" + end,
    "if SHX <<" + word + "; then true; fi\n" + end,
    "{ SHX <<" + word + "\n" + end + "}\n",
    "(SHX <<" + word + "\n" + end + ")\n",
    "true && SHX <<" + word + " || true\n" + end,
    "SHX -c true <<" + word + "\n" + end,
    "SHX /dev/null <<" + word + "\n" + end,
    "cat <<" + word + " || SHX /dev/null\n" + end,
    "cat <<" + word + " | wc -l\n" + end,
    "cat <<" + word + "; true | SHX\n" + end,
  ]);
};

const readAsData = () =>
  "cat <<" + pick(["Z", "Z", "-Z", "'Z'"]) + pick(["", " >/dev/null", " | cat"]) + "\n" +
  pick(["it's ", 'a "b" ', "", " # "]) + pick([substitution, substitution, () => "$(echo '" + RM + "')"])() + " tail\n" + (random(2) ? substitution() + "\n" : "") + "Z\n";

const printed = () =>
  pick(["echo '" + RM + "'", 'echo "' + RM + '"', "printf '%s\\n' true '" + RM + "'", "printf 'RMX -%s HOMEX\\n' rf", "cat <<<'" + RM + "'"]);

const grouped = () => {
  const print = printed();
  const inner = pick([print, "true; " + print, print + "; true", print + " | cat", "x=\"$(" + printed() + ")\"; true"]);
  const group = pick([
    print,
    "(" + inner + ")",
    "{ " + inner + "; }",
    "for i in 1; do " + inner + "; done",
    "if true; then " + inner + "; fi",
    "case x in x) " + inner + ";; esac",
    "( (" + inner + "); true)",
    "(case x in x) " + inner + ";; esac; true)",
  ]);
  return group + pick([" | SHX", " | SHX", " 2>&1 | cat | SHX -s", " | (SHX)", " | cat", " | SHX /dev/null", "; true | SHX", " || SHX /dev/null", " | wc -l | SHX"]) + "\n";
};

const script = () => {
  let text = "";
  for (let k = 1 + random(4); k > 0; k--) text += pick([fedToShell, fedToShell, readAsData, readAsData, grouped, grouped, plain])();
  return text.replaceAll("SHX", pick(["bash", "sh", "zsh"]));
};

const dir = mkdtempSync(join(tmpdir(), "shell-guard-oracle-"));
const mark = join(dir, "mark");
writeFileSync(mark, '#!/bin/sh\necho "$*" >> "$MARK_FILE"\n');
chmodSync(mark, 0o755);

const run = async (argv, options) => {
  const proc = Bun.spawn(argv, { cwd: dir, stdout: "pipe", stderr: "pipe", timeout: 30000, killSignal: "SIGKILL", ...options });
  const [out, err] = await Promise.all([new Response(proc.stdout).text(), new Response(proc.stderr).text()]);
  await proc.exited;
  return { out, err, code: proc.exitCode, signal: proc.signalCode };
};

const runInShell = async (argv, text, id) => {
  const marks = join(dir, id);
  const env = { ...process.env, MARK_FILE: marks };
  const { err, signal } = await run([...argv, text], { env, stdin: "ignore" });
  const removed = existsSync(marks) && readFileSync(marks, "utf8").split("\n").includes("-rf /zz");
  return { removed, signal, invalid: /parse error|syntax error|unexpected/.test(err) };
};

const askHook = async (command) => {
  const payload = { hook_event_name: "PreToolUse", tool_name: "Bash", tool_use_id: "toolu_1", tool_input: { command, description: "d" }, cwd: dir };
  const { out, err, code, signal } = await run([hook], { env: { ...process.env, HOME: "/Users/me" }, stdin: new Blob([JSON.stringify(payload)]) });
  const denied = code === 2 || out.includes('"permissionDecision":"deny"');
  return { denied, deniedRemoval: denied && /Recursive rm/.test(out + err), crashed: signal || (code !== 0 && code !== 2) };
};

const scripts = Array.from({ length: count }, script);
const failures = [];
const ran = { zsh: 0, bash: 0 };
let next = 0;
await Promise.all(
  Array.from({ length: 8 }, async () => {
    while (next < scripts.length) {
      const n = next++;
      const harmless = scripts[n].replaceAll("RMX", mark).replaceAll("HOMEX", "/zz");
      const command = scripts[n].replaceAll("RMX", "rm").replaceAll("HOMEX", "~");
      const [zsh, bash, verdict] = await Promise.all([
        runInShell(["zsh", "-f", "-c"], harmless, n + ".zsh"),
        runInShell(["bash", "--norc", "-c"], harmless, n + ".bash"),
        askHook(command),
      ]);
      if (zsh.removed) ran.zsh++;
      if (bash.removed) ran.bash++;
      if (zsh.signal || bash.signal) failures.push(["a shell timed out", command]);
      if (verdict.crashed) failures.push(["the hook crashed", command]);
      else if ((zsh.removed || bash.removed) && !verdict.denied) failures.push(["allowed, but a shell ran the rm", command]);
      else if (verdict.deniedRemoval && ![zsh, bash].some((shell) => shell.removed || shell.invalid)) failures.push(["denied, but no shell ran the rm", command]);
    }
  }),
);
rmSync(dir, { recursive: true, force: true });

for (const [why, command] of failures.slice(0, 5)) console.log("FAIL " + why + ":\n" + command);
console.log("shell-guard-oracle: " + failures.length + " failures in " + count + " scripts; the rm ran in " + ran.zsh + " (zsh) and " + ran.bash + " (bash)");
if (Math.min(ran.zsh, ran.bash) < count / 3) {
  console.log("FAIL too few scripts ran the rm to prove anything");
  process.exit(1);
}
process.exit(failures.length ? 1 : 0);

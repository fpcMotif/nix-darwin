import { spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import {
  copyFileSync,
  lstatSync,
  mkdirSync,
  readFileSync,
  readdirSync,
  rmdirSync,
  statSync,
  unlinkSync,
  writeFileSync,
  writeSync,
} from "node:fs";
import { isatty } from "node:tty";
import { basename, dirname, resolve } from "node:path";

type Comment = { text: string; start: number; end: number; line: number; file: string; raw: unknown };

type Entry = { op: string; path: string; base: string; added: string; removed: string; move: string };

class Blocked extends Error {
  constructor(readonly code: number) {
    super(`exit ${code}`);
  }
}

const env = process.env;
const grants = `${env.XDG_STATE_HOME || `${env.HOME ?? ""}/.local/state`}/doc-lock`;
const baselines = `${grants}/baseline`;
const wordClass = "\\p{L}\\p{M}\\p{Nd}\\p{Pc}";
const notWordBefore = `(?<![${wordClass}])`;
const notWordAfter = `(?![${wordClass}])`;
const docsWords = new RegExp(
  `${notWordBefore}(adrs?|glossary(\\.md)?|context\\.md|docs?|documentation|document(ed)?|readme|comments?|changelog|agents\\.md|claude\\.md|skill\\.md|setup-matt-pocock-skills|domain-modeling|writing-for-agents)${notWordAfter}`,
  "iu",
);
const contextWord = new RegExp(`${notWordBefore}CONTEXT${notWordAfter}`, "u");
const commandTag = /<\/?command-(name|args|message)>/gu;
const wrappedBlock = new RegExp(`<([A-Za-z][${wordClass}-]*)[^>]*>[\\s\\S]*?<\\/\\1>`, "gu");
const directives = [
  /^\/\/go:[a-z]+( |$)|^\/\/ \+build |^\/\/\/\s*<(reference|amd-module|amd-dependency)\s/mu,
  /^(\/\/|\/\*\*?)\s*@(vitest-environment|jest-environment|jsx|jsxImportSource|jsxFrag|jsxRuntime)\s+\S+\s*(\*\/)?$/mu,
  new RegExp(
    `^#\\s*-\\*-\\s*coding[:=]\\s*[-${wordClass}.]+\\s*-\\*-$|^#\\s*(en)?coding[:=]\\s*[-${wordClass}.]+$`,
    "mu",
  ),
  /^# frozen_string_literal: (true|false)$|^\/\/ swift-tools-version:\s*[0-9.]+$/mu,
  /^# shellcheck\b/mu,
];
const scriptBlockStart = /^# \/\/\/ [a-z][a-z0-9-]*$/mu;
const patchHeader = /^\*\*\* (Add|Update|Delete) File: /u;
const hashlineHeader = /^\[(.+)#[0-9A-Fa-f]{4}\]\s*$/u;
const unlockHint =
  'If the user wants it, ask them to request docs work (for example "update the ADR" or "fix the comments"); that opens the lock for the session.';
const keepHint = `Keep existing comments as written and carry intent in names, types, and tests. Deleting a comment together with its code is fine. Put what a Markdown doc should say in your reply. ${unlockHint}`;
const bigBuffer = 512 * 1024 * 1024;
const scans = new Map<string, Comment[]>();
let pwd = env.PWD && isDir(env.PWD) ? env.PWD : process.cwd();

function say(fd: number, text: string): void {
  writeSync(fd, text);
}

function field(value: unknown, key: string): unknown {
  if (typeof value !== "object" || value === null || Array.isArray(value)) return undefined;
  return (value as Record<string, unknown>)[key];
}

function present(value: unknown): boolean {
  return value !== undefined && value !== null && value !== false;
}

function alt(...values: unknown[]): unknown {
  return values.find(present);
}

function text(value: unknown): string {
  if (typeof value === "string") return value;
  if (typeof value === "number" || typeof value === "boolean") return String(value);
  return "";
}

function num(value: unknown): number {
  return typeof value === "number" ? value : 0;
}

function trimSuffix(value: string, suffix: string): string {
  return value.endsWith(suffix) ? value.slice(0, value.length - suffix.length) : value;
}

function isFile(path: string): boolean {
  try {
    return statSync(path).isFile();
  } catch {
    return false;
  }
}

function isDir(path: string): boolean {
  try {
    return statSync(path).isDirectory();
  } catch {
    return false;
  }
}

function readText(path: string): string {
  return readFileSync(path, "utf8");
}

function onDisk(path: string): string {
  return isFile(path) ? readText(path) : "";
}

function isMarkdown(path: string): boolean {
  return path.endsWith(".md") || path.endsWith(".mdx") || path.endsWith(".markdown");
}

function absolute(path: string): string {
  return path.startsWith("/") ? path : `${pwd}/${path}`;
}

function enter(dir: string): void {
  const target = resolve(pwd, dir);
  process.chdir(target);
  pwd = target;
}

function language(path: string): string | null {
  const dot = path.lastIndexOf(".");
  const ext = dot < 0 ? path : path.slice(dot + 1);
  switch (ext) {
    case "ts":
    case "mts":
    case "cts":
      return "typescript";
    case "tsx":
      return "tsx";
    case "js":
    case "jsx":
    case "mjs":
    case "cjs":
      return "javascript";
    case "py":
    case "pyi":
      return "python";
    case "rs":
      return "rust";
    case "go":
      return "go";
    case "nix":
      return "nix";
    case "sh":
    case "bash":
    case "zsh":
      return "bash";
    case "swift":
      return "swift";
    case "kt":
    case "kts":
      return "kotlin";
    case "java":
      return "java";
    case "c":
    case "h":
      return "c";
    case "cc":
    case "cpp":
    case "cxx":
    case "hh":
    case "hpp":
      return "cpp";
    case "cs":
      return "csharp";
    case "rb":
      return "ruby";
    case "lua":
      return "lua";
    case "ex":
    case "exs":
      return "elixir";
    case "hs":
      return "haskell";
    case "php":
      return "php";
    case "scala":
      return "scala";
    case "yml":
    case "yaml":
      return "yaml";
    case "css":
      return "css";
    case "html":
    case "htm":
      return "html";
    case "tf":
    case "hcl":
      return "hcl";
    case "zig":
      return env.DOC_LOCK_SGCONFIG ? "zig" : null;
    default:
      return null;
  }
}

function commentKinds(lang: string): string[] {
  switch (lang) {
    case "rust":
    case "java":
      return ["line_comment", "block_comment"];
    case "kotlin":
      return ["line_comment", "multiline_comment"];
    case "swift":
      return ["comment", "multiline_comment"];
    case "scala":
      return ["comment", "block_comment"];
    default:
      return ["comment"];
  }
}

function toComment(raw: unknown): Comment {
  const range = field(raw, "range");
  const offsets = field(range, "byteOffset");
  return {
    text: text(field(raw, "text")),
    start: num(field(offsets, "start")),
    end: num(field(offsets, "end")),
    line: num(field(field(range, "start"), "line")),
    file: text(field(raw, "file")),
    raw,
  };
}

function astGrep(lang: string, input: string, files: string[]): Comment[] {
  const config = lang === "zig" ? ["-c", env.DOC_LOCK_SGCONFIG ?? "", "--custom-languages", "allow"] : [];
  const kinds = commentKinds(lang)
    .map((kind) => `{kind: ${kind}},`)
    .join("");
  const rule = `id: comment\nlanguage: ${lang}\nrule: { any: [${kinds}] }`;
  const args = ["scan", ...config, ...(files.length > 0 ? files : ["--stdin"]), "--json=compact", "--inline-rules", rule];
  const result = spawnSync("ast-grep", args, { input, encoding: "utf8", maxBuffer: bigBuffer });
  if (result.error) throw result.error;
  const out = result.stdout.trim();
  if (out === "") throw new Error(`ast-grep exited with status ${result.status}: ${result.stderr.trim()}`);
  const parsed: unknown = JSON.parse(out);
  if (!Array.isArray(parsed)) throw new Error("ast-grep returned no match list");
  return parsed.map(toComment);
}

function scan(lang: string, source: string): Comment[] {
  if (source === "") return [];
  const key = `${lang}\u0000${source}`;
  const cached = scans.get(key);
  if (cached) return cached;
  const found = astGrep(lang, source, []);
  scans.set(key, found);
  return found;
}

function isDirective(line: string): boolean {
  return directives.some((pattern) => pattern.test(line));
}

function codeComments(found: Comment[]): Comment[] {
  const ordered = found
    .filter((c) => c.start > 0 || !c.text.startsWith("#!"))
    .map((c, index) => ({ c, index }))
    .sort((a, b) => a.c.start - b.c.start || a.index - b.index)
    .map((pair) => pair.c);
  const kept: Comment[] = [];
  let inBlock = false;
  for (const c of ordered) {
    const line = trimSuffix(trimSuffix(c.text, "\n"), " ");
    if (inBlock) {
      if (line === "# ///") inBlock = false;
    } else if (scriptBlockStart.test(line)) {
      inBlock = true;
    } else if (!isDirective(line)) {
      kept.push(c);
    }
  }
  return kept;
}

function norm(value: string): string {
  return trimSuffix(value.replace(/\s+/gu, " ").replace(/^ /u, ""), " ");
}

function comments(lang: string, source: string): string[] {
  return codeComments(scan(lang, source))
    .map((c) => norm(c.text))
    .filter((t) => t !== "");
}

function counts(lines: string[]): Map<string, number> {
  const tally = new Map<string, number>();
  for (const line of lines) tally.set(line, (tally.get(line) ?? 0) + 1);
  return tally;
}

function newComments(proposed: Comment[], kept: string[], base: string[], disk: string[]): Comment[] {
  const tally = counts(kept);
  const onDiskNow = counts(disk);
  for (const [line, n] of counts(base)) {
    const restored = n - (onDiskNow.get(line) ?? 0);
    if (restored > 0) tally.set(line, (tally.get(line) ?? 0) + restored);
  }
  const fresh: Comment[] = [];
  for (const c of proposed) {
    const line = norm(c.text);
    const left = tally.get(line) ?? 0;
    if (left > 0) tally.set(line, left - 1);
    else fresh.push(c);
  }
  return fresh;
}

function report(fresh: Comment[], showLines: boolean): string {
  const lines = fresh
    .slice(0, 20)
    .map((c) => `  ${showLines ? `line ${c.line + 1}: ` : ""}${Array.from(norm(c.text)).slice(0, 160).join("")}`);
  if (fresh.length > 20) lines.push(`  and ${fresh.length - 20} more`);
  return lines.join("\n");
}

function addedComments(
  lang: string,
  kept: string,
  proposed: string,
  showLines: boolean,
  base: string,
  disk: string,
): string {
  const candidates = codeComments(scan(lang, proposed));
  if (candidates.length === 0) return "";
  return report(
    newComments(candidates, comments(lang, kept), comments(lang, base), comments(lang, disk)),
    showLines,
  );
}

function sha256(data: string | Buffer): string {
  return createHash("sha256").update(data).digest("hex");
}

function baseline(session: string, path: string): string {
  if (session === "") return "";
  const dir = `${baselines}/${session}`;
  const snapshot = `${dir}/${sha256(path)}`;
  const sum = `${snapshot}.sha256`;
  if (!isFile(snapshot)) {
    mkdirSync(dir, { recursive: true });
    if (isFile(path)) copyFileSync(path, snapshot);
    else writeFileSync(snapshot, "");
    writeFileSync(sum, `${sha256(readFileSync(snapshot))}\n`);
  }
  if (isFile(sum) && sha256(readFileSync(snapshot)) === readText(sum).replace(/\n+$/u, "")) return readText(snapshot);
  return "";
}

function inWorkTree(path: string): boolean {
  let dir = dirname(path);
  while (!isDir(dir)) dir = dirname(dir);
  const result = spawnSync("git", ["-C", dir, "check-ignore", "-q", "--", path], { stdio: "ignore" });
  return result.status === 1;
}

function isOpen(session: string): boolean {
  return session !== "" && isFile(`${grants}/${session}`);
}

function refuseMarkdown(path: string): void {
  say(2, `doc-lock: ${path} is Markdown, which stays unchanged outside docs work.\n`);
}

function refuseComments(path: string, added: string): void {
  say(2, `doc-lock: ${path} gains new or reworded comments:\n${added}\n`);
}

function block(): never {
  say(2, `${keepHint}\n`);
  throw new Blocked(2);
}

function readInput(): unknown {
  const raw = readFileSync(0, "utf8");
  return raw.trim() === "" ? null : JSON.parse(raw);
}

function prune(dir: string, now: number): void {
  for (const name of readdirSync(dir)) {
    const path = `${dir}/${name}`;
    const info = lstatSync(path);
    if (info.isDirectory()) prune(path, now);
    else if (info.isFile() && Math.floor((now - info.mtimeMs) / 86_400_000) > 7) unlinkSync(path);
  }
}

function dropEmpty(dir: string): void {
  for (const name of readdirSync(dir)) {
    const path = `${dir}/${name}`;
    if (!lstatSync(path).isDirectory()) continue;
    dropEmpty(path);
    if (readdirSync(path).length === 0) rmdirSync(path);
  }
}

function grant(): void {
  const input = readInput();
  const typed = text(alt(field(input, "prompt"), ""))
    .replace(commandTag, " ")
    .replace(wrappedBlock, "");
  if (!docsWords.test(typed) && !contextWord.test(typed)) return;
  const session = text(alt(field(input, "session_id")));
  if (session === "") return;
  mkdirSync(grants, { recursive: true });
  prune(grants, Date.now());
  dropEmpty(grants);
  writeFileSync(`${grants}/${session}`, "");
  say(1, "doc-lock: open for this session, so comment and Markdown changes are allowed.\n");
}

function swap(before: string, edit: unknown): string {
  const old = text(alt(field(edit, "old_string"), field(edit, "oldText"), ""));
  const replacement = text(alt(field(edit, "new_string"), field(edit, "newText"), ""));
  if (old === "") return replacement;
  if (field(edit, "replace_all") === true) return before.split(old).join(replacement);
  const at = before.indexOf(old);
  return at < 0 ? before : before.slice(0, at) + replacement + before.slice(at + old.length);
}

function proposedContent(toolInput: unknown, before: string): string {
  const content = field(toolInput, "content");
  if (content !== undefined && content !== null) return text(content);
  const edits = alt(field(toolInput, "edits"));
  const list: unknown[] = Array.isArray(edits) ? edits : [toolInput];
  return list.reduce<string>((current, edit) => swap(current, edit), before);
}

function body(entry: Entry, line: string): void {
  if (line.startsWith("+")) entry.added += `${line.slice(1)}\n`;
  else if (line.startsWith("-")) entry.removed += `${line.slice(1)}\n`;
  else if (line.startsWith("*** Move to: ")) entry.move = line.slice("*** Move to: ".length);
  else if (line.startsWith("MV ")) entry.move = line.slice(3);
  else if (trimSuffix(line, " ") === "REM") entry.op = "Delete";
}

function envelopeFiles(toolInput: unknown): Entry[] {
  const edits = field(toolInput, "edits");
  if (
    Array.isArray(edits) &&
    edits.some((e) => field(e, "diff") !== undefined || field(e, "op") !== undefined || field(e, "rename") !== undefined)
  ) {
    return edits.map((e) => {
      const op = text(alt(field(e, "op"), ""));
      const rename = field(e, "rename");
      const entry: Entry = {
        op: op === "create" ? "Add" : op === "delete" ? "Delete" : "Update",
        path: text(field(toolInput, "path")),
        base: "lines",
        added: "",
        removed: "",
        move: present(rename) ? text(rename) : "",
      };
      for (const line of text(alt(field(e, "diff"), "")).split("\n")) body(entry, line);
      return entry;
    });
  }
  const source = alt(field(toolInput, "command"), field(toolInput, "input"));
  const files: Entry[] = [];
  for (const line of (typeof source === "string" ? source : "").split("\n")) {
    const patch = patchHeader.exec(line);
    const hashline = patch ? null : hashlineHeader.exec(line);
    if (patch) {
      files.push({
        op: patch[1] ?? "Update",
        path: line.replace(/^\*\*\* \w+ File: /u, ""),
        base: "lines",
        added: "",
        removed: "",
        move: "",
      });
    } else if (hashline) {
      files.push({ op: "Update", path: hashline[1] ?? "", base: "file", added: "", removed: "", move: "" });
    } else {
      const current = files[files.length - 1];
      if (current) body(current, line);
    }
  }
  return files;
}

function envelopeEdit(entries: Entry[], session: string): void {
  let found = false;
  for (const entry of entries) {
    const path = absolute(entry.path);
    const target = absolute(entry.move || entry.path);
    if (!inWorkTree(path) && !inWorkTree(target)) continue;
    if (isMarkdown(path) || isMarkdown(target)) {
      refuseMarkdown(target);
      found = true;
      continue;
    }
    if (entry.op === "Delete") continue;
    const lang = language(target);
    if (!lang) continue;
    const snapshot = baseline(session, path);
    const disk = onDisk(path);
    const kept = entry.base === "file" ? disk : `${entry.removed}\n`;
    const added = addedComments(lang, kept, `${entry.added}\n`, false, snapshot, disk);
    if (added !== "") {
      refuseComments(target, added);
      found = true;
    }
  }
  if (found) block();
}

function fileEdit(input: unknown, filePath: string, session: string): void {
  if (filePath === "") return;
  const path = absolute(filePath);
  if (!inWorkTree(path)) return;
  if (isMarkdown(path)) {
    refuseMarkdown(path);
    block();
  }
  const lang = language(path);
  if (!lang) return;
  const old = onDisk(path);
  const base = baseline(session, path);
  const proposed = `${proposedContent(field(input, "tool_input"), old)}\n`;
  const added = addedComments(lang, old, proposed, true, base, old);
  if (added === "") return;
  refuseComments(path, added);
  block();
}

function edit(): void {
  const input = readInput();
  const toolInput = field(input, "tool_input");
  const session = text(alt(field(input, "session_id"), ""));
  const cwd = text(alt(field(input, "cwd"), ""));
  const filePath = text(alt(field(toolInput, "file_path"), field(toolInput, "path"), ""));
  if (isOpen(session)) return;
  if (cwd !== "") enter(cwd);
  const entries = envelopeFiles(toolInput);
  if (entries.length > 0) envelopeEdit(entries, session);
  else fileEdit(input, filePath, session);
}

function agentSession(): string | null {
  if (env.CLAUDECODE === "1") return env.CLAUDE_CODE_SESSION_ID ?? "";
  if (env.CODEX_SESSION_ID) return env.CODEX_SESSION_ID;
  if (env.PI_CODING_AGENT === "true") return env.PI_SESSION_ID ?? "";
  if (env.AGENT === "1") return env.DOC_LOCK_SESSION ?? "";
  return null;
}

function docChange(path: string, deleted: boolean, before: string, after: string): boolean {
  if (isMarkdown(path)) {
    refuseMarkdown(path);
    return false;
  }
  if (deleted) return true;
  const lang = language(path);
  if (!lang) return true;
  const added = addedComments(lang, before, after, true, "", "");
  if (added === "") return true;
  refuseComments(path, added);
  return false;
}

function capture(command: string, args: string[]): { ok: boolean; out: string } {
  const result = spawnSync(command, args, {
    encoding: "utf8",
    maxBuffer: bigBuffer,
    stdio: ["ignore", "pipe", "ignore"],
  });
  return { ok: result.status === 0, out: result.stdout ?? "" };
}

function staged(): void {
  const session = agentSession();
  if (session === null || isOpen(session)) return;
  const fields = capture("git", ["diff", "--cached", "--name-status", "--no-renames", "-z"]).out.split("\u0000");
  let found = false;
  for (let i = 0; i + 1 < fields.length; i += 2) {
    const status = fields[i] ?? "";
    const path = fields[i + 1] ?? "";
    const before = capture("git", ["show", `HEAD:${path}`]).out;
    const after = capture("git", ["show", `:${path}`]).out;
    if (!docChange(path, status === "D", before, after)) found = true;
  }
  if (!found) return;
  say(
    2,
    `Undo these doc changes: \`doc-lock strip FILE...\` deletes the comments each file gained since HEAD. Comments and Markdown change only in docs work. If the user made a change, keep it and ask them to commit it. ${unlockHint}\n`,
  );
  throw new Blocked(1);
}

function jjFile(rev: string, path: string): { ok: boolean; out: string } {
  const escaped = path.replaceAll("\\", "\\\\").replaceAll('"', '\\"');
  return capture("jj", ["--no-pager", "file", "show", "-r", rev, `root-file:"${escaped}"`]);
}

function range(from: string, to: string): void {
  const session = agentSession();
  if (session === null || isOpen(session)) return;
  const root = capture("jj", ["root"]);
  if (!root.ok) throw new Error("jj root failed");
  enter(root.out.replace(/\n$/u, ""));
  const paths = capture("jj", ["--no-pager", "--color=never", "diff", "--from", from, "--to", to, "--name-only"])
    .out.split("\n")
    .filter((p) => p !== "");
  let found = false;
  for (const path of paths) {
    const after = jjFile(to, path);
    if (!docChange(path, !after.ok, jjFile(from, path).out, after.out)) found = true;
  }
  if (!found) return;
  say(
    2,
    `Take these doc changes out of the commits between ${from} and ${to} (jj edit REV, then delete them), and rerun. Comments and Markdown change only in docs work. If the user made a change, keep it and ask them to land it. ${unlockHint}\n`,
  );
  throw new Blocked(1);
}

function isBlank(byte: number | undefined): boolean {
  return byte === 32 || byte === 9;
}

function splice(source: Buffer, cuts: [number, number][]): Buffer {
  let s = source;
  for (const [from, to] of cuts) {
    const n = s.length;
    let a = from;
    while (a > 0 && isBlank(s[a - 1])) a--;
    let e = to;
    while (e < n && (isBlank(s[e]) || s[e] === 13)) e++;
    const aloneBefore = a === 0 || s[a - 1] === 10;
    if (aloneBefore && (e === n || s[e] === 10)) s = Buffer.concat([s.subarray(0, a), s.subarray(Math.min(e + 1, n))]);
    else if (aloneBefore) s = Buffer.concat([s.subarray(0, from), s.subarray(e)]);
    else s = Buffer.concat([s.subarray(0, a), s.subarray(to)]);
  }
  return s;
}

function strip(paths: string[]): void {
  for (const path of paths) {
    const lang = language(path);
    if (!lang) continue;
    const head = capture("git", ["-C", dirname(path), "show", `HEAD:./${basename(path)}`]).out;
    const source = readFileSync(path);
    const cuts = newComments(codeComments(scan(lang, source.toString("utf8"))), comments(lang, head), [], [])
      .sort((a, b) => b.start - a.start)
      .map((c): [number, number] => [c.start, c.end - (c.text.endsWith("\n") ? 1 : 0)]);
    if (cuts.length === 0) continue;
    writeFileSync(path, splice(source, cuts));
    say(1, `doc-lock: stripped ${cuts.length} comment(s) from ${path}\n`);
  }
}

function parseBatch(lang: string, files: string[]): void {
  if (files.length === 0) return;
  const byFile = new Map<string, Comment[]>();
  for (const c of astGrep(lang, "", files)) {
    const list = byFile.get(c.file) ?? [];
    list.push(c);
    byFile.set(c.file, list);
  }
  for (const file of files) {
    const found = codeComments(byFile.get(file) ?? []).map((c) => c.raw);
    say(1, `${JSON.stringify({ path: file, comments: found })}\n`);
  }
}

function parse(paths: string[]): void {
  let previous = "";
  let batch: string[] = [];
  for (const path of paths) {
    if (!isFile(path)) continue;
    const lang = language(path);
    if (!lang) continue;
    if (previous !== "" && lang !== previous) {
      parseBatch(previous, batch);
      batch = [];
    }
    previous = lang;
    batch.push(path);
  }
  parseBatch(previous, batch);
}

function usage(text: string): never {
  say(2, `${text}\n`);
  throw new Blocked(64);
}

function main(args: string[]): void {
  const mode = args[0] ?? "";
  if (env.DOC_LOCK_OFF && mode !== "parse") return;
  if ((mode === "grant" || mode === "edit") && isatty(0)) {
    usage(`doc-lock ${mode} is a hook that reads JSON on standard input. Ask for docs work in chat to open the lock.`);
  }
  switch (mode) {
    case "grant":
      return grant();
    case "edit":
      return edit();
    case "staged":
      return staged();
    case "range":
      if (args.length !== 3) usage("usage: doc-lock range FROM TO");
      return range(args[1] ?? "", args[2] ?? "");
    case "parse":
      return parse(args.slice(1));
    case "strip":
      return strip(args.slice(1));
    default:
      usage("usage: doc-lock grant|edit|staged|range FROM TO|strip|parse FILE...");
  }
}

try {
  main(process.argv.slice(2));
} catch (error) {
  if (error instanceof Blocked) process.exit(error.code);
  say(2, `doc-lock: ${error instanceof Error ? error.message : String(error)}\n`);
  process.exit(1);
}

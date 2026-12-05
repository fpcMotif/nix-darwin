import type { EngineInterface, FsEntry, PluginOptions, Register, ToolCallInput } from 'claude-code'

import {
  DEFAULT_PROVIDER,
  dirOf,
  editArgs,
  failureText,
  formatReport,
  GEMINI_KEYCHAIN_SERVICE,
  isProvider,
  judged,
  KEYCHAIN_SERVICE,
  plural,
  PROVIDERS,
  relativeTo,
  reviewFrom,
  settingsFrom,
  SKIP,
  TARGETS,
  targetArgs,
  targetFrom,
  traitFile,
  TRAITS_DIR,
} from './check'
import type { ChangeKind, Judgment, Provider, Review, Target } from './check'

const CHECK_TOOL = 'mcp__jev-traits__check_traits'

const EDIT_TIMEOUT_MS = 6_000
const CHECK_TIMEOUT_MS = 8_000
const LS_TIMEOUT_MS = 5_000
const MAX_EDIT_CHARS = 48_000

const KEY_HELP = [
  'jev-traits found no TypeSafe API key. Store it once, by hand, in the macOS Keychain (jev-lint reads the same item):',
  '',
  `  security add-generic-password -U -a "$USER" -s ${KEYCHAIN_SERVICE} -w`,
  '',
  'The command prompts for the key, so it stays out of your shell history and this chat. Then run /traits again.',
  'Lookup order: the typesafe_api_key option (kept in secure storage, once the plugin is installed from a marketplace),',
  `then the Keychain item ${KEYCHAIN_SERVICE}, then TYPESAFE_API_KEY as a fallback for machines without the item, such as CI.`,
  'Do not keep the key in a .env file.',
].join('\n')

const GEMINI_KEY_HELP = [
  'jev-traits found no Gemini API key. Store it once, by hand, in the macOS Keychain:',
  '',
  `  security add-generic-password -U -a "$USER" -s ${GEMINI_KEYCHAIN_SERVICE} -w`,
  '',
  'The command prompts for the key, so it stays out of your shell history and this chat. Then run /traits again.',
  'Lookup order: the gemini_api_key option (kept in secure storage, once the plugin is installed from a marketplace),',
  `then the Keychain item ${GEMINI_KEYCHAIN_SERVICE}, then GEMINI_API_KEY as a fallback for machines without the item, such as CI.`,
  'Do not keep the key in a .env file.',
].join('\n')

const KEY_CONFIG: Record<
  Provider,
  {
    readonly option: string
    readonly keychain: string
    readonly env: 'TYPESAFE_API_KEY' | 'GEMINI_API_KEY'
    readonly label: string
    readonly help: string
  }
> = {
  jev: {
    option: 'typesafe_api_key',
    keychain: KEYCHAIN_SERVICE,
    env: 'TYPESAFE_API_KEY',
    label: 'TypeSafe API key',
    help: KEY_HELP,
  },
  gemini: {
    option: 'gemini_api_key',
    keychain: GEMINI_KEYCHAIN_SERVICE,
    env: 'GEMINI_API_KEY',
    label: 'Gemini API key',
    help: GEMINI_KEY_HELP,
  },
}

type Entry = { readonly at: number; readonly line: string }
const history: Entry[] = []
type ApiKey = { readonly key: string; readonly source: string }
const cachedKey: Partial<Record<Provider, ApiKey>> = {}
const lastKeyMissAt: Record<Provider, number> = { jev: -Infinity, gemini: -Infinity }

async function findRoot($: EngineInterface, from: string): Promise<string | undefined> {
  for (let dir = from; ; dir = dirOf(dir)) {
    if (await $.fs.exists(`${dir}/${TRAITS_DIR}`)) return dir
    if (dir === '/') return undefined
  }
}

async function listDir($: EngineInterface, path: string): Promise<FsEntry[]> {
  return $.fs.list(path).catch((): FsEntry[] => [])
}

// The CLI exits 2 without a key even when no trait exists, so an empty store
// must not reach it.
async function hasTraits($: EngineInterface, root: string): Promise<boolean> {
  const base = `${root}/${TRAITS_DIR}`
  const isTrait = (entry: FsEntry) => entry.kind === 'file' && entry.name.endsWith('.md')
  const entries = await listDir($, base)
  if (entries.some(isTrait)) return true
  for (const group of entries)
    if ((group.kind === 'dir' || group.isLink) && !group.name.startsWith('.'))
      if ((await listDir($, `${base}/${group.name}`)).some(isTrait)) return true
  return false
}

async function apiKey($: EngineInterface, options: PluginOptions, provider: Provider): Promise<ApiKey | undefined> {
  const cfg = KEY_CONFIG[provider]
  const rawOption = options[cfg.option]
  const option = typeof rawOption === 'string' ? rawOption.trim() : ''
  if (option) return { key: option, source: `the ${cfg.option} plugin option` }
  const cached = cachedKey[provider]
  if (cached) return cached
  if (Date.now() - lastKeyMissAt[provider] < 30_000) return undefined
  const keychain = await $.process
    .run(['security', 'find-generic-password', '-s', cfg.keychain, '-w'], { timeoutMs: 3000 })
    .catch(() => undefined)
  const fromKeychain = keychain?.exitCode === 0 ? keychain.stdout.trim() : ''
  if (fromKeychain) return (cachedKey[provider] = { key: fromKeychain, source: `the Keychain item ${cfg.keychain}` })
  // The Keychain wins so a key that direnv, mise or bun loads from a plaintext
  // .env cannot override it; the env var only serves machines without the item.
  const fromEnv = (await $.env.get(cfg.env))?.trim()
  if (fromEnv) return (cachedKey[provider] = { key: fromEnv, source: `${cfg.env} (fallback, no Keychain item)` })
  lastKeyMissAt[provider] = Date.now()
  return undefined
}

function forgetKey(provider?: Provider) {
  if (provider === undefined) {
    for (const one of PROVIDERS) {
      delete cachedKey[one]
      lastKeyMissAt[one] = -Infinity
    }
    return
  }
  delete cachedKey[provider]
  lastKeyMissAt[provider] = -Infinity
}

// Home Manager sets TRAITS_BIN to the store path, since a GUI-launched Claude
// Code may not have the Nix profile on PATH.
async function traitsBin($: EngineInterface): Promise<string> {
  return (await $.env.get('TRAITS_BIN'))?.trim() || 'traits'
}

type Run = { readonly ok: true; readonly review: Review } | { readonly ok: false; readonly message: string }

async function runTraits(
  $: EngineInterface,
  root: string,
  args: readonly string[],
  init: { provider: Provider; key?: string; stdin?: string; timeoutMs: number },
): Promise<Run> {
  const startedAt = Date.now()
  const envName = KEY_CONFIG[init.provider].env
  const ran = await $.process
    .run([await traitsBin($), ...args], {
      cwd: root,
      timeoutMs: init.timeoutMs,
      ...(init.key === undefined ? {} : { env: { [envName]: init.key } }),
      ...(init.stdin === undefined ? {} : { stdin: init.stdin }),
    })
    .catch((error: unknown) => errorText(error))
  if (typeof ran === 'string')
    return /time/i.test(ran)
      ? { ok: false, message: `traits did not finish within ${init.timeoutMs / 1000} s` }
      : { ok: false, message: `could not run traits: ${ran}` }
  if (ran.exitCode !== 0 && ran.exitCode !== 1) {
    if (/\b401\b|unauthori[sz]ed|api key/i.test(ran.stderr)) forgetKey(init.provider)
    return { ok: false, message: failureText(ran.stderr) }
  }
  try {
    return { ok: true, review: reviewFrom(root, ran.stdout, Date.now() - startedAt) }
  } catch {
    return { ok: false, message: 'traits printed no JSON report' }
  }
}

const errorText = (error: unknown) => (error instanceof Error ? error.message : String(error))
const shortPath = (path: string) => (path.length > 44 ? `…${path.slice(-43)}` : path)

type EditedChange = { readonly path: string; readonly kind: ChangeKind; readonly code: string }

function editedChange(e: ToolCallInput): EditedChange | undefined {
  if (e.tool === 'Edit') return { path: e.file_path, kind: 'edit', code: e.new_string }
  if (e.tool === 'Write') return { path: e.file_path, kind: 'write', code: e.content }
  if (e.tool === 'NotebookEdit' && e.edit_mode !== 'delete')
    return { path: e.notebook_path, kind: 'edit', code: e.new_source }
  return undefined
}

function flaggedByTrait(result: Review): Judgment[] {
  const worst = new Map<string, Judgment>()
  for (const judgment of result.judgments) {
    if (judgment.verdict !== 'fix' && judgment.verdict !== 'check') continue
    const seen = worst.get(judgment.trait.id)
    if (!seen || seen.probabilities.violation < judgment.probabilities.violation) worst.set(judgment.trait.id, judgment)
  }
  return [...worst.values()].sort((a, b) => b.probabilities.violation - a.probabilities.violation)
}

function editStatus(provider: Provider, rel: string, result: Review): string {
  const flagged = flaggedByTrait(result)
  const fixes = flagged.filter(j => j.verdict === 'fix').length
  const checks = flagged.length - fixes
  const head =
    fixes > 0
      ? `${provider} ⚠ ${fixes} to fix`
      : checks > 0
        ? `${provider} ? ${checks} to double-check`
        : `${provider} ✓`
  const skipped = result.skipped.length > 0 ? ` · ${result.skipped.length} skipped as too large` : ''
  return `${head} · ${shortPath(rel)} · ${plural(judged(result), 'judgment')}${skipped} · ${result.ms} ms`
}

function feedbackFor(rel: string, kind: ChangeKind, result: Review): string | undefined {
  const flagged = flaggedByTrait(result)
  if (flagged.length === 0) return undefined
  const line = (j: Judgment) =>
    `  - ${j.trait.id} (p=${j.probabilities.violation.toFixed(2)}): ${j.trait.title} [${traitFile(j.trait.id)}]`
  const fixes = flagged.filter(j => j.verdict === 'fix')
  const checks = flagged.filter(j => j.verdict === 'check')
  const scope = kind === 'write' ? 'the whole file this write produced' : 'the code this edit added'
  return [
    `jev-traits checked ${scope} at ${rel} against the repository's traits.`,
    ...(fixes.length > 0 ? ['Likely violations, fix these:', ...fixes.map(line)] : []),
    ...(checks.length > 0 ? ['Possible violations, double-check and keep the code if it is fine:', ...checks.map(line)] : []),
    'These are fast model judgments and can be wrong: read the trait file before changing code.',
  ].join('\n')
}

function report($: EngineInterface, line: string) {
  history.push({ at: Date.now(), line })
  history.splice(0, Math.max(0, history.length - 50))
  $.ui.status(line)
}

async function checkEdit(
  $: EngineInterface,
  options: PluginOptions,
  e: ToolCallInput,
  overrideProvider?: Provider,
): Promise<string | undefined> {
  const edited = editedChange(e)
  if (!edited || !edited.code.trim()) return undefined
  const root = await findRoot($, dirOf(edited.path))
  if (!root) return undefined
  const rel = relativeTo(root, edited.path)
  if (SKIP.test(rel)) return undefined
  if (!(await hasTraits($, root))) return undefined
  const settings = settingsFrom(options, overrideProvider)
  if (edited.code.length > MAX_EDIT_CHARS) {
    report($, `${settings.provider}: ${shortPath(rel)} is too large to check per edit; use /traits check`)
    return undefined
  }
  const key = await apiKey($, options, settings.provider)
  if (!key) {
    report($, `${settings.provider}: no ${KEY_CONFIG[settings.provider].label}; run /traits`)
    return undefined
  }
  const ran = await runTraits($, root, editArgs(rel, edited.kind, settings), {
    provider: settings.provider,
    key: key.key,
    stdin: edited.code,
    timeoutMs: EDIT_TIMEOUT_MS,
  })
  if (!ran.ok) {
    report($, `${settings.provider}: ${ran.message}; ${shortPath(rel)} not checked`)
    return undefined
  }
  if (judged(ran.review) === 0) {
    const skipped = ran.review.skipped.length
    report(
      $,
      skipped > 0
        ? `${settings.provider} · ${shortPath(rel)}: ${skipped} skipped as too large; use /traits check`
        : `${settings.provider} · ${shortPath(rel)}: no trait applies`,
    )
    return undefined
  }
  report($, editStatus(settings.provider, rel, ran.review))
  return feedbackFor(rel, edited.kind, ran.review)
}

async function checkTarget(
  $: EngineInterface,
  options: PluginOptions,
  target: Target,
  files: readonly string[],
  traitId?: string,
  path?: string,
  overrideProvider?: Provider,
): Promise<string> {
  const sessionRoot = await $.session.root()
  const start = path
    ? path.startsWith('/') ? path : `${sessionRoot}/${path}`
    : (files.find(file => file.startsWith('/')) ?? sessionRoot)
  const root = await findRoot($, start)
  if (!root) return `No ${TRAITS_DIR} folder at or above ${start}. Add a trait as ${TRAITS_DIR}/<name>.md first.`
  if (!(await hasTraits($, root))) return `No traits in ${root}/${TRAITS_DIR}.`
  const settings = settingsFrom(options, overrideProvider)
  const key = await apiKey($, options, settings.provider)
  if (!key) return KEY_CONFIG[settings.provider].help
  const ran = await runTraits($, root, targetArgs(root, target, files, settings, traitId), {
    provider: settings.provider,
    key: key.key,
    timeoutMs: CHECK_TIMEOUT_MS,
  })
  if (!ran.ok) return `jev-traits ${target}: not checked, ${ran.message}.`
  if (judged(ran.review) === 0 && ran.review.skipped.length === 0)
    return `jev-traits ${target}: nothing to check (${ran.review.files > 0 ? 'no trait applies to the changes' : 'no changes'}).`
  return formatReport(target, settings, ran.review)
}

async function storedTraits($: EngineInterface, root: string): Promise<string[]> {
  const ran = await $.process
    .run([await traitsBin($), 'ls', '--json'], { cwd: root, timeoutMs: LS_TIMEOUT_MS })
    .catch((error: unknown) => errorText(error))
  if (typeof ran === 'string') return [`  traits ls failed: ${ran}`]
  if (ran.exitCode !== 0) return [`  traits ls failed: ${failureText(ran.stderr)}`]
  try {
    const traits = JSON.parse(ran.stdout) as { name: string; path: string }[]
    return traits.map(trait => `  ${trait.name}: ${relativeTo(root, trait.path)}`)
  } catch {
    return ['  traits ls printed no JSON list']
  }
}

async function summary($: EngineInterface, options: PluginOptions, overrideProvider?: Provider): Promise<string> {
  const settings = settingsFrom(options, overrideProvider)
  forgetKey()
  const key = await apiKey($, options, settings.provider)
  const sessionRoot = await $.session.root()
  const root = await findRoot($, sessionRoot)
  const traits = root && (await hasTraits($, root)) ? await storedTraits($, root) : []
  return [
    `jev-traits · ${settings.provider} (${settings.model}) · fix ≥ ${settings.fix} · double-check ≥ ${settings.check} · pass ≥ ${settings.pass}` +
      ` · edits ${options.check_edits === false ? 'not checked' : 'checked'}`,
    key ? `Key: from ${key.source}.` : KEY_CONFIG[settings.provider].help,
    root
      ? `Traits: ${traits.length} in ${root}/${TRAITS_DIR}`
      : `Traits: no ${TRAITS_DIR} folder at or above ${sessionRoot}. Add one as ${TRAITS_DIR}/<name>.md.`,
    ...traits,
    ...(history.length > 0
      ? ['Recent checks:', ...history.slice(-10).map(entry => `  ${new Date(entry.at).toTimeString().slice(0, 8)}  ${entry.line}`)]
      : []),
    'Run /traits check [changed|staged|unstaged|untracked|<files…>] to check work in progress, or /traits use <jev|gemini> to switch decision models.',
  ].join('\n')
}

export const register: Register = (on, options: PluginOptions) => {
  let activeProvider: Provider | undefined

  on('session.start', async ($, e, next) => {
    activeProvider = undefined
    await $.command.register({
      name: 'traits',
      description: 'Show jev-traits status, switch decision provider, or check changes against the repository traits',
      argumentHint: '[check [changed|staged|unstaged|untracked|<files…>]|use <jev|gemini>]',
    }).catch((error: unknown) => report($, `jev: /traits not added (${errorText(error)}); check_traits still works`))
    await $.tool.register({
      name: 'check_traits',
      description:
        "Checks code against this repository's traits (.agents/traits/*.md and .agents/traits/<group>/*.md) with the traits CLI using TypeSafe Jev (default) or Gemini Decision Model. " +
        'Use it before committing (target staged), after adding or revising a trait, or to audit files. ' +
        'Findings are fast model judgments: read the trait and the code before changing anything, ' +
        'and report unsure results as unsure, never as passes.',
      inputSchema: {
        type: 'object',
        properties: {
          target: {
            type: 'string',
            enum: [...TARGETS],
            description: 'changed = staged + unstaged + untracked; files = the whole files listed in `files`',
          },
          files: {
            type: 'array',
            items: { type: 'string' },
            description: 'Paths or globs relative to the folder holding .agents/, or absolute; for target files',
          },
          trait: {
            type: 'string',
            description: 'Check one trait only, by name, or group/name for a grouped trait (for example project/no_default_exports)',
          },
          path: {
            type: 'string',
            description:
              'A folder or file inside the repository to check, absolute or relative to the session folder. ' +
              'Needed when the session was opened above the repository; defaults to the session folder.',
          },
          provider: {
            type: 'string',
            enum: [...PROVIDERS],
            description: 'Optional decision model provider for this check only: jev (default) or gemini.',
          },
        },
        required: ['target'],
      },
      isDeferred: false,
    })
    return next(e)
  })

  on('tool.call', { tool: ['Edit', 'Write', 'NotebookEdit'] }, async ($, e, next) => {
    const ran = await next(e)
    if (options.check_edits === false || ran.deny !== undefined || ran.isError) return ran
    if ((ran.result as { staged?: boolean } | undefined)?.staged) return ran
    const provider = settingsFrom(options, activeProvider).provider
    const feedback = await checkEdit($, options, e, activeProvider).catch((error: unknown) => {
      report($, `${provider}: ${errorText(error)}; edit not checked`)
      return undefined
    })
    return feedback ? { ...ran, context: [...(ran.context ?? []), feedback] } : ran
  }).catch(($, e, next) => next(e))

  on('tool.call', { tool: CHECK_TOOL }, async ($, e) => {
    const input = e as unknown as {
      target?: unknown
      files?: unknown
      trait?: unknown
      path?: unknown
      provider?: unknown
    }
    const target = TARGETS.find(one => one === input.target) ?? 'changed'
    const files = Array.isArray(input.files) ? input.files.filter((f): f is string => typeof f === 'string') : []
    const trait = typeof input.trait === 'string' && input.trait ? input.trait : undefined
    const path = typeof input.path === 'string' && input.path ? input.path : undefined
    const provider = isProvider(input.provider) ? input.provider : activeProvider
    const text = await checkTarget($, options, target, files, trait, path, provider).catch(
      (error: unknown) => `jev-traits could not check: ${errorText(error)}`,
    )
    return { result: text }
  }).catch(() => ({ result: 'jev-traits could not check: the check did not finish in time.' }))

  on('command.run', { command: 'traits' }, async ($, e) => {
    const [sub, ...rest] = e.args.trim().split(/\s+/).filter(Boolean)
    if (sub === 'use' || sub === 'provider') {
      const choice = rest[0]?.toLowerCase()
      if (choice === 'default' || choice === 'reset') {
        activeProvider = undefined
      } else if (isProvider(choice)) {
        activeProvider = choice
      } else {
        return { text: `Usage: /traits ${sub} <jev|gemini|default>` }
      }
      const settings = settingsFrom(options, activeProvider)
      const key = await apiKey($, options, settings.provider)
      report($, `jev-traits provider: ${settings.provider} (${settings.model})`)
      const head = `jev-traits provider: ${settings.provider} · ${settings.model}`
      return { text: key ? `${head} · key from ${key.source}.` : `${head}\n${KEY_CONFIG[settings.provider].help}` }
    }
    if (sub !== 'check') return { text: await summary($, options, activeProvider) }
    const { target, files } = targetFrom(rest)
    const text = await checkTarget($, options, target, files, undefined, undefined, activeProvider).catch(
      (error: unknown) => `jev-traits could not check: ${errorText(error)}`,
    )
    return { text }
  })
}

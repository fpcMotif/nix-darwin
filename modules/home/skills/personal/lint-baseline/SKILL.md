---
name: lint-baseline
description: "Layered oxlint baseline for TypeScript + React projects, run through `bun lint`: a shared base plus a Tailwind or StyleX styling layer and an optional Convex backend layer, proven by fixtures. Use when setting up lint in a new project, adding or switching a styling layer, adding Convex lint, or upgrading a lint plugin."
---

# Lint baseline

The baseline is **layers**: copy `lint/` into the project, then a root config extends `base.json`, one styling layer (`tailwind.json` or `stylex.json`), and `convex.json` when the project has a Convex backend. Every layer is **proven**: `lint/prove.ts` writes fixtures that each layer must catch, lints them through the project's real config, and goes red when a plugin fails to load or a rule stops firing. A green `bun lint` alone never counts, because a plugin that silently fails to load reports nothing.

## Steps

1. **Copy.** Copy this skill's `lint/` folder to the project root as `lint/`. Copy `oxlintrc.tailwind.json` or `oxlintrc.stylex.json` to `.oxlintrc.json`. Drop `./lint/convex.json` from `extends` when there is no `convex/` folder. Done when `.oxlintrc.json` extends exactly one styling layer.
2. **Root settings.** Set `settings["design-system"].primitives` to the folder that holds the design-system primitives, and extend `ignorePatterns` with the project's non-gated folders (scripts, docs, generated code). Both keys live in the root config only (see Gotchas). Done when the primitives folder exists on disk.
3. **Install, pinned.** Add the packages in the Pins table with `bun add -d`, exact versions for every JS plugin. Done when `bun install --frozen-lockfile` succeeds.
4. **Prove.** Run `bun lint/prove.ts --styling tailwind` (or `stylex`). Done when it prints that every layer fires and the clean file lints clean.
5. **Burn down.** Run `bun lint` and fix every hit at its cause: extract a nested branch into a named helper for `complexity`, add the table name for `explicit-table-ids`, read the typed `env` for `no-process-env`. A per-path override is the escape hatch for a folder whose shape a rule cannot fit (framework adapters, primitives), each with a one-line reason. Done when `bun lint` exits 0 with no disable comments added.
6. **Gate.** Add `bun lint` and the step-4 prove command to CI, beside `bun check -b`. Done when CI runs both on every push.

Upgrading a plugin: bump the pin, run step 4, and update the Pins table here when it stays green.

## Layers

| Layer | Owns | Plugins |
|---|---|---|
| `base.json` | Correctness, suspicious and pedantic categories, type-aware; type-safety rules; cyclomatic `complexity` max 10; JSDoc-as-contract; test honesty; relaxed type rules inside tests | native `typescript` `react` `jsx-a11y`, vendored `anti-slop` and `readability`, `eslint-plugin-jsdoc` (as `jsdoc-js`), `@interfere/landmines` |
| `tailwind.json` | Class values: raw colors, arbitrary values, unknown classes, dynamic class strings, inline styles, restyling a primitive. Structure: one-way imports, rebuilt and duplicate primitives, wrapped libraries, closed variants | `@shadcn/lint` for values, `outtrue` for structure |
| `stylex.json` | Style values: valid styles, longhands, key order, unused keys, `.stylex.ts` placement, `stylex.props` conflicts. Structure: the same outtrue rules plus JSX inline styles | `@stylexjs/eslint-plugin`, `outtrue` |
| `convex.json` | `convex/**` only: object-form functions, args validators, table names on `ctx.db`, indexed and bounded reads, crons off the hour, schema cycles, duplicate indexes, runtime imports, typed `env`, access control | `@convex-dev/eslint-plugin` |

Each concern has exactly one owning rule. outtrue's class-string rules (`no-raw-values`, `semantic-tokens-only`, `known-tokens`, `layout-only-classname`, `no-template-classname`, `no-inline-style`) duplicate `@shadcn/lint` under Tailwind and read nothing under StyleX, so the Tailwind layer leaves them to shadcn and the StyleX layer keeps only `no-inline-style`.

`readability/cognitive-complexity` is advisory and off in the gate. Turn it on in a side config during a refactor pass to rank the functions a reader struggles with most.

## Pins

Verified together on Bun 1.4.6 (its built-in `bun lint`) with TypeScript 7.0.2.

| Package | Version | Why pinned |
|---|---|---|
| `@oxlint/plugins` | 1.96.0 | Runs the vendored `lint/plugins` from source |
| `eslint-plugin-jsdoc` | 65.4.3 | The JS-plugin loader is alpha |
| `@interfere/landmines` | 0.4.0 | Same |
| `@shadcn/lint` | 0.2.5 | Same |
| `outtrue` | 0.5.0 | Same |
| `@stylexjs/eslint-plugin` | 0.19.2 | Same |
| `@convex-dev/eslint-plugin` | 5.0.0 | 6.x needs the TypeScript 6 API and crashes on TypeScript 7 |

## Gotchas

- **Root-only keys.** oxlint carries `jsPlugins`, `rules`, `categories`, `options` and `overrides` through `extends`, and drops `settings` and `ignorePatterns`. A primitives setting placed in a layer makes outtrue report that no primitives folder is set.
- **Loading a plugin enables nothing.** A JS plugin's rules run only when named in `rules`. A config that lists `@shadcn/lint` in `jsPlugins` with no `shadcn/*` rule checks nothing; `prove.ts` exposes that.
- **The `jsdoc-js` alias.** `jsdoc` is oxlint's native plugin, so the ESLint plugin loads under `jsdoc-js`. The pedantic category turns on native `jsdoc/require-*` rules that restate the signature; `base.json` turns them off and keeps `jsdoc-js/no-types`, so TypeScript stays the only source of types. Require JSDoc only on a package's public entry files, through a project override.
- **Convex typed env.** Generate `convex/convex.config.ts` from `.env.schema` items tagged `@tag(convex)` and read the generated `env` from `_generated/server`. Tests mutate `process.env` in place, because `env` keeps a reference to the original object.
- **Convex syntactic fallbacks.** oxlint passes JS plugins no types, so `explicit-table-ids` and `no-collect-in-query` match by name. The type-aware codemod `bunx @convex-dev/codemod@latest explicit-ids` adds table names in one pass, and every `ctx.db` fake in tests takes the table name first.
- **React Compiler rules.** `base.json` keeps them off; turn all eight on together with the compiler.
- **Test files.** Type-safety rules relax inside `*.test.*`, `*.spec.*`, `*.testkit.ts` and `e2e/`; test-honesty rules (landmines) run there at full strength.

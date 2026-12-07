# Generative UI for Claude Code (`eli5`)

Render a self-contained, interactive HTML artifact that explains one mechanism visually with big pictures, minimal words, and top-tier visual craft.

## 1. Delivery & Strict CSP (Claude Code `Artifact` Tool)

- **One self-contained HTML file**: Put `<!DOCTYPE html>`, all `<style>` rules, inline `<svg>` illustrations/diagrams, and inline `<script>` inside a single `.html` file.
- **Strict CSP — zero external requests**: Claude's `Artifact` viewer blocks all external hosts. Never reference CDNs (no Tailwind CDN or `gstatic.com`), Google Fonts, remote images, external stylesheets, or `fetch`/`XHR`. Use inlined CSS, system font stacks, and inline `<svg>` or `<canvas>`.
- **Publish with `Artifact`**:
  1. Write the HTML file (for example `/tmp/eli5-<slug>.html`) with a concise `<title>`.
  2. Call Claude Code's built-in `Artifact` tool with `file_path`, a fitting `favicon` emoji, and a short `label`.
- **Headless / non-Claude.ai fallback**: When the `Artifact` tool is unavailable (headless `claude -p`, API-key, Bedrock, or Vertex sessions), write the self-contained `.html` file, open it with `open <path>`, and report the file path.

## 2. Two-Pass Design Before Coding

Combine studio visual direction (Claude `frontend-design`) with concrete engineering craft before writing HTML:

1. **Draft a compact design plan** grounded in the topic's subject matter:
   - **Palette (4–6 named hex colors)** as a matched light + dark pair (`@media (prefers-color-scheme: dark)`).
   - **Typography**: One system font family or two clearly contrasted ones (e.g., geometric/humanist sans + serif or monospace only for live data/code), never arbitrary decorative fonts.
   - **Hero & layout concept**: Lead with the most characteristic visual of the topic — one large interactive scene or diagram above the fold — with explicit alignment and spacing rhythm.
2. **Critique and strip clichés**: If any choice looks like a generic AI-generated template, replace it before coding. Reject:
   - Warm cream + terracotta (`#D97757`) or near-black + acid-green defaults.
   - Identical rounded SaaS card grids with uniform `rgba(0,0,0,.1)` shadows and gradient washes.
   - Tracked ALL-CAPS eyebrow labels above headings, `A · B · C` middle-dot metadata strings, `→` appended to buttons/links, `01 / 02 / 03` markers on non-sequences, and fade-and-slide-up entrances on every section.
   - Accenting a single random word in a headline with italics or accent color.

## 3. Theming, Typography & Responsive Layout

- **Semantic CSS variables**: Define `--bg`, `--surface`, `--border`, `--fg`, `--muted`, `--accent`, `--accent-soft`, `--success`, `--warning`, `--error`, and `--chart-1`..`--chart-6` in `:root`, overridden in `@media (prefers-color-scheme: dark)`.
- **Typography scale & measure**:
  - Keep `12px` as the strict minimum text size everywhere (including SVG `<text>` labels).
  - Keep prose line lengths under `80ch` (aim for `45–75ch`).
  - Keep interactive `<input>` and `<select>` text at least `16px` on mobile to prevent unexpected browser zoom.
- **Fluid mobile-to-desktop layout (`360px` to wide viewports)**:
  - Use fluid widths (`width: 100%; min-width: 0`) and `1–2` column grids below `640px`, expanding at `@media (min-width: 640px)`.
  - Wrap any wide diagram or table in its own `overflow-x: auto` container so the page body never overflows horizontally.
  - Never wrap content in nested `overflow-y: auto` scroll boxes, and never size a top-level container with `h-screen`, `min-h-screen`, `100vh`, or `height: 100%`.
- **Live `<canvas>` theme sync**: Read computed token values via `getComputedStyle(document.documentElement)` and redraw on `window.matchMedia('(prefers-color-scheme: dark)').addEventListener('change', draw)` without resetting interactive state.

## 4. ELI5 Picture-First & Interactive Craft

- **Big picture first**: Open above the fold with a large, crisp inline `<svg>` diagram or interactive scene that makes the core mechanism click in seconds.
- **Few words, everyday concrete analogies**:
  - One idea per visual beat; short plain-English labels directly on or beside the parts of the picture.
  - Active voice and direct labels (`"Send letter"`, not `"Execute transmission"`). Zero unexplained jargon.
- **1–2 purposeful controls**: Add one slider, step toggle, or clickable part selector that visibly changes the diagram in real time and updates a plain-English caption.
- **Crisp functional motion**:
  - Keep UI transitions under `300ms` using `transform` and `opacity` with strong `ease-out` (`cubic-bezier(0.23, 1, 0.32, 1)`), never `ease-in`.
  - Add tactile press feedback (`transform: scale(0.97)` on `:active`) on buttons.
  - Avoid gratuitous page-load animations on every section; animate only what helps the reader follow state changes.

## 5. Quality Floor (Vercel Web Design Guidelines & Restraint Check)

Before publishing, verify every artifact meets this floor:

- **Semantic HTML & landmarks**: Use `<main>`, `<section>`, `<figure>`, `<figcaption>`, `<button>`, and `<label>`; keep one `<h1>` and an unbroken heading hierarchy.
- **Keyboard & focus**: Every control works via keyboard (`Tab`, `Enter`, `Space`, arrow keys where expected) with a visible `:focus-visible` outline (`outline-offset: 2px`), never `outline: none` without a clear replacement.
- **Touch targets & ARIA**: Minimum `44x44px` hit target on mobile (`>= 24px` on desktop), `aria-hidden="true"` on purely decorative SVG elements, `aria-label` on icon-only buttons, and `aria-live="polite"` on dynamic state readouts.
- **Numbers & contrast**: Use `font-variant-numeric: tabular-nums` on changing numbers; enforce WCAG contrast (`>= 4.5:1` for body text, `>= 3:1` for large text and active UI graphics) in both light and dark modes.
- **Reduced motion**: Wrap transitions and animations in `@media (prefers-reduced-motion: reduce)` fallbacks (instant state swaps or subtle opacity fades).
- **Final self-check**: Re-read the generated HTML for zero external URLs, zero clipped SVG `<text>` (`viewBox` padding and safe label widths), zero mobile overflow at `360px`, and remove at least one unnecessary decorative flourish.

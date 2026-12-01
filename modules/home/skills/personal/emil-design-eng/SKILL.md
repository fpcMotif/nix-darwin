---
name: emil-design-eng
description: Apply Emil Kowalski's UI polish, component ergonomics, and motion craft when building or reviewing UI.
---

# Design Engineering

## Review Format

When reviewing UI code, always output a Markdown table with `| Before | After | Why |` columns, one row per issue.

## Animation Decision Order

1. **Frequency gate**: Never animate keyboard-triggered actions or `100+/day` toggles (command palettes, shortcuts). Reduce `10s/day` hover/list motion; use standard motion on modals, drawers, and toasts; reserve delight for rare flows.
2. **Purpose**: Every animation needs spatial consistency, state feedback, or anti-jarring entry. Cut purely decorative motion on frequent paths.
3. **Easing**: Never use `ease-in` on UI. Use strong custom `ease-out` (`cubic-bezier(0.23, 1, 0.32, 1)`) for enter/exit, `ease-in-out` (`cubic-bezier(0.77, 0, 0.175, 1)`) for on-screen morphs, `cubic-bezier(0.32, 0.72, 0, 1)` for drawers, `ease` for color/hover, and `linear` for constant progress.
4. **Duration**: Keep UI motion under `300ms` (`100–160ms` press, `125–200ms` tooltip/popover, `150–250ms` select/dropdown, `200–500ms` modal/drawer). Make exit faster than enter.

## Component Rules

- **Press feedback**: Add `transform: scale(0.97)` on `:active` (`160ms ease-out`) for buttons and pressables.
- **No `scale(0)` entrances**: Start from `scale(0.95)` + `opacity: 0`.
- **Origin-aware popovers**: Scale popovers and menus from their trigger (`var(--transform-origin)`), keeping modals `center`.
- **Subsequent tooltips**: Delay the first tooltip, then open adjacent tooltips with `0ms` delay and `0ms` duration (`[data-instant]`).
- **Interruptibility**: Prefer CSS `transition` or springs over `@keyframes` on rapidly toggled UI so mid-flight retargeting keeps velocity.
- **Crossfade blur & `@starting-style`**: Add `filter: blur(2px)` (`< 20px`) when state crossfades overlap awkwardly; use `@starting-style` for JS-free CSS entrances.
- **GPU & accessibility**: Animate `transform` and `opacity` only, gate `:hover` behind `@media (hover: hover) and (pointer: fine)`, and replace spatial motion with opacity fades under `prefers-reduced-motion: reduce`.

## Deep References

- `clip-path` tabs/sliders, drag velocity/damping, Motion GPU gotchas, Sonner defaults, and DevTools debugging -> [references/details.md](references/details.md)

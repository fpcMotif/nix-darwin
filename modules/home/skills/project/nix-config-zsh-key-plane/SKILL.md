---
name: nix-config-zsh-key-plane
description: "Add or modify a zsh ZLE key plane / fzf picker binding in nix-config (modules/home/shell/zsh.nix, Ghostty typing veneer, and tests/unit/zsh-vi-mode-test.sh)."
---

# zsh key planes in nix-config (`martin.shell.search`)

Reference: `modules/home/shell/zsh.nix` (`^G` plane), `modules/home/ghostty.nix` (veneer), `tests/unit/zsh-vi-mode-test.sh`, `tests/lib/zsh-module-eval.nix`.

## Binding rules

- Native Zsh keymaps (`defaultKeymap = "viins"`, no `zsh-vi-mode` plugin). Bind chords in `viins`, `vicmd`, and `emacs`.
- Always strip bare `${search.prefix}` (`bindkey -rM "$km" '${search.prefix}'`) after binding chords, and strip `fzf-git.sh` plain-letter fallbacks (`^Gb` etc.) when keeping `^G^X` chords. With `KEYTIMEOUT=1`, a bound prefix races the second key.

## Empirical ZLE facts

- Nested `vared` inside a running widget fails (`ZLE cannot be used recursively (yet)`). Seed queries from `${LBUFFER##*[[:space:]]}` and fall back to `zle -M` guidance.
- Full-screen pickers in widgets: capture via `$(...)` BEFORE `zle -I`, append to `LBUFFER`, then `zle reset-prompt`. Cancel must leave `BUFFER` untouched.
- Widget invocation requires real ZLE; headless tests check keymap tables only.
- In zsh glob patterns held in variables, `\?` does NOT match literal `?`; bare `?` does.
- `fzf-git.sh` nixpkgs patch names widgets `<fzfStoreBin>/fzf-git-<obj>-widget` (including `fzf-git-?list_bindings-widget`).
- Ghostty veneer bytes: `text:\xNN` (two hex digits); chords sending upstream `^G` stay fixed `\x07\x02`.
- After editing interpolated array tips, verify `zsh -n` (run automatically by `unit-zsh-vi-mode`).

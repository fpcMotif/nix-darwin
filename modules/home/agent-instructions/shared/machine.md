## Filesystem and Nix lookups

macOS uses BSD `stat`, `sed`, `date`, `xargs`. Answer ownership in 1-2 calls.

- **Files**: `eza -l PATH` or `stat -f '%z %Sm %N' PATH` (no `stat -c`).
- **Nix roots**: `readlink -f "$(command -v NAME)"` then `nix-store --query --roots STORE_PATH`, or `nix-store --gc --print-roots | bgrep NAME`.

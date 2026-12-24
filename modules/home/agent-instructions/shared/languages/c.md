## C

C here is mostly per-call programs: an agent starts one on every tool call (`pkgs/claude-hooks`). An empty process costs about 1 ms, so cut startup before tuning loops.

### Startup

- Launch the binary directly. `sh -c` adds about 3 ms per call and `makeWrapper` about 1 ms, so give a hook an absolute path plus `args`, and compile store paths in with `-D`. Without the shell, `PWD` still names the folder the agent started in, so take the folder from `getcwd` or the payload's `cwd`.
- Keep imports few (`nm -u BIN | wc -l`). The macOS loader spends about 3 us on each libc symbol. Input comes from `read`, and output collects in one `Buf` for a single `write`.
- Keep `regcomp` off the usual path. Scan bytes for a pattern that runs on every call, and put a `strstr` for a literal every match must contain in front of the rest.

### Data and files

- Pass `(pointer, length)` spans into the input and copy only what outlives it. Reuse one `Buf` per process or thread.
- Walk folders by `d_type`, with `lstat` only for `DT_UNKNOWN`. Open a file and handle the error rather than checking it first.
- In batch commands, threads claim blocks of files with `atomic_fetch_add` and store results in input order, so every run prints the same bytes.

### Proof

- A rewrite has the old code as its oracle: link both into one program and compare stdout, stderr, and exit code on real payloads, then on fuzzed ones built from the words the patterns look for. Plant bugs to show the comparison catches them.
- Compare builds by instructions retired, which hold steady on a busy machine, and time them interleaved beside an empty program.
- `-O3 -flto` changed nothing here and a bump arena saved 1%, so add either only with a measurement.

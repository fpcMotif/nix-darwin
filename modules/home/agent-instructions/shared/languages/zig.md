## Zig

Follow TigerStyle (safety, performance, developer experience). Parse `zig env` as ZON (`.lib_dir = "..."`, `.std_dir = "..."`).

### Safety and control flow

- Bound loops/queues, iterate instead of recursing, assert non-termination on event loops.
- Allocate statically at startup with no runtime alloc/free/realloc.
- Use `u32`/`u64` (`usize` for slice bounds only). Cap functions at 70 lines, push `if`/`switch` up and `for` into pure leaves, mutate in parents.
- Split compound booleans into nested `if`/`else` (`else { if (...) {} }`), state invariants positively. Pass explicit call options (`@prefetch(...)`). Batch events. Compiler warnings are errors, handle errors explicitly, crash on bugs.

### Assertions

- >=2 assertions/fn checking args, returns, invariants (positive/negative), paired across I/O. Split compound asserts (`assert(a); assert(b);`), inline `if (a) assert(b);`, check constants/sizes in `comptime`.

### Memory and cache invalidation

- Pass >16 B read-only args as `*const T`. Init large/immovable structs in-place via out-pointer (`fn init(target: *T) !void`), container structs too.
- Smallest scope before use, single state source, lowest-dim return (`void > bool > u64 > ?u64 > !u64`), run to completion, zero padding, blank lines around alloc + `defer`.

### Performance

- Budget network/disk/memory/CPU bandwidth and latency first, optimize the weighted bottleneck. Batch control vs data planes. Extract hot loops into standalone functions without `self`.

### Naming, types, and formatting

- `snake_case` files/symbols (`VSRState` acronyms capitalized), full words, long flags (`--force`), units/qualifiers descending (`latency_ms_max`), equal-length pairs (`source`/`target`), caller-prefixed callbacks last.
- Top-down file order (`main` first), struct order (fields, types + `const Self = @This();`, methods). Positional unique singletons, `options: struct` for same-type/nullable args.
- Separate `index` (0-based), `count` (1-based), `size`. Use `@divExact`/`@divFloor`/`div_ceil`. Format via `zig fmt` (4 spaces, 100 cols, braces on multi-line `if`). Zero external deps, `scripts/*.zig`.

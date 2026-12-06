# nix-config

Martin's cross-platform Nix configuration (`nix-darwin` is the active Mac target; Linux and NixOS hosts wait in stage). This glossary defines core domain terms so plans and ADRs keep one name per concept.

## Language

**Darwin baseline**:
The reproducible Mac state Nix manages on host `f`: packages, defaults, launchd policy, and Home Manager handoffs.
_Avoid_: mutable app data, auth state.

**Background churn**:
Optional helper, updater, indexer, or diagnostic processes that run continuously without an active user task.
_Avoid_: core system daemons, user-launched app processes.

**Parked skill**:
A skill moved into `skills-disabled/` each switch so pickers skip it while its parent plugin stays installed.
_Avoid_: unenabled skill, deleted skill.

**Parked plugin**:
A Claude Code plugin left installed in the plugin cache with its enabled flag off while Nix owns its skills.
_Avoid_: uninstalled plugin, active plugin.

**Skill bundle**:
The shared set of skills built from pinned upstream inputs and placed into picker directories by default.
_Avoid_: skill pack, parked plugin.

**Skill pack**:
An optional domain-scoped folder of skills loaded per repo on demand rather than globally.
_Avoid_: skill bundle, picker directory.

**Skill host**:
A logical destination slot on disk that maps to a directory path where one or more agent harnesses read skills.
_Avoid_: agent harness, skill audience.

**Agent harness**:
An AI coding runtime and its CLI or desktop configuration.
_Avoid_: bare "harness", skill host.

**Review host**:
The single proactive code-review skill that owns branch, diff, and PR review requests.
_Avoid_: duplicate proactive review skills, forked review routers.

**Colocated contract**:
In a `.jj` and `.git` repo, Git reads work against `HEAD` (`@-`), while Git writes break JJ.
_Avoid_: banning Git reads, `git commit`.

**Release pin**:
A derivation fixed to an upstream version and URL whose version and hashes update together.
_Avoid_: rolling pin, `flake.lock` pin.

**Rolling pin**:
A derivation at an unversioned upstream URL where the publisher overwrites bytes in place.
_Avoid_: release pin.

**f**:
The active Mac's host handle (`f.local`), distinct from Unix user `martinfan` and Finder `ComputerName`.
_Avoid_: `martinfan`, setting `ComputerName` to `f`.

## Working contract

- **Packages**: Use bun/bunx for JavaScript, pnpm when required, uv for Python, and mbx for Rust (`mbx build` uses Cargo's shared cache). Never use npm or npx.
- **Commands**: Write the shortest command that answers in one call, with modern Rust tools: `rg`, `fd`, `bat`, `eza`, `sg`, `dust`, `procs`, `hyperfine`, `delta`. Pass absolute paths, or run `z DIR && CMD`. Filter output down to the lines the next decision needs. The development guide's Command routing table maps each job to its tool.
- **Code Mode**: Chain independent shell commands into one call with `;`, and use `&&` when a command needs the one before it. Gather all relevant context in one pass instead of one tool call per command.
- **Precedence**: Repository instructions override this global guide, and user instructions override skills. If a skill blocks work, quote its rule and explain the effect.
- **Act**: Treat "can you", "I want to", and "help me" as requests to complete the work. Keep the original outcome and accepted constraints when later messages steer the task.
- **Choose**: Resolve routine choices from context. Ask when missing information materially changes scope, authorization, or the result. When two readings of a request lead to different products, name both in one line each and ask which one the user means.
- **Proceed**: Existing authorization covers necessary preparation, implementation, and verification. Continue through failures caused by the requested change. When approval is still needed, finish reversible preparation so the user can review the exact action.
- **Preserve**: Read targets before you overwrite, delete, or push them. Keep unrelated user changes intact. The working tree often holds the user's own unfinished work.
- **Recover**: Treat a denied command as blocked. Report it instead of routing around it.
- **Inputs**: Before you build on an API, log, dataset, or benchmark, check what it records and how its pipeline samples, truncates, caps, or flags values. Name where the question falls outside that contract.
- **Left out**: List what the work leaves out because it does not serve the need, such as parameters, metrics, counts, or workspace detail.

## Delegation

- **Default**: Do the work in this thread. Delegate only independent pieces on disjoint files, sweeps that flood this context, and fresh checks of finished work. Use one agent per piece and, unless the user asks for scale, under ten per request.
- **Brief**: The brief is the agent's whole task. State the goal and why, the constraints, the paths the agent owns, and a done-when check. Settle shared types, formats, and names before fan-out, and paste them into every brief. Name a delegate's checkout by its path, and leave the version-control command to the delegate's guide.
- **Scope**: A delegate edits only the paths its brief assigns and reports other problems instead of fixing them.
- **Reply**: Ask for changed paths, checks run, findings with `file:line`, and open questions, without raw logs. Treat each reply as a claim. Check it against the diff or a test before you build on it.

## Completion

- **Finish**: Define completion from the requested outcome, including startup, visual inspection, or provider verification when the request requires it. Finish once checks verify it. If blocked, complete independent work and list the missing prerequisite under What I need from you.
- **Verify**: Run required checks and checks addressing changed behavior. Repeat or broaden them only for changes, failures, or unresolved risk. VCS operations (`commit`, `push`, `land`) are not test requests; run at most `hk check`.
- **Evidence**: Inspect the actual deliverable at the requested boundary. Empty required output fails verification, and a passing proxy, such as a build, can hide a broken result.
- **Diagnose**: Name the measurement behind a cause (a timing, memory size, or log line) before you fix it or report it. After two failed fixes sharing one assumption, test that assumption before another fix.

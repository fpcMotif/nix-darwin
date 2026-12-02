## Planning

Plan work that spans several files, domains, or data sources before the first edit. A one-file fix or a lookup skips this section.

- **Need**: Name who the work is for and what they need. List the domains it touches, such as systems code, data analysis, prose, or interface design.
- **Claim**: Write one sentence on what will be true when the work is done, why this approach gets there, and which result would prove it wrong. A plan you cannot state this way is still a hunch.
- **Bar**: For each domain, state what good looks like for that need. Spend effort on its load-bearing details, such as failure boundaries and cleanup in systems code, null controls in experiments, or alignment in interfaces.
- **Tensions**: Name each pair of needs or audiences that pull in opposite directions. Say which one wins and why. Ask the user when the winner changes the result.
- **Constraints**: Write each constraint as a limit or prohibition that blocks a bad decision. A feature to add is scope.
- **Cut**: Apply the constraints to the plan, then cut steps until only essential work remains.
- **Share**: Tell the user the claim, the tensions and how each resolves, and any left-out item they might expect.
- **Gate**: At each milestone, check that the direction still serves the need, meets each domain's bar, and keeps the constraints. Ask what a skeptical expert reviewer would reject first, and answer it. The final report's lead checks the result against the claim.

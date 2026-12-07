import { eslintCompatPlugin } from "@oxlint/plugins";

import { cognitiveComplexityRule } from "./rules/cognitive-complexity.ts";

/** Rules that keep a function readable by a human in one pass. */
const readabilityPlugin = eslintCompatPlugin({
	meta: { name: "readability" },
	rules: {
		"cognitive-complexity": cognitiveComplexityRule,
	},
});

export default readabilityPlugin;

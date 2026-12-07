import { defineRule } from "@oxlint/plugins";

import type { ESTree } from "@oxlint/plugins";

// Cognitive complexity per SonarSource's white paper, scored per function.
// Three ideas: a control-flow structure costs +1; every structure a reader
// must hold open around it adds +1 more (nesting); shorthand that reads as
// one idea (`a && b && c`, an `else if` chain) costs +1 total.
//
// Policy calls, all fixtured in ../fixtures (ADR-0047):
// - Each function is scored on its own (Biome's choice, not SonarJS's fold),
//   so a component with six small callbacks is six small scores.
// - Nesting counts the BODIES a structure opens (consequent, loop body, catch
//   block), not its condition. `if (a ? b : c)` is 2, not 3.
// - `??` is free. A default value is not a path the reader follows; charging
//   it made fixture factories with many defaults outscore real branching.
// - Past ten nested functions the enclosing one is marked 255 and reported as
//   too deep to score (Biome's cap), never silently skipped.

type FunctionLike = ESTree.ArrowFunctionExpression | ESTree.Function;

type Contribution = {
	readonly line: number;
	readonly column: number;
	readonly construct: string;
	readonly increment: number;
};

type Frame = {
	readonly fn: FunctionLike;
	readonly depth: number;
	readonly excluded: boolean;
	score: number;
	capped: boolean;
	readonly ledger: Contribution[];
};

const DEFAULT_MAX = 15;
const MAX_SCORE = 255;
const MAX_FUNCTION_DEPTH = 10;
const LEDGER_LIMIT = 12;

function isElseIf(node: ESTree.IfStatement): boolean {
	return node.parent.type === "IfStatement" && node.parent.alternate === node;
}

function unwrapParens(node: ESTree.Node): ESTree.Node {
	let current = node;
	while (current.type === "ParenthesizedExpression") {
		current = current.parent;
	}
	return current;
}

// Runs of one operator count once: only the top of a same-operator chain pays.
function startsLogicalRun(node: ESTree.LogicalExpression): boolean {
	const parent = unwrapParens(node.parent);
	return !(parent.type === "LogicalExpression" && parent.operator === node.operator);
}

// `child` is a body that `structure` opens, so anything inside it is one level
// deeper for the reader. Conditions, discriminants and loop headers are not.
function opensNestedBody(structure: ESTree.Node, child: ESTree.Node): boolean {
	switch (structure.type) {
		case "IfStatement":
			return (
				child === structure.consequent ||
				(child === structure.alternate && child.type !== "IfStatement")
			);
		case "ConditionalExpression":
			return child === structure.consequent || child === structure.alternate;
		case "ForStatement":
		case "ForInStatement":
		case "ForOfStatement":
		case "WhileStatement":
		case "DoWhileStatement":
		case "CatchClause":
			return child === structure.body;
		case "SwitchStatement":
			return child.type === "SwitchCase";
		case "ArrowFunctionExpression":
		case "FunctionDeclaration":
		case "FunctionExpression":
			return child === structure.body;
		default:
			return false;
	}
}

// The walk stops at the outermost function: its own body is depth 0, and
// module-level control flow around it (`if (dev) { function f() … }`) is not
// something a reader of `f` holds open.
function nestingOf(node: ESTree.Node, outermostFn: FunctionLike): number {
	let depth = 0;
	let child: ESTree.Node = node;
	let current: ESTree.Node | null = node.parent;
	while (current !== null && current !== outermostFn) {
		if (opensNestedBody(current, child)) depth += 1;
		child = current;
		current = current.parent;
	}
	return depth;
}

// The diagnostic sits on the name a reader would search for, falling back to
// the function's first line so a 200-line arrow is not painted red end to end.
function reportTarget(fn: FunctionLike): { node: ESTree.Node } | { loc: ESTree.LineColumn } {
	if (fn.id !== null) return { node: fn.id };
	const owner = fn.parent;
	if (owner.type === "VariableDeclarator" && owner.init === fn) return { node: owner.id };
	if (
		(owner.type === "MethodDefinition" ||
			owner.type === "PropertyDefinition" ||
			owner.type === "Property") &&
		owner.value === fn
	) {
		return { node: owner.key };
	}
	return { loc: fn.loc.start };
}

type Options = { readonly max: number; readonly explain: boolean };

function readOptions(options: readonly unknown[]): Options {
	const first = options[0];
	let max = DEFAULT_MAX;
	let explain = false;
	if (first !== null && typeof first === "object") {
		if ("maxAllowedComplexity" in first && Number.isInteger(first.maxAllowedComplexity)) {
			max = Number(first.maxAllowedComplexity);
		}
		if ("explain" in first) explain = first.explain === true;
	}
	return { max, explain };
}

// Largest contributions first, so the reader sees what to extract.
function formatLedger(ledger: readonly Contribution[]): string {
	const sorted = [...ledger].sort((a, b) => b.increment - a.increment || a.line - b.line);
	const shown = sorted
		.slice(0, LEDGER_LIMIT)
		.map((entry) => `${entry.construct}@${entry.line}:${entry.column + 1} +${entry.increment}`);
	const rest = sorted.length > LEDGER_LIMIT ? `, … ${sorted.length - LEDGER_LIMIT} more` : "";
	return ` Contributions: ${shown.join(", ")}${rest}.`;
}

/** Cap the cognitive complexity of every function so a reader can follow it top to bottom. */
export const cognitiveComplexityRule = defineRule({
	meta: {
		type: "suggestion",
		docs: {
			description:
				"Disallow functions whose cognitive complexity (SonarSource metric) exceeds a maximum.",
		},
		messages: {
			excessive:
				"Excessive complexity of {{score}} detected (max: {{max}}).{{ledger}} Extract the nested branches into named helpers and flatten the control flow so the function reads top to bottom.",
			tooDeep:
				"Excessive complexity of {{score}} detected (max: {{max}}). This function is too complex or too deeply nested to calculate an accurate score.",
		},
		schema: [
			{
				type: "object",
				properties: {
					maxAllowedComplexity: { type: "integer", minimum: 0 },
					explain: { type: "boolean" },
				},
				additionalProperties: false,
			},
		],
		defaultOptions: [{ maxAllowedComplexity: DEFAULT_MAX, explain: false }],
	},
	createOnce(context) {
		let options: Options = { max: DEFAULT_MAX, explain: false };
		let frames: Frame[] = [];

		function top(): Frame | undefined {
			return frames[frames.length - 1];
		}

		function enterFunction(node: FunctionLike): void {
			const parent = top();
			let excluded = false;
			if (parent !== undefined && parent.depth >= MAX_FUNCTION_DEPTH) {
				parent.score = MAX_SCORE;
				parent.capped = true;
				excluded = true;
			}
			frames.push({
				fn: node,
				depth: parent === undefined ? 1 : parent.depth + 1,
				excluded: excluded || (parent?.excluded ?? false),
				score: 0,
				capped: false,
				ledger: [],
			});
		}

		function exitFunction(node: FunctionLike): void {
			const frame = frames.pop();
			if (frame === undefined || frame.fn !== node || frame.excluded) return;
			if (frame.score <= options.max) return;
			if (frame.capped) {
				context.report({
					...reportTarget(node),
					messageId: "tooDeep",
					data: { score: frame.score, max: options.max },
				});
				return;
			}
			context.report({
				...reportTarget(node),
				messageId: "excessive",
				data: {
					score: frame.score,
					max: options.max,
					ledger: options.explain ? formatLedger(frame.ledger) : "",
				},
			});
		}

		function add(node: ESTree.Node, construct: string, increment: number): void {
			const frame = top();
			if (frame === undefined || frame.capped) return;
			frame.score = Math.min(MAX_SCORE, frame.score + increment);
			if (frame.score >= MAX_SCORE) frame.capped = true;
			frame.ledger.push({
				line: node.loc.start.line,
				column: node.loc.start.column,
				construct,
				increment,
			});
		}

		function addStructural(node: ESTree.Node, construct: string): void {
			const outermost = frames[0];
			if (outermost === undefined) return;
			add(node, construct, 1 + nestingOf(node, outermost.fn));
		}

		function addFlat(node: ESTree.Node, construct: string): void {
			add(node, construct, 1);
		}

		return {
			before() {
				options = readOptions(context.options);
				frames = [];
			},
			FunctionDeclaration: enterFunction,
			"FunctionDeclaration:exit": exitFunction,
			FunctionExpression: enterFunction,
			"FunctionExpression:exit": exitFunction,
			ArrowFunctionExpression: enterFunction,
			"ArrowFunctionExpression:exit": exitFunction,
			IfStatement(node) {
				if (isElseIf(node)) addFlat(node, "else if");
				else addStructural(node, "if");
				if (node.alternate !== null && node.alternate.type !== "IfStatement") {
					addFlat(node.alternate, "else");
				}
			},
			ConditionalExpression: (node) => addStructural(node, "?:"),
			SwitchStatement: (node) => addStructural(node, "switch"),
			ForStatement: (node) => addStructural(node, "for"),
			ForInStatement: (node) => addStructural(node, "for-in"),
			ForOfStatement: (node) => addStructural(node, "for-of"),
			WhileStatement: (node) => addStructural(node, "while"),
			DoWhileStatement: (node) => addStructural(node, "do-while"),
			CatchClause: (node) => addStructural(node, "catch"),
			LogicalExpression(node) {
				if (node.operator === "??") return;
				if (startsLogicalRun(node)) addFlat(node, node.operator);
			},
			BreakStatement(node) {
				if (node.label !== null) addFlat(node, "break label");
			},
			ContinueStatement(node) {
				if (node.label !== null) addFlat(node, "continue label");
			},
		};
	},
});

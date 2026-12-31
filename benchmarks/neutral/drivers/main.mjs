// Adapted from toml++'s benchmarks/compare/javascript/main.mjs
// (marzer/tomlplusplus v3.5.3, e2d7b8950b9dc68600c9b4ff6ed0496ffd4d6abc; MIT).
// The CLI and loop are unchanged. NEUTRAL_BENCH_CPU_TIME=1 swaps
// performance.now() (wall) for process.cpuUsage() (process user+system CPU),
// which excludes descheduling on a contended host.

import { readFileSync } from "node:fs";

const [library, operation, path, seconds] = process.argv.slice(2);
if (seconds === undefined) {
	console.error("usage: main.mjs <library> parse|format <document> <seconds>");
	process.exit(1);
}

process.on("uncaughtException", (err) => {
	console.error(err.message);
	process.exit(1);
});

const { default: toml } = await import(library);
// without this option smol-toml rejects integers over 53 bits
const parse = (text) => toml.parse(text, { integersAsBigInt: "asNeeded" });

const cpuTime = process.env.NEUTRAL_BENCH_CPU_TIME;
const useCpuTime = cpuTime !== undefined && cpuTime !== "" && cpuTime !== "0";
const now = useCpuTime
	? () => {
			const usage = process.cpuUsage();
			return (usage.user + usage.system) / 1000; // ms
	  }
	: () => performance.now(); // ms

const text = readFileSync(path, "utf8");
const limit = Number(seconds) * 1000;
const document = parse(text);
const run = operation === "format" ? () => toml.stringify(document) : () => parse(text);

const samples = [];
const start = now();
do {
	const before = now();
	run();
	samples.push((now() - before) / 1000);
} while (now() - start < limit);

console.log(Object.keys(document).length);
console.log(samples.join("\n"));

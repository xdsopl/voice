/*
Checks the fingerprint of the page in version.js against version.mjs and the files of the checkout

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

import fs from "node:fs";
import { execFileSync } from "node:child_process";
import { page_files, fingerprint, running } from "./version.js";

let passed = 0, failed = 0;
function check(name, got, want) {
	if (got === want) {
		++passed;
	} else {
		++failed;
		console.log("FAIL " + name + ": got " + got + ", want " + want);
	}
}

const here = new URL("./", import.meta.url);
const disk = async name => new Uint8Array(fs.readFileSync(new URL(name, here)));

/* the files the page loads, each once and all of them in the checkout */
for (const name of ["index.html", "version.js", "blake2s.js", "voice_16000.wasm", "voice_44100.wasm", "voice_48000.wasm"])
	check("files with " + name, page_files.includes(name), true);
check("files each once", new Set(page_files).size, page_files.length);
for (const name of page_files)
	check(name + " exists", fs.existsSync(new URL(name, here)), true);
/* and what the page fetches or imports by name is among them */
const page = new TextDecoder().decode(await disk("index.html"));
for (const match of page.matchAll(/(?:fetch|import)\(\s*"\.?\/?([^"]+)"\s*\)/g))
	check("page loads listed " + match[1], page_files.includes(match[1]), true);
/* and the examples it offers */
const examples = [...page.matchAll(/<option value="(examples\/[^"]+)"/g)].map(match => match[1]);
check("page offers examples", examples.length > 0, true);
for (const name of examples)
	check("files with the example " + name, page_files.includes(name), true);
/* and the module of each of its rates */
const rates = page.match(/const rates = \[([0-9, ]+)\];/);
check("page names its rates", !!rates, true);
check("page loads the module of a rate", /fetch\("voice_" \+ use \+ "\.wasm"\)/.test(page), true);
for (const rate of rates ? rates[1].split(", ") : [])
	check("files with the module of " + rate + " Hz", page_files.includes("voice_" + rate + ".wasm"), true);

/* 8 hex digits, the same for the same files, changed by any byte, name or order */
const files = [["a.js", Uint8Array.of(1, 2, 3)], ["b.css", Uint8Array.of(4)]];
const print = fingerprint(files);
check("fingerprint of 8 hex digits", /^[0-9a-f]{8}$/.test(print), true);
check("fingerprint the same again", fingerprint(files.map(([name, bytes]) => [name, bytes.slice()])), print);
check("fingerprint with a byte changed", fingerprint([["a.js", Uint8Array.of(1, 2, 4)], files[1]]) != print, true);
check("fingerprint with a name changed", fingerprint([["c.js", files[0][1]], files[1]]) != print, true);
check("fingerprint with the order changed", fingerprint([files[1], files[0]]) != print, true);
check("fingerprint with a byte moved across files", fingerprint([["a.js", Uint8Array.of(1, 2)], ["b.css", Uint8Array.of(3, 4)]]) != print, true);

/* the page as it runs is the checkout as version.mjs sees it, and a changed file changes it */
const current = await running(disk);
check("running of 8 hex digits", /^[0-9a-f]{8}$/.test(current), true);
check("version.mjs prints the same", execFileSync("node", ["version.mjs"], { cwd: here }).toString().trim(), current);
for (const changed of page_files)
	check("running with " + changed + " changed", await running(async name => {
		const bytes = await disk(name);
		return name == changed ? Uint8Array.from([...bytes, 0x20]) : bytes;
	}) != current, true);

console.log(passed + " passed, " + failed + " failed");
if (failed)
	process.exit(1);

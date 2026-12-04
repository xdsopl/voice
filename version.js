/*
Which version of the page is running: a fingerprint of the files it runs from

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

/*
GitHub Pages serves the files as they are, without a build step, so the page can't know its commit.
The fingerprint is BLAKE2s over each file's name, length and bytes, in the order of page_files,
so it names exactly the files the page runs from. `node version.mjs` gives the same for a checkout
and finds the commits that have it.
*/

import { BLAKE2s } from "./blake2s.js";

/* every file the page loads, this one included: a file missing here doesn't change the fingerprint */
export const page_files = ["index.html", "version.js", "blake2s.js", "voice_16000.wasm", "voice_44100.wasm", "voice_48000.wasm", "examples/rick_1200.voice", "examples/roboto_1200.voice", "examples/test_1200.voice"];

/* the first 4 bytes of BLAKE2s-256 over each name, a zero byte, its length as u32 little endian and its bytes, as 8 hex digits */
export function fingerprint(files) {
	const hash = new BLAKE2s(32);
	const text = new TextEncoder();
	for (const [name, bytes] of files) {
		const len = bytes.length;
		hash.update(text.encode(name));
		hash.update(Uint8Array.of(0, len & 255, len >> 8 & 255, len >> 16 & 255, len >>> 24));
		hash.update(bytes);
	}
	return Array.from(hash.digest().subarray(0, 4), byte => byte.toString(16).padStart(2, "0")).join("");
}

/*
The fingerprint of the running page: get(name) gives the bytes of a file, by default fetched next to this
module as the page gets it. There is no service worker, so the fetch goes through the browser's HTTP cache
like the page's own did, and gets the same copy while that is fresh: GitHub Pages allows ten minutes.
*/
export async function running(get = fetched(new URL("./", import.meta.url))) {
	const files = [];
	for (const name of page_files)
		files.push([name, await get(name)]);
	return fingerprint(files);
}

const fetched = base => async name => {
	const response = await fetch(new URL(name, base));
	if (!response.ok)
		throw new Error(name + ": " + response.status);
	return new Uint8Array(await response.arrayBuffer());
};

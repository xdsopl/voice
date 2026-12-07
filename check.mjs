/*
Checks the module against a synthetic voice of known pitch, against the native analyze and its synthesis analyzed again

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

import { readFileSync, writeFileSync, unlinkSync } from "fs";
import { execFileSync } from "child_process";

/* the rate of the module to check, 16000, 44100 or 48000 Hz */
const rate = Number(process.argv[2] || 48000), hop = rate / 100;
console.log("at " + rate + " Hz");
const { instance } = await WebAssembly.instantiate(readFileSync("voice_" + rate + ".wasm"));
const wasm = instance.exports;
wasm.__wasm_call_ctors();

/* two seconds: silence, a voice gliding from 80 to 320 Hz, a pause with noise and 60 Hz hum, and a steady 150 Hz voice,
   each voiced stretch a sum of harmonics up to 4 kHz falling by 6 dB per octave, with a formant at 700 Hz */
const length = 3 * rate;
const samples = new Float32Array(length);
const truth = new Float64Array(length);
let phase = 0, seed = 1;
/* xorshift stays in 32 bits, unlike a multiplication beyond 2^53, which made the noise repeat every 419 samples, a pitch at 44100 Hz */
const noise = () => { seed ^= seed << 13; seed ^= seed >>> 17; seed ^= seed << 5; return (seed >>> 0) / 4294967296 - 0.5; };
for (let i = 0; i < length; ++i) {
	const s = i / rate;
	let f0 = 0;
	if (s >= 0.3 && s < 1.5)
		f0 = 80 * Math.pow(4, (s - 0.3) / 1.2);
	else if (s >= 2 && s < 2.8)
		f0 = 150;
	truth[i] = f0;
	let v = 0.001 * noise();
	if (s >= 1.5 && s < 2)
		v += 0.01 * Math.sin(2 * Math.PI * 60 * s) + 0.003 * noise();
	if (f0) {
		phase += 2 * Math.PI * f0 / rate;
		for (let k = 1; k * f0 < 4000; ++k) {
			const f = k * f0, formant = 1 + 3 * Math.exp(-Math.pow((f - 700) / 200, 2));
			v += 0.2 / k * formant * Math.sin(k * phase);
		}
	}
	samples[i] = v;
}

new Float32Array(wasm.memory.buffer, wasm.audio(), length).set(samples);
const frames = wasm.analyze(length);
const pitch = new Float32Array(wasm.memory.buffer, wasm.pitch(), frames).slice();

let failed = 0, voiced = 0, errors = 0, worst = 0, missed = 0, false_voiced = 0;
for (let t = 0; t < frames; ++t) {
	const i = t * hop;
	/* skip the frames near the edges of the voiced stretches */
	const edge = [-1, 1].some(d => truth[Math.min(Math.max(i + d * 4 * hop, 0), length - 1)] == 0 != (truth[i] == 0));
	if (edge)
		continue;
	if (truth[i]) {
		++voiced;
		if (!pitch[t]) {
			++missed;
			continue;
		}
		const error = Math.abs(Math.log2(pitch[t] / truth[i])) * 1200;
		worst = Math.max(worst, error);
		if (error > 50)
			++errors;
	} else if (pitch[t]) {
		++false_voiced;
	}
}
console.log("synthetic: " + voiced + " voiced frames, " + missed + " missed, " + errors + " off by more than 50 cents, worst " + worst.toFixed(1) + " cents, " + false_voiced + " unvoiced frames voiced");
if (missed > voiced / 50 || errors || false_voiced)
	++failed;

/* the native analyze of the same samples, as 32 bit float WAV */
const wav = Buffer.alloc(58 + 4 * length);
wav.write("RIFF", 0);
wav.writeUInt32LE(50 + 4 * length, 4);
wav.write("WAVE", 8);
wav.write("fmt ", 12);
wav.writeUInt32LE(18, 16);
wav.writeUInt16LE(3, 20);
wav.writeUInt16LE(1, 22);
wav.writeUInt32LE(rate, 24);
wav.writeUInt32LE(4 * rate, 28);
wav.writeUInt16LE(4, 32);
wav.writeUInt16LE(32, 34);
wav.writeUInt16LE(0, 36);
wav.write("fact", 38);
wav.writeUInt32LE(4, 42);
wav.writeUInt32LE(length, 46);
wav.write("data", 50);
wav.writeUInt32LE(4 * length, 54);
for (let i = 0; i < length; ++i)
	wav.writeFloatLE(samples[i], 58 + 4 * i);
const name = process.env.KEEP_WAV || "check.wav";
writeFileSync(name, wav);
const native = execFileSync("./analyze", [name], { stdio: ["ignore", "pipe", "ignore"] }).toString().trim().split("\n").map(line => Number(line.split(" ")[1]));
/* the native analyze codes it into a .voice file too, which the module decodes */
let native_coded = null;
if (rate >= 16000) {
	execFileSync("./analyze", [name, "check.voice", "0", "1000"], { stdio: "ignore" });
	native_coded = readFileSync("check.voice");
	unlinkSync("check.voice");
}
if (!process.env.KEEP_WAV) unlinkSync(name);
let differ = 0;
for (let t = 0; t < frames; ++t)
	if ((native[t] > 0) != (pitch[t] > 0) || Math.abs(native[t] - pitch[t]) > 0.01 * pitch[t])
		++differ;
console.log("native: " + native.length + " frames, " + differ + " differ from the module");
if (native.length != frames || differ > frames / 100)
	++failed;

/* the synthesis analyzed again: as analyzed, it has to give the same pitch and energy, and with a monotone, only that pitch,
   and the same from what the decoder gets of the coded voice, which must fit into its bits and leave the analysis as it was */
const energy = new Float32Array(wasm.memory.buffer, wasm.energy(), frames).slice();
const envelope = new Float32Array(wasm.memory.buffer, wasm.envelope(), frames * wasm.band_count()).slice();
const mix = new Float32Array(wasm.memory.buffer, wasm.mix(), frames * wasm.mix_band_count()).slice();
function resynthesize(monotone, bitrate) {
	/* the analysis of the voice again, after the one of the synthesis before */
	new Float32Array(wasm.memory.buffer, wasm.audio(), length).set(samples);
	wasm.analyze(length);
	let count;
	if (bitrate) {
		const bytes = wasm.encode(bitrate, monotone, 1), capacity = Math.floor(bitrate * length / rate / 8);
		count = wasm.synthesize_coded(monotone, bytes);
		const kept = new Float32Array(wasm.memory.buffer, wasm.pitch(), frames).every((f, t) => f == pitch[t])
			&& new Float32Array(wasm.memory.buffer, wasm.envelope(), envelope.length).every((v, i) => v == envelope[i])
			&& new Float32Array(wasm.memory.buffer, wasm.mix(), mix.length).every((v, i) => v == mix[i]);
		console.log("coded: " + bytes + " of " + capacity + " bytes, " + (kept ? "analysis kept" : "analysis changed"));
		// the decoder makes the voice as long as its last frame reaches
		if (bytes > capacity || count < length || count >= frames * hop || !kept)
			++failed;
	} else {
		count = wasm.synthesize(monotone, 1);
	}
	const audio = new Float32Array(wasm.memory.buffer, wasm.synthesis(), count).slice();
	new Float32Array(wasm.memory.buffer, wasm.audio(), count).set(audio);
	const again = wasm.analyze(count);
	return {
		frames: again,
		pitch: new Float32Array(wasm.memory.buffer, wasm.pitch(), again).slice(),
		energy: new Float32Array(wasm.memory.buffer, wasm.energy(), again).slice(),
	};
}
for (const [monotone, bitrate] of [[0, 0], [120, 0], [0, 1000], [120, 1000]]) {
	const again = resynthesize(monotone, bitrate);
	let both = 0, flipped = 0, off = 0, louder = [];
	for (let t = 0; t < frames; ++t) {
		/* skip where the analysis changes voicing nearby, and the pause with hum: the synthesis turns the hum into noise
		   with the spectrum the analysis saw, whose skirt above 100 Hz the pitch search takes for a weak voice */
		if ([-4, 4].some(d => (pitch[Math.min(Math.max(t + d, 0), frames - 1)] > 0) != (pitch[t] > 0)))
			continue;
		if (t * hop >= 1.5 * rate && t * hop < 2 * rate)
			continue;
		if ((pitch[t] > 0) != (again.pitch[t] > 0)) {
			++flipped;
			continue;
		}
		if (!pitch[t])
			continue;
		++both;
		louder.push(again.energy[t] - energy[t]);
		if (Math.abs(Math.log2(again.pitch[t] / (monotone || pitch[t]))) * 1200 > 50)
			++off;
	}
	louder.sort((a, b) => a - b);
	const median = louder[louder.length >> 1];
	console.log("synthesis" + (monotone ? " at " + monotone + " Hz" : "") + (bitrate ? " coded with " + bitrate + " bit/s" : "") + ": " + again.frames + " frames, " + flipped + " changed voicing, " + off + " of " + both + " voiced off by more than 50 cents, energy " + median.toFixed(1) + " dB off");
	if (again.frames != frames || flipped > frames / 50 || off || Math.abs(median) > 1)
		++failed;
}

/* a coded voice opened again: decoding the bytes alone has to synthesize the same samples as from the analysis they were
   coded from, and something else than a coded voice has to fail */
{
	new Float32Array(wasm.memory.buffer, wasm.audio(), length).set(samples);
	wasm.analyze(length);
	/* all of the voice takes fewer bytes at a monotone */
	const whole = wasm.encode(1000000, 0, 1), flat = wasm.encode(1000000, 120, 1), clean = wasm.encode(1000000, 0, 0);
	console.log("coded whole: " + whole + " bytes, " + flat + " at a monotone, " + clean + " without noise");
	if (flat >= whole || clean >= whole)
		++failed;
	const bytes = wasm.encode(1000, 0, 1);
	const coded = new Uint8Array(wasm.memory.buffer, wasm.coded(), bytes).slice();
	const count = wasm.synthesize_coded(0, bytes);
	const expected = new Float32Array(wasm.memory.buffer, wasm.synthesis(), count).slice();
	new Uint8Array(wasm.memory.buffer, wasm.coded(), bytes).set(coded);
	const decoded = wasm.decode(bytes);
	const same = decoded == count && new Float32Array(wasm.memory.buffer, wasm.synthesis(), count).every((v, i) => v == expected[i]);
	/* the examples of the page, coded before, still decode: the format is frozen, whole and peeled to 500 bits per second,
	   as the page plays them by default */
	for (const name of ["examples/rick_4000.voice", "examples/roboto_4000.voice", "examples/test_4000.voice"]) {
		const example = readFileSync(name);
		new Uint8Array(wasm.memory.buffer, wasm.coded(), example.length).set(example);
		const samples = wasm.decode(example.length), frames = samples < 0 ? 0 : Math.floor(samples / hop) + 1;
		const voiced = new Float32Array(wasm.memory.buffer, wasm.pitch(), frames).filter(f => f > 0).length;
		const peeled = Math.min(example.length, Math.max(Math.floor(500 * Math.max(samples, 0) / rate / 8), 1));
		new Uint8Array(wasm.memory.buffer, wasm.coded(), peeled).set(example.subarray(0, peeled));
		const low = wasm.decode(peeled), low_frames = low < 0 ? 0 : Math.floor(low / hop) + 1;
		const low_voiced = new Float32Array(wasm.memory.buffer, wasm.pitch(), low_frames).filter(f => f > 0).length;
		console.log(name + ": " + example.length + " bytes, " + (samples < 0 ? "refused" : frames + " frames, " + voiced + " voiced") +
			", peeled to " + peeled + " bytes, " + (low < 0 ? "refused" : low_frames + " frames, " + low_voiced + " voiced"));
		if (samples < 0 || !voiced || low < 0 || !low_voiced)
			++failed;
		/* the native analyze peels it to the same bytes and decodes them to the same synthesis, within rounding */
		if (name == "examples/test_4000.voice") {
			const low_samples = new Float32Array(wasm.memory.buffer, wasm.synthesis(), Math.max(low, 0)).slice();
			execFileSync("./analyze", [name, "check.voice", "0", "500"], { stdio: "ignore" });
			execFileSync("./analyze", [name, "check.wav", "0", "500", "0.5", "0", String(rate)], { stdio: "ignore" });
			const native_peeled = readFileSync("check.voice"), native_wav = readFileSync("check.wav");
			unlinkSync("check.voice");
			unlinkSync("check.wav");
			const data = native_wav.indexOf("data") + 8, count = (native_wav.length - data) / 4;
			let worst = count == low_samples.length ? 0 : Infinity;
			for (let i = 0; worst < Infinity && i < count; ++i)
				worst = Math.max(worst, Math.abs(native_wav.readFloatLE(data + 4 * i) - low_samples[i]));
			const same = native_peeled.length == peeled && native_peeled.every((v, i) => v == example[i]);
			console.log("native peeled: " + native_peeled.length + " bytes, " + (same ? "the same" : "other bytes") + ", decoded " + count + " samples, off by at most " + worst.toExponential(1));
			if (!same || !(worst < 1e-3))
				++failed;
		}
	}
	/* and the voice the native analyze coded */
	new Uint8Array(wasm.memory.buffer, wasm.coded(), native_coded.length).set(native_coded);
	const native_decoded = wasm.decode(native_coded.length);
	console.log("native coded: " + native_coded.length + " bytes, " + (native_decoded < 0 ? "refused" : "decoded"));
	if (native_decoded < 0 || native_coded.length > 1000 * length / rate / 8)
		++failed;
	new Uint8Array(wasm.memory.buffer, wasm.coded(), 4).set([0x52, 0x49, 0x46, 0x46]);
	const wrong = wasm.decode(4);
	console.log("decoded: " + bytes + " bytes, " + (same ? "same synthesis" : "different synthesis") + ", " + (wrong < 0 ? "RIFF refused" : "RIFF decoded"));
	if (!same || wrong >= 0)
		++failed;
}

if (failed) {
	console.log("check failed");
	process.exit(1);
}
console.log("check passed");

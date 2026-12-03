/*
Lossy coding of the voice: voicing, pitch and the smooth envelope, whose wavelet coefficients are coded in bit planes

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#pragma once

#include "voice.hh"
#include "cdf97.hh"
#include "bits.hh"
#include "exp.hh"

template <typename value, typename cmplx, int rate>
struct Codec
{
	typedef Voice<value, cmplx, rate> voice_type;
	static const int hop = voice_type::hop;
	static const int bands = voice_type::bands;
	static const int frames_max = voice_type::frames_max;
	static const int coefs_max = frames_max * bands;
	// the wavelet halves the frames and the bands while there are at least twice this many of them
	static const int length_min = 4;
	// the pitch in steps of an eighth of a semitone above f0_min
	static const int pitch_steps = 96;
	static const int bytes_max = 1 << 20;
	uint8_t data[bytes_max];
	value temp[coefs_max], line[frames_max];
	// the coefficients in the order they are coded, their position in the envelope and their weight
	int coef[coefs_max], order[coefs_max];
	value weight[coefs_max];
	// where each subband starts in that order
	int start[64];
	int subbands;

	// the levels of the wavelet over n samples, and for each sample at which level it became highpass, zero for the lowpass
	static int levels(int *level, int n)
	{
		for (int i = 0; i < n; ++i)
			level[i] = 0;
		int count = 0;
		for (int m = n; m >= 2 * length_min; m = (m + 1) / 2) {
			++count;
			for (int i = (m + 1) / 2; i < m; ++i)
				level[i] = count;
		}
		return count;
	}
	// the subbands from coarse to fine, each in the order of its frames: first the lowpass in time and frequency,
	// then by the sum of how far each is from it
	void arrange(int frames)
	{
		int *time = coef, freq[bands];
		int tl = levels(time, frames), fl = levels(freq, bands);
		auto far = [](int level, int count) { return level ? count + 1 - level : 0; };
		int pos = 0;
		subbands = 0;
		for (int sum = 0; sum <= tl + fl; ++sum) {
			for (int ft = 0; ft <= tl && ft <= sum; ++ft) {
				int ff = sum - ft;
				if (ff > fl)
					continue;
				start[subbands++] = pos;
				for (int t = 0; t < frames; ++t) {
					if (far(time[t], tl) != ft)
						continue;
					for (int b = 0; b < bands; ++b) {
						if (far(freq[b], fl) != ff)
							continue;
						order[pos] = t * bands + b;
						// the finest changes over time are heard the least
						weight[pos] = ft == tl && tl ? 2 : ft == tl - 1 && tl > 1 ? value(1.41421356237309504880) : 1;
						++pos;
					}
				}
			}
		}
		start[subbands] = pos;
	}
	// the wavelet over the frames of each band, then over the bands of each frame
	void forward(value *env, int frames)
	{
		for (int b = 0; b < bands; ++b) {
			for (int n = frames; n >= 2 * length_min; n = (n + 1) / 2) {
				cdf97(line, env + b, n, 1, bands);
				for (int t = 0; t < n; ++t)
					env[t * bands + b] = line[t];
			}
		}
		for (int t = 0; t < frames; ++t) {
			value *row = env + t * bands;
			for (int n = bands; n >= 2 * length_min; n = (n + 1) / 2) {
				cdf97(line, row, n, 1, 1);
				for (int b = 0; b < n; ++b)
					row[b] = line[b];
			}
		}
	}
	void inverse(value *env, int frames)
	{
		int sizes[32], count;
		for (int t = 0; t < frames; ++t) {
			value *row = env + t * bands;
			count = 0;
			for (int n = bands; n >= 2 * length_min; n = (n + 1) / 2)
				sizes[count++] = n;
			while (count--) {
				icdf97(line, row, sizes[count], 1, 1);
				for (int b = 0; b < sizes[count]; ++b)
					row[b] = line[b];
			}
		}
		for (int b = 0; b < bands; ++b) {
			count = 0;
			for (int n = frames; n >= 2 * length_min; n = (n + 1) / 2)
				sizes[count++] = n;
			while (count--) {
				icdf97(line, env + b, sizes[count], 1, bands);
				for (int t = 0; t < sizes[count]; ++t)
					env[t * bands + b] = line[t];
			}
		}
	}
	static const int sgn_mask = 1 << 30, sig_mask = 1 << 29, ref_mask = 1 << 28, mag_mask = ref_mask - 1;
	// one bit plane of a subband: first whether each coefficient not yet significant becomes so, with its sign
	// when it does, then the next bit of those that were significant before this plane
	static int encode_plane(RLEWriter *rle, int *val, int num, int plane)
	{
		int bit_mask = 1 << plane;
		for (int i = 0; i < num; ++i) {
			if (!(val[i] & ref_mask)) {
				int bit = val[i] & bit_mask;
				if (rle->put(bit))
					return -1;
				if (bit) {
					if (rle->put_bit(val[i] & sgn_mask))
						return -1;
					val[i] |= sig_mask;
				}
			}
		}
		for (int i = 0; i < num; ++i) {
			if (val[i] & ref_mask) {
				if (rle->put_bit(val[i] & bit_mask))
					return -1;
			} else if (val[i] & sig_mask) {
				val[i] ^= sig_mask | ref_mask;
			}
		}
		return 0;
	}
	static int decode_plane(RLEReader *rle, int *val, int num, int plane)
	{
		for (int i = 0; i < num; ++i) {
			if (!(val[i] & ref_mask)) {
				int bit = rle->get();
				if (bit < 0)
					return bit;
				if (bit) {
					int sgn = rle->get_bit();
					if (sgn < 0)
						return sgn;
					val[i] |= (1 << plane) | (sgn ? sgn_mask : 0) | sig_mask;
				}
			}
		}
		for (int i = 0; i < num; ++i) {
			if (val[i] & ref_mask) {
				int bit = rle->get_bit();
				if (bit < 0)
					return bit;
				val[i] |= bit << plane;
			} else if (val[i] & sig_mask) {
				val[i] ^= sig_mask | ref_mask;
			}
		}
		return 0;
	}
	static int pitch_index(value f0)
	{
		int p = int(pitch_steps * DSP::log2(f0 / voice_type::f0_min) + value(0.5));
		return std::max(p, 0);
	}
	static value pitch_value(int p)
	{
		return voice_type::f0_min * DSP::exp10(value(0.30102999566398119521) * p / pitch_steps);
	}
	// code the voice with the coefficients of the envelope in steps of step dB, into at most capacity bytes,
	// returns the number of bytes, from data()
	int encode(const voice_type &voice, value step, int capacity)
	{
		int frames = voice.frames, coefs = frames * bands;
		capacity = std::min(std::max(capacity, 1), bytes_max);
		BitWriter bits(data, capacity);
		VLIWriter head(&bits);
		int quarter = std::max(int(4 * step + value(0.5)), 1);
		step = value(quarter) / 4;
		head.put(voice.length);
		head.put(quarter);
		// the voicing as alternating runs, starting with an unvoiced one, and the pitch of each voiced run
		// as its first pitch and the changes after it
		VLIWriter runs(&bits), pitch(&bits);
		for (int t = 0; t < frames;) {
			int u = t;
			while (u < frames && voice.pitch[u] <= 0)
				++u;
			runs.put(u - t);
			if (u == frames)
				break;
			int v = u;
			while (v < frames && voice.pitch[v] > 0)
				++v;
			runs.put(v - u - 1);
			int prev = pitch_index(voice.pitch[u]);
			pitch.put(prev);
			for (int i = u + 1; i < v; ++i) {
				int p = pitch_index(voice.pitch[i]);
				pitch.put_signed(p - prev);
				prev = p;
			}
			t = v;
		}
		value mean = 0;
		for (int i = 0; i < coefs; ++i)
			mean += voice.envelope[i];
		int level = int(std::nearbyint(mean / std::max(coefs, 1)));
		head.put_signed(level);
		for (int i = 0; i < coefs; ++i)
			temp[i] = voice.envelope[i] - level;
		forward(temp, frames);
		arrange(frames);
		// a dead zone of a step around zero, the magnitude of the others in steps truncated
		int max = 0;
		for (int i = 0; i < coefs; ++i) {
			value v = temp[order[i]] / (step * weight[i]);
			int mag = std::min(int(std::abs(v)), mag_mask);
			max = std::max(max, mag);
			coef[i] = mag | (v < 0 ? sgn_mask : 0);
		}
		int planes = 0;
		while (max >> planes)
			++planes;
		head.put(planes);
		RLEWriter rle(&head);
		for (int plane = planes - 1; plane >= 0; --plane)
			for (int s = 0; s < subbands; ++s)
				if (encode_plane(&rle, coef + start[s], start[s + 1] - start[s], plane))
					return bits.bytes();
		rle.flush();
		return bits.bytes();
	}
	// the voice from bytes of data(), as much of it as there is: its frames, pitch and envelope, returns false when
	// the head is incomplete
	bool decode(voice_type *voice, int bytes)
	{
		BitReader bits(data, std::min(bytes, bytes_max));
		VLIReader head(&bits);
		int length = head.get(), quarter = head.get();
		if (length < 0 || length > voice_type::audio_max || quarter < 1)
			return false;
		value step = value(quarter) / 4;
		int frames = length ? length / hop + 1 : 0, coefs = frames * bands;
		voice->length = length;
		voice->frames = frames;
		VLIReader runs(&bits), pitch(&bits);
		for (int t = 0; t < frames;) {
			int u = runs.get();
			if (u < 0 || t + u > frames)
				return false;
			for (int i = t; i < t + u; ++i)
				voice->pitch[i] = 0;
			t += u;
			if (t == frames)
				break;
			int v = runs.get();
			if (v < 0 || t + v + 1 > frames)
				return false;
			int p = pitch.get();
			if (p < 0)
				return false;
			voice->pitch[t] = pitch_value(p);
			for (int i = t + 1; i <= t + v; ++i) {
				int d;
				if (!pitch.get_signed(&d))
					return false;
				p += d;
				voice->pitch[i] = pitch_value(p);
			}
			t += v + 1;
		}
		int level, planes = 0;
		if (!head.get_signed(&level) || (planes = head.get()) < 0)
			return false;
		arrange(frames);
		for (int i = 0; i < coefs; ++i)
			coef[i] = 0;
		// how many planes each subband lacks, when the data ends early
		int missing[64];
		for (int s = 0; s < subbands; ++s)
			missing[s] = planes;
		RLEReader rle(&head);
		for (int plane = planes - 1, done = 0; plane >= 0 && !done; --plane) {
			for (int s = 0; s < subbands; ++s) {
				if (decode_plane(&rle, coef + start[s], start[s + 1] - start[s], plane)) {
					done = 1;
					break;
				}
				missing[s] = plane;
			}
		}
		for (int s = 0; s < subbands; ++s) {
			// the middle of what is left unknown, a little less, as the coefficients are more likely smaller
			value bias = value(0.375) * (1 << missing[s]);
			for (int i = start[s]; i < start[s + 1]; ++i) {
				int mag = coef[i] & mag_mask;
				value v = mag ? (mag + bias) * step * weight[i] : 0;
				temp[order[i]] = coef[i] & sgn_mask ? -v : v;
			}
		}
		inverse(temp, frames);
		for (int i = 0; i < coefs; ++i)
			voice->envelope[i] = temp[i] + level;
		return true;
	}
};

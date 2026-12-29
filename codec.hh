/*
Lossy coding of the voice: voicing, pitch, the mix and the smooth envelope, whose coefficients are coded bit by bit, those worth the most first

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#pragma once

#include "voice.hh"
#include "cdf97.hh"
#include "arith.hh"
#include "exp.hh"
#include "unit_circle.hh"

template <typename value, typename cmplx, int rate>
struct Codec
{
	typedef Voice<value, cmplx, rate> voice_type;
	static const int hop = voice_type::hop;
	static const int bands = voice_type::bands;
	static const int frames_max = voice_type::frames_max;
	// the mix of the bands above the lowest, which stays harmonic, of the voiced frames only, one after the other
	static const int mix_width = voice_type::mix_bands - 1;
	// the pitch, the mix and the envelope, one after the other
	static const int coefs_max = frames_max * (1 + mix_width + bands);
	// the wavelet halves the frames while there are at least twice this many of them
	static const int length_min = 4;
	static_assert(bands == 32, "the format has the transform of 32 bands in groups of 2, 2, 4, 8 and 16");
	// the pitch in quarters of a semitone above f0_min, up to f0_max, where the tracker stops, its mean as a whole
	// number of mean_step of them, at most mean_max, as the coefficients have the rest of it anyway
	static const int pitch_steps = 48, mean_step = 8, pitch_mean_max = 19, envelope_mean_max = 50;
	// and the rest in this many per quarter, so the pitch is coded on the scale of the envelope in dB, with its steps
	static constexpr value pitch_scale = 12;
	static_assert(voice_type::f0_min == 50 && voice_type::f0_max == 500, "the format has the pitch from 50 to 500 Hz");
	// the format has the bands and the mix up to 8 kHz, and so only the rates with all of them
	static_assert(voice_type::band_max == 8000, "the format needs a rate of at least 16000 Hz");
	// the envelope in dB, which the encoder clamps to and the decoder refuses to leave
	static constexpr value envelope_min = -300, envelope_max = 100;
	// the step of the envelope in dB: a coarser one only takes fewer planes, as they are cut anyway
	static constexpr value step = 0.25;
	// at most this many bit planes
	static const int planes_max = 28;
	// the postfilter of the decoder expands the envelope around its mean over this many bands to either side
	static const int postfilter_half = 2;
	// the mix in tenths of the power, as a change of a tenth at a share of a half changes the harmonics and the noise
	// by about a dB, so it is coded on the scale of the envelope in dB, with the same steps, and its mean as a whole number
	static constexpr value mix_scale = 10;
	// the share of the noise in each mix band above the lowest against their mean, rising evenly, as a voice is harmonic
	// at the bottom and noisy at the top: the mix is coded against that
	static constexpr value mix_profile[mix_width] = { 0.25, 0.5, 0.75, 1, 1.25, 1.5, 1.75 };
	// and its steps are finer than those of the envelope by this much
	static constexpr value mix_weight = 1.35;
	static const int bytes_max = 1 << 20;
	uint8_t data[bytes_max];
	value temp[coefs_max], line[frames_max];
	// the magnitudes of the coefficients and sgn_mask for the negative ones, where they are in temp, how many of their
	// lowest bits aren't coded yet, and their weight
	int coef[coefs_max];
	uint8_t lacks[coefs_max];
	value weight[coefs_max];
	// the order they are coded in, as where they are in temp
	int order[coefs_max];
	// where each subband starts in that order, and its image
	static const int subbands_max = 128;
	int start[subbands_max + 1], sub_image[subbands_max], subbands;
	// where each image starts in temp, its frames, its bands and what it is of
	enum { of_pitch, of_mix, of_envelope };
	int images, image_start[3], image_frames[3], image_width[3], image_kind[3];
	// at which level over time each frame of an image became highpass, zero for the lowpass, and the frame of the next
	// coarser level it falls into, or -1
	int level[3][frames_max], parent[3][frames_max];
	// an impulse through the inverse wavelet, and the norm of what comes out at each level, the lowpass first
	value impulse[frames_max], response[frames_max], norms[32];
	// the orthonormal DCT-II over the bands of the envelope and over those of the mix, coefficient k of band i of n
	// at k * n + i
	value basis[bands * bands], mix_basis[mix_width * mix_width];

	static void dct_basis(value *m, int n)
	{
		for (int k = 0; k < n; ++k)
			for (int i = 0; i < n; ++i)
				m[k * n + i] = std::sqrt(value(k ? 2 : 1) / n) * DSP::UnitCircle<value>::cos((2 * i + 1) * k % (4 * n), 4 * n);
	}
	Codec()
	{
		dct_basis(basis, bands);
		dct_basis(mix_basis, mix_width);
	}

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
	// the groups of the transform over the bands of the envelope, the coarsest 2 coefficients at zero, then from the finest
	// half at one, a quarter at two and so on, as the levels of the wavelet are, returns the number of groups after
	// the first, none for the mix, whose transform stays in one group, and the pitch, which has a single band
	static int groups(int *group, int W)
	{
		for (int i = 0; i < W; ++i)
			group[i] = 0;
		if (W != bands)
			return 0;
		int count = 0;
		for (int m = W; m >= 4; m /= 2) {
			++count;
			for (int i = m / 2; i < m; ++i)
				group[i] = count;
		}
		return count;
	}
	// the L2 norm of what the inverse wavelet over n samples makes of a coefficient of one at index c
	value norm_at(int n, int c)
	{
		for (int i = 0; i < n; ++i)
			impulse[i] = i == c ? 1 : 0;
		int sizes[32], steps = 0;
			for (int m = n; m >= 2 * length_min; m = (m + 1) / 2)
				sizes[steps++] = m;
		while (steps--) {
			icdf97(response, impulse, sizes[steps], 1, 1);
			for (int i = 0; i < sizes[steps]; ++i)
				impulse[i] = response[i];
		}
		value sum = 0;
		for (int i = 0; i < n; ++i)
			sum += impulse[i] * impulse[i];
		return std::sqrt(sum);
	}
	// of each of the count levels over n samples, the lowpass first, at the coefficient in the middle of the level,
	// as those near the ends differ only a little
	void level_norms(value *norm, const int *level, int n, int count)
	{
		for (int l = 0; l <= count; ++l) {
			int lo = n, hi = 0;
			for (int i = 0; i < n; ++i) {
				if (level[i] == l) {
					lo = std::min(lo, i);
					hi = std::max(hi, i);
				}
			}
			norm[l] = norm_at(n, (lo + hi) / 2);
		}
	}
	// the subbands of an image of frames by W at temp + offset after those arranged before, from coarse to fine, each
	// in the order of its frames: first the lowpass in time with the coarsest group of the transform over the bands,
	// then by the sum of how far each is from it
	void arrange(int frames, int W, int offset, int kind)
	{
		if (!images)
			subbands = start[0] = 0;
		int g = images++;
		image_start[g] = offset;
		image_frames[g] = frames;
		image_width[g] = W;
		image_kind[g] = kind;
		int pos = start[subbands];
		int *time = level[g], group[bands];
		int tl = levels(time, frames), fl = groups(group, W);
		for (int t = 0; t < frames; ++t)
			parent[g][t] = -1;
		for (int n = frames, l = 1; l < tl; ++l) {
			int half = (n + 1) / 2, quarter = (half + 1) / 2;
			for (int t = half; t < n; ++t)
				parent[g][t] = std::min(quarter + (t - half) / 2, half - 1);
			n = half;
		}
		// so a step of each subband is as large after the inverse wavelet as any other: the bit planes of all of them
		// weigh the same, which the wavelet doesn't keep by itself, at about 0.8 to 1.3, and the transform does
		level_norms(norms, time, frames, tl);
		for (int t = 0; t < frames; ++t) {
			// the finest changes over time are heard the least
			value w = time[t] == 1 ? 2 : time[t] == 2 ? value(1.41421356237309504880) : 1;
			if (kind == of_mix)
				w /= mix_weight;
			for (int b = 0; b < W; ++b)
				weight[offset + t * W + b] = w / norms[time[t]];
		}
		auto far = [](int level, int count) { return level ? count + 1 - level : 0; };
		for (int sum = 0; sum <= tl + fl; ++sum) {
			for (int ft = 0; ft <= tl && ft <= sum; ++ft) {
				int ff = sum - ft;
				if (ff > fl)
					continue;
				start[subbands] = pos;
				sub_image[subbands++] = g;
				for (int t = 0; t < frames; ++t) {
					if (far(time[t], tl) != ft)
						continue;
					for (int b = 0; b < W; ++b)
						if (far(group[b], fl) == ff)
							order[pos++] = offset + t * W + b;
				}
			}
		}
		start[subbands] = pos;
	}
	// the transform of the n bands of a frame of the envelope or of the mix, or back
	void rotate(value *row, int n, bool back)
	{
		const value *m = n == bands ? basis : mix_basis;
		value out[bands];
		for (int k = 0; k < n; ++k) {
			value sum = 0;
			for (int i = 0; i < n; ++i)
				sum += (back ? m[i * n + k] : m[k * n + i]) * row[i];
			out[k] = sum;
		}
		for (int k = 0; k < n; ++k)
			row[k] = out[k];
	}
	// the wavelet over the frames of each of the W bands, then the transform over the bands of each frame of the envelope
	// and of the mix
	void forward(value *img, int frames, int W)
	{
		for (int b = 0; b < W; ++b) {
			for (int n = frames; n >= 2 * length_min; n = (n + 1) / 2) {
				cdf97(line, img + b, n, 1, W);
				for (int t = 0; t < n; ++t)
					img[t * W + b] = line[t];
			}
		}
		if (W == bands || W == mix_width)
			for (int t = 0; t < frames; ++t)
				rotate(img + t * W, W, false);
	}
	void inverse(value *img, int frames, int W)
	{
		if (W == bands || W == mix_width)
			for (int t = 0; t < frames; ++t)
				rotate(img + t * W, W, true);
		int sizes[32], count;
		for (int b = 0; b < W; ++b) {
			count = 0;
			for (int n = frames; n >= 2 * length_min; n = (n + 1) / 2)
				sizes[count++] = n;
			while (count--) {
				icdf97(line, img + b, sizes[count], 1, W);
				for (int t = 0; t < sizes[count]; ++t)
					img[t * W + b] = line[t];
			}
		}
	}
	static const int sgn_mask = 1 << 30, mag_mask = (1 << planes_max) - 1;
	// the contexts of the arithmetic coder: nothing here is measured on voices, which a coder for all of them shouldn't
	// favour some of. It starts from simple rules, the same for everybody, and learns the voice it codes on the way
	ACContext sig_ctx[720], sign_ctx[24], turn_ctx[32], ref_ctx[12], run_ctx[64], end_ctx[4], first_ctx;
	// how much larger the coefficients of each image are than the rules have it, at each level over time and in each band,
	// in half planes of bits, with grown_bits after the binary point
	static constexpr int grown_bits = 21, grown_max = 40 << grown_bits;
	int level_grown[3][8], band_grown[3][bands];
	// and those of the envelope for each group of bands where the voicing changes, by how much
	int turn_grown[7][4];
	int8_t rules[3][8][bands];
	void init_contexts()
	{
		for (int g = 0; g < 3; ++g)
			for (int l = 0; l < 8; ++l)
				for (int b = 0; b < bands; ++b)
					rules[g][l][b] = rule(g, l, b);
		// the probability in 1/65536 that a coefficient stays insignificant, 1 - 1 / (1 + exp(2^(e / 2))) for e from -12
		// on: that of the next bit of magnitudes that fall off exponentially, by the plane against their size in half planes
		static const uint16_t odds[28] = {
			33024, 33130, 33280, 33492, 33792, 34215, 34813,
			35657, 36843, 38501, 40793, 43893, 47911, 52719,
			57724, 61879, 64357, 65308, 65514, 65535, 65535,
			65535, 65535, 65535, 65535, 65535, 65535, 65535,
		};
		// and what is known of the neighbours makes that size as many half planes larger
		for (int i = 0; i < 720; ++i)
			sig_ctx[i].init(odds[i % 120 / 5 - i % 5 + 4]);
		// signs are even, and the next bit of a magnitude is a little more often zero
		for (int i = 0; i < 24; ++i)
			sign_ctx[i].init(32768);
		// which way the envelope goes where the voicing changes is quickly learned
		for (int i = 0; i < 32; ++i)
			turn_ctx[i].init(32768, 4);
		for (int i = 0; i < 12; ++i)
			ref_ctx[i].init(36045);
		// the longer a run, the longer it goes on: it ends after n frames with a probability of 1 / (n + 8)
		for (int i = 0; i < 64; ++i) {
			int n = i % 32, length = n < 16 ? n : n < 20 ? 4 * n - 48 : n < 24 ? 8 * n - 128 : 32 * n - 704;
			run_ctx[i].init(65536 - 65536 / (length + 8));
		}
		for (int i = 0; i < 4; ++i)
			end_ctx[i].init(60948);
		first_ctx.init(32768);
		for (int g = 0; g < 3; ++g) {
			for (int l = 0; l < 8; ++l)
				level_grown[g][l] = 0;
			for (int b = 0; b < bands; ++b)
				band_grown[g][b] = 0;
		}
		for (int b = 0; b < 7; ++b)
			for (int i = 0; i < 4; ++i)
				turn_grown[b][i] = 0;
	}
	// what the coefficients of an image are taken to be large at first, in half planes: three more for each coarser level
	// over time up to the sixth, and in the transforms less the finer they are over the bands, by the square of 1 + band
	static int rule(int kind, int level, int band)
	{
		int fall = 0;
		// the logarithm of (1 + band)^2, rounded, by the square root of two in 1/128
		for (int square = (1 + band) * (1 + band) * 181 / 128; square > 1; square /= 2)
			++fall;
		return (kind == of_pitch ? 10 : kind == of_mix ? -2 : 8) + 3 * std::min(level, 5) - fall;
	}
	static void grow(int *grown, int amount)
	{
		*grown = std::min(std::max(*grown + amount, -grown_max), grown_max);
	}
	// the context of whether a run of voiced or unvoiced frames ends after length frames, finer for the short ones
	ACContext *run_context(bool voiced, int length)
	{
		int i = length < 16 ? length : length < 32 ? 12 + length / 4 : length < 64 ? 16 + length / 8 : std::min(22 + length / 32, 31);
		return run_ctx + 32 * voiced + i;
	}
	// and whether the voice ends after that run
	ACContext *end_context(bool voiced, int length)
	{
		return end_ctx + voiced + 2 * (length >= 30);
	}
	// the bits a number from 0 to max takes, as the fields of the head whose limits the format knows take that many,
	// each as likely, where an Elias gamma code took 10 to 30 bits more of the head
	static constexpr int bits_for(int max)
	{
		return max ? 1 + bits_for(max >> 1) : 0;
	}
	static int put_fixed(ACWriter *ac, int val, int max)
	{
		for (int i = bits_for(max) - 1; i >= 0; --i)
			if (ac->put_raw((val >> i) & 1))
				return -1;
		return 0;
	}
	// the number, or -1 when the data ends or it is above max
	static int get_fixed(ACReader *ac, int max)
	{
		int val = 0;
		for (int i = bits_for(max) - 1; i >= 0; --i) {
			int bit = ac->get_raw();
			if (bit < 0)
				return -1;
			val = (val << 1) | bit;
		}
		return val > max ? -1 : val;
	}
	// what is known of the coefficient at i: zero when it is insignificant so far, one when it only just became
	// significant, in plane or below, and two when it is larger
	int known(int i, int plane) const
	{
		int mag = (coef[i] & mag_mask) >> lacks[i];
		return !mag ? 0 : mag > 1 || lacks[i] > plane ? 2 : 1;
	}
	// zero when insignificant so far, else one when positive and two when negative
	int known_sign(int i) const
	{
		return !((coef[i] & mag_mask) >> lacks[i]) ? 0 : coef[i] & sgn_mask ? 2 : 1;
	}
	// what codes a coefficient: its image, its place there, the frames next to it at the same level, if any, and its
	// contexts for whether it becomes significant and for its sign
	struct Place
	{
		int at, width, kind, level, band, before, after, up, size, change, wait, sig, sign;
	};
	Place place(int g, int at) const
	{
		Place p;
		int i = at - image_start[g], kind = image_kind[g], W = image_width[g], t = i / W, l = level[g][t];
		p.at = at;
		p.width = W;
		p.band = i % W;
		p.before = t && level[g][t - 1] == l ? at - W : -1;
		p.after = t + 1 < image_frames[g] && level[g][t + 1] == l ? at + W : -1;
		p.up = parent[g][t] < 0 ? -1 : image_start[g] + parent[g][t] * W + p.band;
		p.kind = kind;
		p.level = l ? std::min(l, 7) - 1 : 7;
		p.size = rules[kind][p.level][p.band];
		p.change = kind == of_envelope ? changes[t] : 0;
		p.wait = kind == of_envelope ? waits[t] : 0;
		p.sig = 120 * (2 * kind + !l);
		p.sign = 4 * (2 * kind + !l);
		return p;
	}
	// the context of whether a coefficient becomes significant in plane: how much that is against how large those at its
	// place are, as far as the voice has shown it, and what is known of those next to it in time and frequency and of the one above it at the coarser level
	ACContext *significance(const Place &p, int plane)
	{
		int sum = 0;
		if (p.before >= 0)
			sum += 2 * known(p.before, plane);
		if (p.after >= 0)
			sum += 2 * known(p.after, plane);
		if (p.band)
			sum += known(p.at - 1, plane);
		if (p.band + 1 < p.width)
			sum += known(p.at + 1, plane);
		if (p.up >= 0)
			sum += known(p.up, plane);
		int around = !sum ? 0 : sum < 2 ? 1 : sum < 4 ? 2 : sum < 6 ? 3 : 4;
		int grown = level_grown[p.kind][p.level] + band_grown[p.kind][p.band];
		// half of a half plane more for each step of change to begin with
		if (p.kind == of_envelope)
			grown += turn_grown[turn_group(p.band)][std::abs(p.change)] + std::abs(p.change) * (1 << (grown_bits - 1));
		int far = ((2 * plane - p.size + 8) * (1 << grown_bits) - grown + (1 << (grown_bits - 1))) >> grown_bits;
		return sig_ctx + p.sig + 5 * std::min(std::max(far, 0), 23) + around;
	}
	// the probability in 1/65536 that a bit is one
	static int chance(const ACContext *ctx)
	{
		return 65536 - (ctx->prob() >> (ACContext::bits - 16));
	}
	// after each bit that tells whether a coefficient became significant, the coefficients of its level and band, and by
	// half as much of those next to them, are taken to be as much larger or smaller as the bit was a surprise
	void learn(const Place &p, int bit, int chance)
	{
		int surprise = (bit ? 65536 : 0) - chance;
		int *levels = level_grown[p.kind], *across = band_grown[p.kind];
		grow(levels + p.level, 12 * surprise);
		if (p.level)
			grow(levels + p.level - 1, 6 * surprise);
		if (p.level < 7)
			grow(levels + p.level + 1, 6 * surprise);
		grow(across + p.band, 2 * surprise);
		if (p.band)
			grow(across + p.band - 1, surprise);
		if (p.band + 1 < p.width)
			grow(across + p.band + 1, surprise);
		if (p.kind == of_envelope)
			grow(turn_grown[turn_group(p.band)] + std::abs(p.change), 6 * surprise);
	}
	static int turn_group(int band)
	{
		return band < 4 ? band : band < 8 ? 4 : band < 16 ? 5 : 6;
	}
	// how much the voicing changes where each frame of the envelope after the wavelet is, in steps from -3 to 3: where
	// a voice starts or stops, its envelope changes as well, and the reader knows the voicing before. For the highpass,
	// the share of voiced frames in a window of the length of the level against that in those to both sides, for the
	// lowpass against that of the whole voice, all in whole numbers
	int8_t changes[frames_max];
	int voiced_before[frames_max + 1];
	// the voiced frames from lo on before hi, as if the first and the last frame went on forever
	int voiced_within(int lo, int hi, int frames) const
	{
		int first = voiced_before[1], last = voiced_before[frames] - voiced_before[frames - 1];
		int in_lo = std::min(std::max(lo, 0), frames), in_hi = std::min(std::max(hi, 0), frames);
		return voiced_before[in_hi] - voiced_before[in_lo] + first * (std::min(hi, 0) - std::min(lo, 0)) + last * (std::max(hi, frames) - std::max(lo, frames));
	}
	// where the coefficient at t of n frames is among them before the wavelet, and how many of them its level spans
	static int center(int t, int l, int n, int *span)
	{
		int depth = l, half = n;
		if (!l)
			for (int m = n; m >= 2 * length_min; m = (m + 1) / 2)
				++depth;
		*span = 1 << depth;
		if (!l)
			return t * *span;
		for (int i = 0; i < l; ++i)
			half = (half + 1) / 2;
		return *span / 2 * (2 * (t - half) + 1);
	}
	// from the voicing of the voice, for the image arranged last
	void find_changes(const voice_type &voice)
	{
		int frames = voice.frames;
		voiced_before[0] = 0;
		for (int t = 0; t < frames; ++t)
			voiced_before[t + 1] = voiced_before[t] + (voice.pitch[t] > 0);
		for (int t = 0; t < frames; ++t) {
			int span, l = level[images - 1][t], c = center(t, l, frames, &span), change;
			if (l) {
				int w = span / 2, lo = c - w / 2;
				change = 64 * (2 * voiced_within(lo, lo + w, frames) - voiced_within(lo - w, lo, frames) - voiced_within(lo + w, lo + 2 * w, frames)) / span;
			} else {
				change = 64 * voiced_within(c - span / 2, c + span / 2, frames) / span - 64 * voiced_before[frames] / frames;
			}
			int size = std::abs(change), steps = size < 8 ? 0 : size < 16 ? 1 : size < 32 ? 2 : 3;
			changes[t] = change < 0 ? -steps : steps;
		}
	}
	// how many turns later the bits of each frame of the envelope after the wavelet come: those of pauses, all frames
	// further than 20 from any voiced one, a whole plane, those up to 10 from one none, so fricatives and stops keep
	// theirs, and those between in proportion, and across the span of a coefficient the mean of that
	uint8_t waits[frames_max];
	int away[frames_max + 1];
	void find_waits(const voice_type &voice)
	{
		const int near = 10, far = 20;
		int frames = voice.frames;
		for (int t = 0, last = -far; t < frames; ++t) {
			if (voice.pitch[t] > 0)
				last = t;
			away[t] = t - last;
		}
		for (int t = frames - 1, next = frames + far; t >= 0; --t) {
			if (voice.pitch[t] > 0)
				next = t;
			away[t] = std::min(std::max(std::min(away[t], next - t) - near, 0), far - near);
		}
		// their sums before each frame
		for (int t = 0, sum = 0; t <= frames; ++t) {
			int here = t < frames ? away[t] : 0;
			away[t] = sum;
			sum += here;
		}
		for (int t = 0; t < frames; ++t) {
			int span, c = center(t, level[images - 1][t], frames, &span);
			int lo = std::min(std::max(c - span, 0), frames - 1), hi = std::min(std::max(c + span + 1, lo + 1), frames);
			int whole = (far - near) * (hi - lo);
			waits[t] = (turns * (away[hi] - away[lo]) + whole / 2) / whole;
		}
	}
	// the context of whether the sign differs from that of the change of the voicing, if there is one, for the coarse
	// bands of the envelope, else from that of the one before, or after when there is none before, and
	// whether that is negative, or none when neither is known
	ACContext *sign(const Place &p, int *negative)
	{
		if (p.change && p.band < 8) {
			*negative = p.change < 0;
			return turn_ctx + 4 * p.band + std::abs(p.change);
		}
		int a = p.before >= 0 ? known_sign(p.before) : 0, b = p.after >= 0 ? known_sign(p.after) : 0;
		*negative = (a ? a : b) == 2;
		return !a && !b ? nullptr : sign_ctx + p.sign + (a && b ? (a == b ? 2 : 3) : a ? 0 : 1);
	}
	ACContext *refinement(int g, int mag)
	{
		return ref_ctx + 4 * image_kind[g] + std::min(mag, 4) - 1;
	}
	// what a bit is worth is how much closer it brings the voice, on average, for each bit it takes: in plane, for one
	// that tells whether a coefficient becomes significant, with the probability p that it does and so also needs its
	// sign, about 4^plane * 2 * p / (H(p) + p), and for one that refines a coefficient about 4^plane / 5.
	// All coefficients get their next bits as long as those are worth more than a threshold, which falls by an eighth
	// of a plane each time, turn in these steps. So the reader knows as well as the writer which bit comes next.
	static const int turns = 8;
	// whether the next bit of a coefficient that is still insignificant is due at turn, by the least p in 1/65536 at
	// each distance of its plane
	static bool worth(int turn, int plane, int chance)
	{
		static const int least[20] = {
			1, 1, 1, 1, 6, 32, 140, 486, 1378, 3279,
			6698, 11956, 18957, 27133, 35644, 43673, 50654, 56320, 60640, 63706,
		};
		int far = turn - turns * plane + 16;
		return far < 0 || (far < 20 && chance >= least[far]);
	}
	static bool worth_refining(int turn, int plane)
	{
		return turn - turns * plane <= -10;
	}
	// before the first turn, none of the bits below planes is due, and after the last all are coded
	static int first_turn(int planes)
	{
		return turns * planes - 5;
	}
	static const int last_turn = -17 - turns;
	// the pitch in Hz in quarters of a semitone above f0_min and back, within those of f0_min and f0_max
	static value pitch_quarters(value f0)
	{
		value top = pitch_steps * DSP::log2(value(voice_type::f0_max) / voice_type::f0_min);
		return std::min(std::max(pitch_steps * DSP::log2(f0 / voice_type::f0_min), value(0)), top);
	}
	static value pitch_hertz(value q)
	{
		// 160 is a little above f0_max, and a broken voice could have any
		q = std::min(std::max(q, value(0)), value(160));
		value f0 = voice_type::f0_min * DSP::exp10(value(0.30102999566398119521) * q / pitch_steps);
		return std::min(std::max(f0, value(voice_type::f0_min)), value(voice_type::f0_max));
	}
	// the coefficients of the images arranged, in steps of step: a dead zone of a step around zero, the magnitude of the
	// others in steps truncated, bit by bit from the most significant down, those worth the most first, whatever they
	// belong to, so where the data ends decides for the pitch, the mix and the envelope alike, returns false when full
	bool encode_images(ACWriter *ac)
	{
		int max = 0;
		for (int g = 0; g < images; ++g)
			forward(temp + image_start[g], image_frames[g], image_width[g]);
		for (int i = 0; i < start[subbands]; ++i) {
			value v = temp[i] / (step * weight[i]);
			int mag = std::min(int(std::abs(v)), mag_mask);
			max = std::max(max, mag);
			coef[i] = mag | (v < 0 ? sgn_mask : 0);
		}
		int planes = 0;
		while (max >> planes)
			++planes;
		for (int i = 0; i < start[subbands]; ++i)
			lacks[i] = planes;
		put_fixed(ac, planes, planes_max);
		for (int turn = first_turn(planes); turn >= last_turn; --turn) {
			for (int s = 0; s < subbands; ++s) {
				for (int n = start[s]; n < start[s + 1]; ++n) {
					int i = order[n], mag = coef[i] & mag_mask;
					if (!lacks[i] || turn - turns * (lacks[i] - 1) > 3)
						continue;
					Place p = place(sub_image[s], i);
					while (lacks[i]) {
						int plane = lacks[i] - 1, bit = (mag >> plane) & 1;
						if (mag >> lacks[i]) {
							if (!worth_refining(turn + p.wait, plane))
								break;
							if (ac->put(bit, refinement(sub_image[s], mag >> lacks[i])))
								return false;
						} else {
							ACContext *ctx = significance(p, plane);
							int odds = chance(ctx);
							if (!worth(turn + p.wait, plane, odds))
								break;
							if (ac->put(bit, ctx))
								return false;
							learn(p, bit, odds);
							if (bit) {
								int like, neg = !!(coef[i] & sgn_mask);
								ctx = sign(p, &like);
								if (ctx ? ac->put(neg ^ like, ctx) : ac->put_raw(neg))
									return false;
							}
						}
						--lacks[i];
					}
				}
			}
		}
		return true;
	}
	// the images of encode_images() back into temp, as much of them as there is, returns false when the head is incomplete
	bool decode_images(ACReader *ac)
	{
		int planes = get_fixed(ac, planes_max);
		if (planes < 0)
			return false;
		for (int i = 0; i < start[subbands]; ++i) {
			coef[i] = 0;
			lacks[i] = planes;
		}
		decode_bits(ac, planes);
		// there are as many planes as the largest coefficient has, so data in which none can be that large is what no
		// encoder writes
		bool top = !planes;
		for (int i = 0; i < start[subbands] && !top; ++i)
			top = lacks[i] == planes || (coef[i] & mag_mask) >> (planes - 1);
		if (!top)
			return false;
		for (int i = 0; i < start[subbands]; ++i) {
			// a little less than the middle of what is left unknown, as the coefficients are more likely smaller, the
			// more so the less is known
			int mag = (coef[i] & mag_mask) >> lacks[i];
			value bias = mag == 1 ? 0.4 : mag < 4 ? 0.45 : 0.48;
			value v = mag ? (mag + bias) * (1 << lacks[i]) * step * weight[i] : 0;
			temp[i] = coef[i] & sgn_mask ? -v : v;
		}
		for (int g = 0; g < images; ++g)
			inverse(temp + image_start[g], image_frames[g], image_width[g]);
		return true;
	}
	void decode_bits(ACReader *ac, int planes)
	{
		for (int turn = first_turn(planes); turn >= last_turn; --turn) {
			for (int s = 0; s < subbands; ++s) {
				for (int n = start[s]; n < start[s + 1]; ++n) {
					int i = order[n];
					if (!lacks[i] || turn - turns * (lacks[i] - 1) > 3)
						continue;
					Place p = place(sub_image[s], i);
					while (lacks[i]) {
						int plane = lacks[i] - 1, mag = (coef[i] & mag_mask) >> lacks[i], bit;
						if (mag) {
							if (!worth_refining(turn + p.wait, plane))
								break;
							bit = ac->get(refinement(sub_image[s], mag));
							if (bit < 0)
								return;
						} else {
							ACContext *ctx = significance(p, plane);
							int odds = chance(ctx);
							if (!worth(turn + p.wait, plane, odds))
								break;
							bit = ac->get(ctx);
							if (bit < 0)
								return;
							learn(p, bit, odds);
							if (bit) {
								int like, neg;
								ctx = sign(p, &like);
								neg = ctx ? ac->get(ctx) : ac->get_raw();
								if (neg < 0)
									return;
								if (ctx ? neg ^ like : neg)
									coef[i] |= sgn_mask;
							}
						}
						coef[i] |= bit << plane;
						--lacks[i];
					}
				}
			}
		}
	}
	// the mix in tenths of the power of band b above the lowest at the mean level over them
	static value mix_shape(int level, int b)
	{
		return mix_scale - (mix_scale - level) * mix_profile[b];
	}
	// code the voice into at most capacity bytes,
	// returns the number of bytes, from data()
	int encode(const voice_type &voice, int capacity)
	{
		int frames = voice.frames, coefs = frames * bands;
		capacity = std::min(std::max(capacity, 1), bytes_max);
		ACWriter ac(data, capacity);
		init_contexts();
		if (!frames)
			return 0;
		// the voicing as alternating runs, whether the first is voiced, then for each frame of a run whether it is the
		// last, and after each run whether it was the last, so the runs give the number of frames of 10 ms, which mean
		// the same at every rate, so the voice decodes at any of them
		int voiced = 0;
		ac.put(voice.pitch[0] > 0, &first_ctx);
		for (int t = 0, end; t < frames; t = end) {
			bool state = voice.pitch[t] > 0;
			for (end = t; end < frames && (voice.pitch[end] > 0) == state; ++end);
			for (int i = 1; i <= end - t; ++i)
				ac.put(i == end - t, run_context(state, i));
			ac.put(end == frames, end_context(state, end - t));
			voiced += state ? end - t : 0;
		}
		// the pitch of all frames and the mix of the voiced frames, one after the other, as images of their own minus
		// their means: the pitch in quarters of a semitone on the scale of pitch_scale, the mix on that of mix_scale
		value *pit = temp, *mix = temp + frames;
		int mixes = voiced * mix_width;
		images = 0;
		if (voiced) {
			value pitch_mean = 0, mix_mean = 0;
			// the unvoiced frames get the pitch on a line from the voiced frame before to the one after, as the
			// decoder ignores it there, so the image has no jumps for the wavelet where a voiced run ends
			for (int t = 0, prev = -1; t <= frames; ++t) {
				if (t < frames && voice.pitch[t] <= 0)
					continue;
				value b = t < frames ? pitch_quarters(voice.pitch[t]) : prev >= 0 ? pit[prev] : 0;
				value a = prev >= 0 ? pit[prev] : b;
				for (int i = prev + 1; i < t; ++i)
					pit[i] = a + (b - a) * (i - prev) / (t - prev);
				if (t < frames) {
					pit[t] = b;
					pitch_mean += b;
				}
				prev = t;
			}
			for (int t = 0, n = 0; t < frames; ++t) {
				if (voice.pitch[t] <= 0)
					continue;
				for (int b = 0; b < mix_width; ++b)
					mix_mean += mix[n * mix_width + b] = mix_scale * voice.mix[t * voice_type::mix_bands + 1 + b];
				++n;
			}
			int pitch_level = std::min(std::max(int(std::nearbyint(pitch_mean / (voiced * mean_step))), 0), pitch_mean_max);
			int mix_level = std::min(std::max(int(std::nearbyint(mix_mean / mixes)), 0), int(mix_scale));
			put_fixed(&ac, pitch_level, pitch_mean_max);
			pitch_level *= mean_step;
			put_fixed(&ac, mix_level, int(mix_scale));
			for (int i = 0; i < frames; ++i)
				pit[i] = pitch_scale * (pit[i] - pitch_level);
			for (int i = 0; i < mixes; ++i)
				mix[i] -= mix_shape(mix_level, i % mix_width);
			arrange(frames, 1, 0, of_pitch);
			arrange(voiced, mix_width, frames, of_mix);
		}
		// then the envelope, minus its mean
		value *env = mix + mixes, mean = 0;
		for (int i = 0; i < coefs; ++i)
			mean += env[i] = std::min(std::max(voice.envelope[i], envelope_min), envelope_max);
		// its mean as a whole number of mean_step dB above envelope_min
		int level = std::min(std::max(int(std::nearbyint((mean / coefs - envelope_min) / mean_step)), 0), envelope_mean_max);
		put_fixed(&ac, level, envelope_mean_max);
		level = level * mean_step + int(envelope_min);
		for (int i = 0; i < coefs; ++i)
			env[i] -= level;
		arrange(frames, bands, (voiced ? frames : 0) + mixes, of_envelope);
		find_changes(voice);
		find_waits(voice);
		if (encode_images(&ac))
			ac.flush();
		return ac.cnt;
	}
	// the voice from bytes of data(), as much of it as there is: its frames, pitch, mix and envelope, returns false
	// when the head is incomplete
	bool decode(voice_type *voice, int bytes)
	{
		ACReader ac(data, std::min(bytes, bytes_max));
		init_contexts();
		// voiced frames are marked for now, and get their pitch from the image, the runs up to frames_max
		int frames = 0, voiced = 0, state = ac.get(&first_ctx), end = 0;
		if (state < 0)
			return false;
		for (; !end; state = !state) {
			int length = 0;
			for (int last = 0; !last;) {
				last = ac.get(run_context(state, ++length));
				if (last < 0 || frames >= frames_max)
					return false;
				voice->pitch[frames++] = state;
			}
			voiced += state ? length : 0;
			end = ac.get(end_context(state, length));
			if (end < 0)
				return false;
		}
		// as long as the last frame reaches, up to the sample before the center of the next
		int length = std::min(frames * hop - 1, int(voice_type::audio_max)), coefs = frames * bands;
		voice->length = length;
		voice->frames = frames;
		int mixes = voiced * mix_width, pitch_level = 0, mix_level = 0, level;
		images = 0;
		if (voiced) {
			pitch_level = get_fixed(&ac, pitch_mean_max);
			mix_level = pitch_level < 0 ? -1 : get_fixed(&ac, int(mix_scale));
			if (mix_level < 0)
				return false;
			pitch_level *= mean_step;
			arrange(frames, 1, 0, of_pitch);
			arrange(voiced, mix_width, frames, of_mix);
		}
		level = get_fixed(&ac, envelope_mean_max);
		if (level < 0)
			return false;
		level = level * mean_step + int(envelope_min);
		arrange(frames, bands, (voiced ? frames : 0) + mixes, of_envelope);
		find_changes(*voice);
		find_waits(*voice);
		if (!decode_images(&ac))
			return false;
		const value *pit = temp, *mix = temp + (voiced ? frames : 0);
		for (int i = 0; i < frames * voice_type::mix_bands; ++i)
			voice->mix[i] = 0;
		for (int t = 0, n = 0; t < frames; ++t) {
			if (voice->pitch[t] <= 0)
				continue;
			voice->pitch[t] = pitch_hertz(pit[t] / pitch_scale + pitch_level);
			value *m = voice->mix + t * voice_type::mix_bands;
			m[0] = 1;
			for (int b = 0; b < mix_width; ++b) {
				value share = (mix[n * mix_width + b] + mix_shape(mix_level, b)) / mix_scale;
				m[1 + b] = std::min(std::max(share, value(0)), value(1));
			}
			++n;
		}
		const value *env = mix + mixes;
		for (int i = 0; i < coefs; ++i)
			voice->envelope[i] = std::min(std::max(env[i] + level, envelope_min), envelope_max);
		postfilter(voice, postfilter_gain(value(bytes < bytes_max ? bytes : bytes_max) * 8 * 100 / frames));
		return true;
	}
	// the gain of the postfilter for the bits per second the decoder got: the fewer, the flatter the decoded formants
	static value postfilter_gain(value bitrate)
	{
		if (bitrate <= 500)
			return value(1.75);
		if (bitrate <= 1200)
			return value(1.75) - value(0.55) * (bitrate - 500) / 700;
		if (bitrate <= 2400)
			return value(1.2) - value(0.2) * (bitrate - 1200) / 1200;
		return 1;
	}
	// the envelope of each frame in dB expanded by gain around its mean over postfilter_half bands to either side,
	// against the formants the dead zone and the bias of what the decoder lacks flatten
	void postfilter(voice_type *voice, value gain)
	{
		if (gain <= 1)
			return;
		for (int t = 0; t < voice->frames; ++t) {
			value *e = voice->envelope + t * bands, smooth[bands];
			for (int b = 0; b < bands; ++b) {
				int lo = std::max(b - postfilter_half, 0), hi = std::min(b + postfilter_half, bands - 1);
				value sum = 0;
				for (int i = lo; i <= hi; ++i)
					sum += e[i];
				smooth[b] = sum / (hi - lo + 1);
			}
			for (int b = 0; b < bands; ++b)
				e[b] = std::min(std::max(smooth[b] + gain * (e[b] - smooth[b]), envelope_min), envelope_max);
		}
	}
};

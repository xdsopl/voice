/*
Lossy coding of the voice: voicing, pitch, the mix and the smooth envelope, whose wavelet coefficients are coded in bit planes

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
	// the mix of the bands above the lowest, which stays harmonic, of the voiced frames only, one after the other
	static const int mix_width = voice_type::mix_bands - 1;
	// the mix and the envelope, one after the other
	static const int coefs_max = frames_max * (mix_width + bands);
	// the wavelet halves the frames and the bands while there are at least twice this many of them
	static const int length_min = 4;
	// the pitch in steps of a quarter of a semitone above f0_min, off by up to 12.5 cents,
	// up to the step of f0_max, 497.6 Hz, where the tracker stops
	static const int pitch_steps = 48, pitch_max = 159;
	static_assert(voice_type::f0_min == 50 && voice_type::f0_max == 500, "the format has the pitch from 50 to 500 Hz");
	// the format has the bands and the mix up to 8 kHz, and so only the rates with all of them
	static_assert(voice_type::band_max == 8000, "the format needs a rate of at least 16000 Hz");
	// the envelope in dB, which the encoder clamps to and the decoder refuses to leave
	static constexpr value envelope_min = -300, envelope_max = 100;
	// at most this many quarters of a dB as the step of the envelope
	static const int quarter_max = 400;
	// the mix in tenths of the power, as a change of a tenth at a share of a half changes the harmonics and the noise
	// by about a dB, so it is coded on the scale of the envelope in dB, with the same steps, and its mean as a whole number
	static constexpr value mix_scale = 10;
	static const int bytes_max = 1 << 20;
	uint8_t data[bytes_max];
	value temp[coefs_max], line[frames_max];
	// the coefficients in the order they are coded, their position in the envelope and their weight
	int coef[coefs_max], order[coefs_max];
	value weight[coefs_max];
	// where each subband starts in that order, how many bands it has and its first context
	static const int subbands_max = 128;
	int start[subbands_max + 1], width[subbands_max], sub_base[subbands_max];
	int subbands, sub_planes[subbands_max];
	// where each image starts in temp, its frames and its bands
	int images, image_start[2], image_frames[2], image_width[2];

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
	// the subbands of an image of frames by W at temp + offset after those arranged before, coded in the contexts from
	// base on, from coarse to fine, each in the order of its frames: first the lowpass in time and frequency, then by the
	// sum of how far each is from it
	void arrange(int frames, int W, int offset, int base)
	{
		if (!images)
			subbands = start[0] = 0;
		image_start[images] = offset;
		image_frames[images] = frames;
		image_width[images] = W;
		++images;
		int pos = start[subbands];
		// the levels over time where the coefficients of this image will go
		int *time = coef + pos, freq[bands];
		int tl = levels(time, frames), fl = levels(freq, W);
		auto far = [](int level, int count) { return level ? count + 1 - level : 0; };
		for (int sum = 0; sum <= tl + fl; ++sum) {
			for (int ft = 0; ft <= tl && ft <= sum; ++ft) {
				int ff = sum - ft;
				if (ff > fl)
					continue;
				start[subbands] = pos;
				width[subbands] = 0;
				sub_base[subbands] = base;
				for (int b = 0; b < W; ++b)
					width[subbands] += far(freq[b], fl) == ff;
				++subbands;
				for (int t = 0; t < frames; ++t) {
					if (far(time[t], tl) != ft)
						continue;
					for (int b = 0; b < W; ++b) {
						if (far(freq[b], fl) != ff)
							continue;
						order[pos] = offset + t * W + b;
						// the finest changes over time are heard the least
						weight[pos] = ft == tl && tl ? 2 : ft == tl - 1 && tl > 1 ? value(1.41421356237309504880) : 1;
						++pos;
					}
				}
			}
		}
		start[subbands] = pos;
	}
	// the wavelet over the frames of each of the W bands, then over the bands of each frame
	void forward(value *img, int frames, int W)
	{
		for (int b = 0; b < W; ++b) {
			for (int n = frames; n >= 2 * length_min; n = (n + 1) / 2) {
				cdf97(line, img + b, n, 1, W);
				for (int t = 0; t < n; ++t)
					img[t * W + b] = line[t];
			}
		}
		for (int t = 0; t < frames; ++t) {
			value *row = img + t * W;
			for (int n = W; n >= 2 * length_min; n = (n + 1) / 2) {
				cdf97(line, row, n, 1, 1);
				for (int b = 0; b < n; ++b)
					row[b] = line[b];
			}
		}
	}
	void inverse(value *img, int frames, int W)
	{
		int sizes[32], count;
		for (int t = 0; t < frames; ++t) {
			value *row = img + t * W;
			count = 0;
			for (int n = W; n >= 2 * length_min; n = (n + 1) / 2)
				sizes[count++] = n;
			while (count--) {
				icdf97(line, row, sizes[count], 1, 1);
				for (int b = 0; b < sizes[count]; ++b)
					row[b] = line[b];
			}
		}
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
	static const int sgn_mask = 1 << 30, sig_mask = 1 << 29, ref_mask = 1 << 28, mag_mask = ref_mask - 1;
	// the contexts of the arithmetic coder
	enum {
		// whether a coefficient becomes significant, by how many of its neighbours before it already are
		sig_ctx = 0,
		// its sign, by the sign of a significant neighbour before it, if any
		sign_ctx = sig_ctx + 3,
		// the bits after it became significant
		ref_ctx = sign_ctx + 5,
		// those of the envelope from zero on, those of the mix from mix_ctx on
		image_contexts = ref_ctx + 1,
		mix_ctx = image_contexts,
		unvoiced_ctx = mix_ctx + image_contexts,
		voiced_ctx = unvoiced_ctx + ACBase::number_contexts,
		// the first pitch of a voiced run against the last of the run before
		first_ctx = voiced_ctx + ACBase::number_contexts,
		// the changes of pitch, by the sign of the change before
		change_ctx = first_ctx + ACBase::signed_contexts,
		head_ctx = change_ctx + 3 * ACBase::signed_contexts,
		level_ctx = head_ctx + ACBase::number_contexts,
		skip_ctx = level_ctx + ACBase::signed_contexts,
		mix_level_ctx = skip_ctx + ACBase::number_contexts,
		contexts = mix_level_ctx + ACBase::signed_contexts
	};
	typedef ACWriter<contexts> ac_writer;
	typedef ACReader<contexts> ac_reader;
	static int significance(const int *val, int i, int w)
	{
		int known = sig_mask | ref_mask;
		int a = i % w && (val[i - 1] & known);
		int b = i >= w && (val[i - w] & known);
		return sig_ctx + a + b;
	}
	static int sign(const int *val, int i, int w)
	{
		int known = sig_mask | ref_mask;
		if (i % w && (val[i - 1] & known))
			return sign_ctx + 1 + !!(val[i - 1] & sgn_mask);
		if (i >= w && (val[i - w] & known))
			return sign_ctx + 3 + !!(val[i - w] & sgn_mask);
		return sign_ctx;
	}
	// one bit plane of a subband with w bands per frame: first whether each coefficient not yet significant becomes
	// so, with its sign when it does, then the next bit of those that were significant before this plane
	static int encode_plane(ac_writer *ac, int *val, int num, int w, int plane, int base)
	{
		int bit_mask = 1 << plane;
		for (int i = 0; i < num; ++i) {
			if (!(val[i] & ref_mask)) {
				int bit = val[i] & bit_mask;
				if (ac->put(bit, base + significance(val, i, w)))
					return -1;
				if (bit) {
					if (ac->put(val[i] & sgn_mask, base + sign(val, i, w)))
						return -1;
					val[i] |= sig_mask;
				}
			}
		}
		for (int i = 0; i < num; ++i) {
			if (val[i] & ref_mask) {
				if (ac->put(val[i] & bit_mask, base + ref_ctx))
					return -1;
			} else if (val[i] & sig_mask) {
				val[i] ^= sig_mask | ref_mask;
			}
		}
		return 0;
	}
	// when the data ends within the plane, cut gets the first coefficient whose bit of the refinement pass is missing
	static int decode_plane(ac_reader *ac, int *val, int num, int w, int plane, int base, int *cut)
	{
		*cut = 0;
		for (int i = 0; i < num; ++i) {
			if (!(val[i] & ref_mask)) {
				int bit = ac->get(base + significance(val, i, w));
				if (bit < 0)
					return bit;
				if (bit) {
					int sgn = ac->get(base + sign(val, i, w));
					if (sgn < 0)
						return sgn;
					val[i] |= (1 << plane) | (sgn ? sgn_mask : 0) | sig_mask;
				}
			}
		}
		for (int i = 0; i < num; ++i) {
			if (val[i] & ref_mask) {
				int bit = ac->get(base + ref_ctx);
				*cut = i;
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
		return std::min(std::max(p, 0), pitch_max);
	}
	static value pitch_value(int p)
	{
		return voice_type::f0_min * DSP::exp10(value(0.30102999566398119521) * p / pitch_steps);
	}
	// the wavelet coefficients of the images arranged, in steps of step: a dead zone of a step around zero, the
	// magnitude of the others in steps truncated, in bit planes from the most significant down, each through all
	// subbands of both images from coarse to fine, so where the bits end decides for the mix and the envelope alike,
	// returns false when out of bits
	bool encode_images(ac_writer *ac, value step)
	{
		for (int g = 0; g < images; ++g)
			forward(temp + image_start[g], image_frames[g], image_width[g]);
		int planes = 0;
		for (int s = 0; s < subbands; ++s) {
			int max = 0;
			for (int i = start[s]; i < start[s + 1]; ++i) {
				value v = temp[order[i]] / (step * weight[i]);
				int mag = std::min(int(std::abs(v)), mag_mask);
				max = std::max(max, mag);
				coef[i] = mag | (v < 0 ? sgn_mask : 0);
			}
			sub_planes[s] = 0;
			while (max >> sub_planes[s])
				++sub_planes[s];
			planes = std::max(planes, sub_planes[s]);
		}
		// the planes of all, then how many fewer each subband has, which it skips
		ac->put_number(planes, head_ctx);
		for (int s = 0; s < subbands; ++s)
			ac->put_number(planes - sub_planes[s], skip_ctx);
		for (int plane = planes - 1; plane >= 0; --plane)
			for (int s = 0; s < subbands; ++s)
				if (plane < sub_planes[s] && encode_plane(ac, coef + start[s], start[s + 1] - start[s], width[s], plane, sub_base[s]))
					return false;
		return true;
	}
	// the images of encode_images() back into temp, as much of them as there is, returns false when the head is incomplete
	bool decode_images(ac_reader *ac, value step)
	{
		int planes = ac->get_number(head_ctx);
		// the magnitudes have the bits below ref_mask
		if (planes < 0 || planes > 28)
			return false;
		for (int i = 0; i < start[subbands]; ++i)
			coef[i] = 0;
		// how many planes each subband lacks, when the data ends early, and where within the subband it ended:
		// in the plane of the cut, those significant before it and from cut on lack one plane more
		int missing[subbands_max], cut_band = -1, cut = 0;
		for (int s = 0; s < subbands; ++s) {
			int skip = ac->get_number(skip_ctx);
			if (skip < 0 || skip > planes)
				return false;
			missing[s] = sub_planes[s] = planes - skip;
		}
		for (int plane = planes - 1, done = 0; plane >= 0 && !done; --plane) {
			for (int s = 0; s < subbands; ++s) {
				if (plane >= sub_planes[s])
					continue;
				missing[s] = plane;
				if (decode_plane(ac, coef + start[s], start[s + 1] - start[s], width[s], plane, sub_base[s], &cut)) {
					cut_band = s;
					done = 1;
					break;
				}
			}
		}
		for (int s = 0; s < subbands; ++s) {
			// the middle of what is left unknown, a little less, as the coefficients are more likely smaller
			value bias = value(0.375) * (1 << missing[s]);
			for (int i = start[s]; i < start[s + 1]; ++i) {
				int mag = coef[i] & mag_mask;
				bool lacks = s == cut_band && (coef[i] & ref_mask) && i - start[s] >= cut;
				value v = mag ? (mag + (lacks ? 2 * bias : bias)) * step * weight[i] : 0;
				temp[order[i]] = coef[i] & sgn_mask ? -v : v;
			}
		}
		for (int g = 0; g < images; ++g)
			inverse(temp + image_start[g], image_frames[g], image_width[g]);
		return true;
	}
	// code the voice with the coefficients of the envelope in steps of step dB, into at most capacity bytes,
	// returns the number of bytes, from data()
	int encode(const voice_type &voice, value step, int capacity)
	{
		int frames = voice.frames, coefs = frames * bands;
		capacity = std::min(std::max(capacity, 1), bytes_max);
		BitWriter bits(data, capacity);
		ac_writer ac(&bits);
		int quarter = std::min(std::max(int(4 * step + value(0.5)), 1), quarter_max);
		step = value(quarter) / 4;
		// the frames of 10 ms, which mean the same at every rate, so the voice decodes at any of them
		ac.put_number(frames, head_ctx);
		ac.put_number(quarter, head_ctx);
		// the voicing as alternating runs, starting with an unvoiced one, and the pitch of each voiced run
		// as its first pitch and the changes after it
		int prev = 0, voiced = 0;
		for (int t = 0; t < frames;) {
			int u = t;
			while (u < frames && voice.pitch[u] <= 0)
				++u;
			ac.put_number(u - t, unvoiced_ctx);
			if (u == frames)
				break;
			int v = u;
			while (v < frames && voice.pitch[v] > 0)
				++v;
			ac.put_number(v - u - 1, voiced_ctx);
			int p = pitch_index(voice.pitch[u]), change = 0;
			ac.put_signed(p - prev, first_ctx);
			prev = p;
			for (int i = u + 1; i < v; ++i) {
				p = pitch_index(voice.pitch[i]);
				int c = (change > 0) - (change < 0) + 1;
				change = p - prev;
				ac.put_signed(change, change_ctx + c * ACBase::signed_contexts);
				prev = p;
			}
			voiced += v - u;
			t = v;
		}
		// the mix of the voiced frames, as an image of its own, on the scale of mix_scale minus its mean
		int mixes = voiced * mix_width;
		images = 0;
		if (voiced) {
			value mean = 0;
			for (int t = 0, n = 0; t < frames; ++t) {
				if (voice.pitch[t] <= 0)
					continue;
				for (int b = 0; b < mix_width; ++b) {
					temp[n * mix_width + b] = mix_scale * voice.mix[t * voice_type::mix_bands + 1 + b];
					mean += temp[n * mix_width + b];
				}
				++n;
			}
			int mix_level = std::min(std::max(int(std::nearbyint(mean / mixes)), 0), int(mix_scale));
			ac.put_signed(mix_level, mix_level_ctx);
			for (int i = 0; i < mixes; ++i)
				temp[i] -= mix_level;
			arrange(voiced, mix_width, 0, mix_ctx);
		}
		// then the envelope, minus its mean
		value *env = temp + mixes, mean = 0;
		for (int i = 0; i < coefs; ++i)
			mean += env[i] = std::min(std::max(voice.envelope[i], envelope_min), envelope_max);
		int level = int(std::nearbyint(mean / std::max(coefs, 1)));
		ac.put_signed(level, level_ctx);
		for (int i = 0; i < coefs; ++i)
			env[i] -= level;
		arrange(frames, bands, mixes, 0);
		if (encode_images(&ac, step))
			ac.flush();
		return bits.bytes();
	}
	// the voice from bytes of data(), as much of it as there is: its frames, pitch, mix and envelope, returns false
	// when the head is incomplete
	bool decode(voice_type *voice, int bytes)
	{
		BitReader bits(data, std::min(bytes, bytes_max));
		ac_reader ac(&bits);
		int frames = ac.get_number(head_ctx), quarter = ac.get_number(head_ctx);
		if (frames < 0 || frames > frames_max || quarter < 1 || quarter > quarter_max)
			return false;
		value step = value(quarter) / 4;
		// as long as the last frame reaches, up to the sample before the center of the next
		int length = frames ? std::min(frames * hop - 1, int(voice_type::audio_max)) : 0, coefs = frames * bands;
		voice->length = length;
		voice->frames = frames;
		int prev = 0, voiced = 0;
		for (int t = 0; t < frames;) {
			int u = ac.get_number(unvoiced_ctx);
			if (u < 0 || t + u > frames)
				return false;
			for (int i = t; i < t + u; ++i)
				voice->pitch[i] = 0;
			t += u;
			if (t == frames)
				break;
			int v = ac.get_number(voiced_ctx), first;
			if (v < 0 || t + v + 1 > frames || !ac.get_signed(&first, first_ctx))
				return false;
			int p = prev + first, change = 0;
			if (p < 0 || p > pitch_max)
				return false;
			voice->pitch[t] = pitch_value(p);
			for (int i = t + 1; i <= t + v; ++i) {
				int c = (change > 0) - (change < 0) + 1;
				if (!ac.get_signed(&change, change_ctx + c * ACBase::signed_contexts))
					return false;
				p += change;
				if (p < 0 || p > pitch_max)
					return false;
				voice->pitch[i] = pitch_value(p);
			}
			prev = p;
			voiced += v + 1;
			t += v + 1;
		}
		int mixes = voiced * mix_width, mix_level = 0, level;
		images = 0;
		if (voiced) {
			if (!ac.get_signed(&mix_level, mix_level_ctx) || mix_level < 0 || mix_level > mix_scale)
				return false;
			arrange(voiced, mix_width, 0, mix_ctx);
		}
		if (!ac.get_signed(&level, level_ctx) || level < envelope_min || level > envelope_max)
			return false;
		arrange(frames, bands, mixes, 0);
		if (!decode_images(&ac, step))
			return false;
		for (int i = 0; i < frames * voice_type::mix_bands; ++i)
			voice->mix[i] = 0;
		for (int t = 0, n = 0; t < frames; ++t) {
			if (voice->pitch[t] <= 0)
				continue;
			value *m = voice->mix + t * voice_type::mix_bands;
			m[0] = 1;
			for (int b = 0; b < mix_width; ++b)
				m[1 + b] = std::min(std::max((temp[n * mix_width + b] + mix_level) / mix_scale, value(0)), value(1));
			++n;
		}
		const value *env = temp + mixes;
		for (int i = 0; i < coefs; ++i)
			voice->envelope[i] = std::min(std::max(env[i] + level, envelope_min), envelope_max);
		return true;
	}
};

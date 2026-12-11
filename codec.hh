/*
Lossy coding of the voice: voicing, pitch, the mix and the smooth envelope, whose wavelet coefficients are coded in bit planes

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#pragma once

#include "voice.hh"
#include "cdf97.hh"
#include "bits.hh"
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
	static_assert(bands == 32, "the format has the DCT of 32 bands in groups of 2, 2, 4, 8 and 16");
	// the pitch in quarters of a semitone above f0_min, up to f0_max, where the tracker stops, its mean as a whole
	// number of them, at most pitch_max
	static const int pitch_steps = 48, pitch_max = 159;
	// and the rest in this many per quarter: a 32nd of a semitone, about 3 cents, counts as a dB of the envelope, so
	// the pitch is coded on its scale, with its steps, from about 40 cents RMS at 600 bits per second to 10 at 2000
	static constexpr value pitch_scale = 8;
	static_assert(voice_type::f0_min == 50 && voice_type::f0_max == 500, "the format has the pitch from 50 to 500 Hz");
	// the format has the bands and the mix up to 8 kHz, and so only the rates with all of them
	static_assert(voice_type::band_max == 8000, "the format needs a rate of at least 16000 Hz");
	// the envelope in dB, which the encoder clamps to and the decoder refuses to leave
	static constexpr value envelope_min = -300, envelope_max = 100;
	// the step of the envelope in dB: a coarser one only takes fewer planes, as they are cut anyway
	static constexpr value step = 0.25;
	// at most this many bit planes, as the magnitudes have the bits below ref_mask
	static const int planes_max = 28;
	// the postfilter of the decoder expands the envelope around its mean over this many bands to either side
	static const int postfilter_half = 2;
	// the mix in tenths of the power, as a change of a tenth at a share of a half changes the harmonics and the noise
	// by about a dB, so it is coded on the scale of the envelope in dB, with the same steps, and its mean as a whole number
	static constexpr value mix_scale = 10;
	// the share of the noise in each mix band above the lowest against their mean, in the voiced frames of 40 voices of
	// LibriSpeech, within 0.05 to 0.09 of it on most of them and 0.2 in the top band, which the decoder gives the mean
	// of the mix when it got none of its coefficients
	static constexpr value mix_profile[mix_width] = { 0.334, 0.610, 0.814, 0.976, 1.164, 1.399, 1.703 };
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
	int images, image_start[3], image_frames[3], image_width[3];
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
	// the groups of the DCT over the bands of the envelope, the coarsest 2 coefficients at zero, then from the finest
	// half at one, a quarter at two and so on, as the levels of the wavelet are, returns the number of groups after
	// the first, none for the mix, whose DCT stays in one group, and the pitch, which has a single band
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
	// the subbands of an image of frames by W at temp + offset after those arranged before, coded in the contexts from
	// base on, from coarse to fine, each in the order of its frames: first the lowpass in time with the coarsest group
	// of the DCT over the bands, then by the sum of how far each is from it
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
		int tl = levels(time, frames), fl = groups(freq, W);
		// so a step of each subband is as large after the inverse wavelet as any other: the bit planes of all of them
		// weigh the same, which the wavelet doesn't keep by itself, at about 0.8 to 1.3, and the DCT does
		level_norms(norms, time, frames, tl);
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
						weight[pos] /= norms[time[t]];
						++pos;
					}
				}
			}
		}
		start[subbands] = pos;
	}
	// the DCT of the n bands of a frame of the envelope or of the mix, or back
	void dct(value *row, int n, bool back)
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
	// the wavelet over the frames of each of the W bands, then the DCT over the bands of each frame of the envelope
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
				dct(img + t * W, W, false);
	}
	void inverse(value *img, int frames, int W)
	{
		if (W == bands || W == mix_width)
			for (int t = 0; t < frames; ++t)
				dct(img + t * W, W, true);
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
	static const int sgn_mask = 1 << 30, sig_mask = 1 << 29, ref_mask = 1 << 28, mag_mask = ref_mask - 1;
	// the contexts of the arithmetic coder
	enum {
		// whether a coefficient becomes significant, by how many of its neighbours before it already are
		sig_ctx = 0,
		// its sign, by the sign of a significant neighbour before it, if any
		sign_ctx = sig_ctx + 3,
		// the bits after it became significant
		ref_ctx = sign_ctx + 5,
		// those of the envelope from zero on, those of the mix from mix_ctx on and those of the pitch from pitch_ctx on
		image_contexts = ref_ctx + 1,
		mix_ctx = image_contexts,
		pitch_ctx = mix_ctx + image_contexts,
		unvoiced_ctx = pitch_ctx + image_contexts,
		voiced_ctx = unvoiced_ctx + ACBase::number_contexts,
		// whether a subband that hasn't started yet starts in this plane, for each image, by whether the subband
		// before it in the image has started, the first of each image as if it had
		start_ctx = voiced_ctx + ACBase::number_contexts,
		// whether the voicing ends after a run
		end_ctx = start_ctx + 6,
		contexts = end_ctx + 1
	};
	typedef ACWriter<contexts> ac_writer;
	typedef ACReader<contexts> ac_reader;
	// the context of whether subband s starts, given whether the one before it has
	int start_context(int s, bool before)
	{
		int image = sub_base[s] == pitch_ctx ? 0 : sub_base[s] == mix_ctx ? 1 : 2;
		bool first = !s || sub_base[s - 1] != sub_base[s];
		return start_ctx + 2 * image + (first || before);
	}
	// the bits a number from 0 to max takes, as the fields of the head whose limits the format knows take that many,
	// each as likely, where an Elias gamma code took 10 to 30 bits more of the head
	static constexpr int bits_for(int max)
	{
		return max ? 1 + bits_for(max >> 1) : 0;
	}
	static int put_fixed(ac_writer *ac, int val, int max)
	{
		for (int i = bits_for(max) - 1; i >= 0; --i)
			if (ac->put_raw((val >> i) & 1))
				return -1;
		return 0;
	}
	// the number, or -1 when the data ends or it is above max
	static int get_fixed(ac_reader *ac, int max)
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
	// the pitch in Hz in quarters of a semitone above f0_min and back, within those of f0_min and f0_max
	static value pitch_quarters(value f0)
	{
		value top = pitch_steps * DSP::log2(value(voice_type::f0_max) / voice_type::f0_min);
		return std::min(std::max(pitch_steps * DSP::log2(f0 / voice_type::f0_min), value(0)), top);
	}
	static value pitch_hertz(value q)
	{
		value f0 = voice_type::f0_min * DSP::exp10(value(0.30102999566398119521) * q / pitch_steps);
		return std::min(std::max(f0, value(voice_type::f0_min)), value(voice_type::f0_max));
	}
	// the wavelet coefficients of the images arranged, in steps of step: a dead zone of a step around zero, the
	// magnitude of the others in steps truncated, in bit planes from the most significant down, each through all
	// subbands of both images from coarse to fine, so where the bits end decides for the mix and the envelope alike,
	// returns false when out of bits
	bool encode_images(ac_writer *ac)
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
		// the planes of all, then in each plane, for each subband that hasn't started yet, whether it starts there:
		// the planes above its largest coefficient it skips, and those below the cut cost nothing
		put_fixed(ac, planes, planes_max);
		for (int plane = planes - 1; plane >= 0; --plane) {
			for (int s = 0; s < subbands; ++s) {
				if (plane + 1 >= sub_planes[s] && ac->put(plane + 1 == sub_planes[s], start_context(s, s && plane < sub_planes[s - 1])))
					return false;
				if (plane < sub_planes[s] && encode_plane(ac, coef + start[s], start[s + 1] - start[s], width[s], plane, sub_base[s]))
					return false;
			}
		}
		return true;
	}
	// the images of encode_images() back into temp, as much of them as there is, returns false when the head is incomplete
	bool decode_images(ac_reader *ac)
	{
		int planes = get_fixed(ac, planes_max);
		if (planes < 0)
			return false;
		for (int i = 0; i < start[subbands]; ++i)
			coef[i] = 0;
		// how many planes each subband lacks, when the data ends early, and where within the subband it ended:
		// in the plane of the cut, those significant before it and from cut on lack one plane more
		// a subband that hasn't started has no planes yet, and none if the data ends before it does
		int missing[subbands_max], cut_band = -1, cut = 0;
		for (int s = 0; s < subbands; ++s)
			missing[s] = sub_planes[s] = 0;
		for (int plane = planes - 1, done = 0; plane >= 0 && !done; --plane) {
			for (int s = 0; s < subbands; ++s) {
				if (!sub_planes[s]) {
					int starts = ac->get(start_context(s, s && sub_planes[s - 1]));
					if (starts < 0) {
						done = 1;
						break;
					}
					if (!starts)
						continue;
					sub_planes[s] = plane + 1;
				}
				missing[s] = plane;
				if (decode_plane(ac, coef + start[s], start[s + 1] - start[s], width[s], plane, sub_base[s], &cut)) {
					cut_band = s;
					done = 1;
					break;
				}
			}
		}
		// there are as many planes as the largest coefficient has, so a subband starts in the first: what no encoder
		// writes, such as the start of a WAV file, mostly fails that, as does data that ends before it
		int top = 0;
		for (int s = 0; s < subbands; ++s)
			top = std::max(top, sub_planes[s]);
		if (top != planes)
			return false;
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
	// code the voice into at most capacity bytes,
	// returns the number of bytes, from data()
	int encode(const voice_type &voice, int capacity)
	{
		int frames = voice.frames, coefs = frames * bands;
		capacity = std::min(std::max(capacity, 1), bytes_max);
		BitWriter bits(data, capacity);
		ac_writer ac(&bits);
		// the voicing as alternating runs, starting with an unvoiced one, each followed by whether it is the last, so
		// the runs give the number of frames of 10 ms, which mean the same at every rate, so the voice decodes at any of them
		int voiced = 0;
		for (int t = 0;;) {
			int u = t;
			while (u < frames && voice.pitch[u] <= 0)
				++u;
			ac.put_number(u - t, unvoiced_ctx);
			ac.put(u == frames, end_ctx);
			if (u == frames)
				break;
			int v = u;
			while (v < frames && voice.pitch[v] > 0)
				++v;
			ac.put_number(v - u - 1, voiced_ctx);
			ac.put(v == frames, end_ctx);
			voiced += v - u;
			if (v == frames)
				break;
			t = v;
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
			int pitch_level = std::min(std::max(int(std::nearbyint(pitch_mean / voiced)), 0), pitch_max);
			int mix_level = std::min(std::max(int(std::nearbyint(mix_mean / mixes)), 0), int(mix_scale));
			put_fixed(&ac, pitch_level, pitch_max);
			put_fixed(&ac, mix_level, int(mix_scale));
			for (int i = 0; i < frames; ++i)
				pit[i] = pitch_scale * (pit[i] - pitch_level);
			for (int i = 0; i < mixes; ++i)
				mix[i] -= mix_level;
			arrange(frames, 1, 0, pitch_ctx);
			arrange(voiced, mix_width, frames, mix_ctx);
		}
		// then the envelope, minus its mean
		value *env = mix + mixes, mean = 0;
		for (int i = 0; i < coefs; ++i)
			mean += env[i] = std::min(std::max(voice.envelope[i], envelope_min), envelope_max);
		int level = int(std::nearbyint(mean / std::max(coefs, 1)));
		put_fixed(&ac, level - int(envelope_min), int(envelope_max - envelope_min));
		for (int i = 0; i < coefs; ++i)
			env[i] -= level;
		arrange(frames, bands, (voiced ? frames : 0) + mixes, 0);
		if (encode_images(&ac))
			ac.flush();
		return bits.bytes();
	}
	// the voice from bytes of data(), as much of it as there is: its frames, pitch, mix and envelope, returns false
	// when the head is incomplete
	bool decode(voice_type *voice, int bytes)
	{
		BitReader bits(data, std::min(bytes, bytes_max));
		ac_reader ac(&bits);
		// voiced frames are marked for now, and get their pitch from the image, the runs up to frames_max, of which only
		// the first unvoiced one can be empty
		int frames = 0, voiced = 0;
		while (1) {
			int u = ac.get_number(unvoiced_ctx);
			if (u < 0 || frames + u > frames_max || (frames && !u))
				return false;
			for (int i = frames; i < frames + u; ++i)
				voice->pitch[i] = 0;
			frames += u;
			int end = ac.get(end_ctx);
			if (end < 0)
				return false;
			if (end)
				break;
			int v = ac.get_number(voiced_ctx);
			if (v < 0 || frames + v + 1 > frames_max)
				return false;
			for (int i = frames; i <= frames + v; ++i)
				voice->pitch[i] = 1;
			voiced += v + 1;
			frames += v + 1;
			end = ac.get(end_ctx);
			if (end < 0)
				return false;
			if (end)
				break;
		}
		// as long as the last frame reaches, up to the sample before the center of the next
		int length = frames ? std::min(frames * hop - 1, int(voice_type::audio_max)) : 0, coefs = frames * bands;
		voice->length = length;
		voice->frames = frames;
		int mixes = voiced * mix_width, pitch_level = 0, mix_level = 0, level;
		images = 0;
		if (voiced) {
			pitch_level = get_fixed(&ac, pitch_max);
			mix_level = pitch_level < 0 ? -1 : get_fixed(&ac, int(mix_scale));
			if (mix_level < 0)
				return false;
			arrange(frames, 1, 0, pitch_ctx);
			arrange(voiced, mix_width, frames, mix_ctx);
		}
		// without frames, the encoder takes the mean of the envelope as zero
		level = get_fixed(&ac, int(envelope_max - envelope_min));
		if (level < 0)
			return false;
		level += int(envelope_min);
		if (!frames && level)
			return false;
		arrange(frames, bands, (voiced ? frames : 0) + mixes, 0);
		if (!decode_images(&ac))
			return false;
		const value *pit = temp, *mix = temp + (voiced ? frames : 0);
		// without a bit of the mix, the mean alone made the noise as strong in every band, from the lowest, where a
		// voice is all but harmonic
		bool mix_none = true;
		for (int s = 0; s < subbands; ++s)
			if (sub_base[s] == mix_ctx && sub_planes[s])
				mix_none = false;
		for (int i = 0; i < frames * voice_type::mix_bands; ++i)
			voice->mix[i] = 0;
		for (int t = 0, n = 0; t < frames; ++t) {
			if (voice->pitch[t] <= 0)
				continue;
			voice->pitch[t] = pitch_hertz(pit[t] / pitch_scale + pitch_level);
			value *m = voice->mix + t * voice_type::mix_bands;
			m[0] = 1;
			for (int b = 0; b < mix_width; ++b) {
				value share = mix_none ? 1 - (1 - mix_level / mix_scale) * mix_profile[b] : (mix[n * mix_width + b] + mix_level) / mix_scale;
				m[1 + b] = std::min(std::max(share, value(0)), value(1));
			}
			++n;
		}
		const value *env = mix + mixes;
		for (int i = 0; i < coefs; ++i)
			voice->envelope[i] = std::min(std::max(env[i] + level, envelope_min), envelope_max);
		if (frames)
			postfilter(voice, postfilter_gain(value(bytes < bytes_max ? bytes : bytes_max) * 8 * 100 / frames));
		return true;
	}
	// the gain of the postfilter for the bits per second the decoder got: the fewer, the flatter the decoded formants
	static value postfilter_gain(value bitrate)
	{
		if (bitrate <= 800)
			return value(1.75);
		if (bitrate <= 2000)
			return value(1.75) - value(0.6) * (bitrate - 800) / 1200;
		if (bitrate <= 3000)
			return value(1.15) - value(0.15) * (bitrate - 2000) / 1000;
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

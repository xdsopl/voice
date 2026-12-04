/*
Voice analysis of a whole recording: pitch, voicing, energy, harmonics and spectrogram

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#pragma once

#include <cmath>
#include <algorithm>
#include "complex.hh"
#include "fft.hh"
#include "window.hh"
#include "decibel.hh"
#include "log2.hh"
#include "biquad.hh"
#include "sincos.hh"

template <typename value, typename cmplx, int rate>
struct Voice
{
	static_assert(rate == 44100 || rate == 48000, "only 44100 and 48000 Hz");
	// the next length of at least n of only the factors 2, 3, 5 and 7, which the mixed radix FFT handles well
	static constexpr int fft_length(int n)
	{
		for (;; ++n) {
			int m = n;
			for (int p = 2; p <= 7; ++p)
				while (m % p == 0)
					m /= p;
			if (m == 1)
				return n;
		}
	}
	// a frame every 3.33 ms, a third of the 10 ms of most codecs, so the harmonics follow the voice closer
	static const int hop = rate / 300;
	static const int seconds_max = 60;
	static const int audio_max = rate * seconds_max;
	static const int frames_max = audio_max / hop + 1;
	// the range of the pitch search
	static const int f0_min = 50, f0_max = 500;
	static const int lag_min = rate / f0_max, lag_max = rate / f0_min;
	// the normalized cross correlation compares 25 ms with the same 25 ms up to lag_max later
	static const int corr_len = rate / 40;
	static const int corr_fft = fft_length(corr_len + lag_max + 2);
	// the spectrum of 40 ms, long enough to resolve the harmonics of most voices, zero padded to 80 ms:
	// bins of 12.5 Hz, and only the factors 2, 3, 5 and 7
	static const int spec_len = rate / 25;
	static const int spec_fft = 2 * spec_len;
	static const int bins = spec_fft / 2;
	// the harmonics, the envelope and the mix go up to this many Hz, the band of a wide band speech codec
	static const int band_max = 8000;
	static const int harm_max = band_max / f0_min;
	static const int cand_max = 8;
	// the smooth envelope of each frame: its density in bands of equal width on the mel scale, from 0 Hz to band_max
	static const int bands = 32;
	static const int states = cand_max + 1;
	// the mix of harmonics and noise of voiced frames, in bands of mix_group bands of the envelope each
	static const int mix_group = 4;
	static const int mix_bands = bands / mix_group;
	// measured over 15 ms, shorter than the spectrum, so a moving pitch blurs the harmonics less
	static const int mix_len = rate * 15 / 1000;
	// and at the lag of the best correlation within this many per mille of the period
	static const int mix_search = 10;
	// and then averaged over this many frames before and after, 40 ms, within the voiced run
	static const int mix_steady = 12;
	static const int mix_fft = fft_length(mix_len);
	// the spectrogram maps this many dB below a full scale sine to 0 .. 255
	static constexpr value spec_range = 100;

	// the costs of the pitch tracker, in units of the normalized cross correlation: a frame costs for each 3.33 ms,
	// a change once, so changes cost three times what they did with frames of 10 ms, to keep the balance
	// the costs of a voiced frame favour shorter lags by up to lag_weight, against doubling the period
	static constexpr value lag_weight = 0.3;
	// the cost of an unvoiced frame, on top of the best correlation of that frame
	static constexpr value unvoiced_bias = 0.1;
	// the cost of a change of pitch per octave between consecutive frames
	static constexpr value octave_cost = 6;
	// the cost of starting or ending a voiced stretch
	static constexpr value voicing_cost = 0.9;
	// an unvoiced stretch remembers the pitch before it, so a voiced stretch after it pays for a change of pitch too,
	// less the longer the unvoiced stretch, down to nothing after this many frames, 200 ms
	static const int pitch_memory = 60;
	// frames this many dB below the loudest frame are silence, and voicing them costs silence_cost more
	static constexpr value silence_dB = 50, silence_cost = 1;
	// candidates need at least this much correlation
	static constexpr value corr_min = 0.3;

	DSP::FastFourierTransform<corr_fft, cmplx, -1> corr_fwd;
	DSP::FastFourierTransform<corr_fft, cmplx, 1> corr_bwd;
	DSP::FastFourierTransform<spec_fft, cmplx, -1> spec_fwd;
	DSP::Hann<value> hann;
	DSP::FastFourierTransform<mix_fft, cmplx, -1> mix_fwd;
	value mix_win[mix_len];
	cmplx mtmp[mix_fft], mfreq0[mix_fft], mfreq1[mix_fft];
	value win[spec_len], win_sum, win_pow;
	cmplx tmp0[corr_fft], tmp1[corr_fft], tmp2[corr_fft];
	cmplx stmp[spec_fft], sfreq[spec_fft];
	value nccf[lag_max + 2];
	value power[bins];

	value audio[audio_max];
	// the audio for the pitch search, without what is below about 100 Hz, such as mains hum,
	// while the harmonics above it still show the period of the lowest voices, and above band_max
	value filtered[audio_max];
	int length, frames;
	// the energy of each frame in dB of a full scale sine
	value energy[frames_max];
	// the pitch in Hz of each frame, zero when unvoiced
	value pitch[frames_max];
	// the correlation of the chosen candidate, or of the best one when unvoiced
	value voicing[frames_max];
	int cand_count[frames_max];
	// the candidates of each frame, best first, with their pitch in Hz and their correlation
	value cand_pitch[frames_max * cand_max];
	value cand_corr[frames_max * cand_max];
	value cand_lag[frames_max * cand_max];
	// the accumulated costs and the back pointers of the pitch tracker
	value acc[frames_max * states];
	unsigned char back[frames_max * states];
	// the chosen state of each frame, zero when unvoiced, else one more than the index of the candidate
	unsigned char path[frames_max];
	int harm_count[frames_max];
	// the amplitude in dB of a full scale sine of each harmonic of voiced frames
	value harmonics[frames_max * harm_max];
	unsigned char spectrogram[frames_max * bins];
	// the edges and the centers of the bands in Hz
	value band_edge[bands + 1], band_center[bands];
	// the smooth envelope of each frame in dB, on the scale of the spectrogram: what a bin of noise of that density shows,
	// so a harmonic of amplitude A at pitch f0 counts as noise spread over f0 Hz around it
	value envelope[frames_max * bands];
	// the share of the power of each mix band that is harmonic, from 0 to 1, of voiced frames, zero when unvoiced
	value mix[frames_max * mix_bands];
	value mix_tmp[frames_max];

	Voice() : length(0), frames(0)
	{
		win_sum = win_pow = 0;
		for (int i = 0; i < spec_len; ++i) {
			win[i] = hann(i + 1, spec_len + 2);
			win_sum += win[i];
			win_pow += win[i] * win[i];
		}
		const value top = mel(band_max);
		for (int i = 0; i <= bands; ++i)
			band_edge[i] = imel(top * i / bands);
		for (int i = 0; i < bands; ++i)
			band_center[i] = imel(top * (i + value(0.5)) / bands);
		for (int i = 0; i < mix_len; ++i)
			mix_win[i] = hann(i + 1, mix_len + 2);
	}
	static value mel(value f)
	{
		// 2595 * log10(1 + f / 700)
		return value(2595 * 0.30102999566398119521) * DSP::log2(1 + f / 700);
	}
	static value imel(value m)
	{
		return 700 * (DSP::exp10(m / 2595) - 1);
	}
	// what the envelope shows above the amplitude in dB of a harmonic at pitch f0
	value density(value f0) const
	{
		return dB(win_pow * rate / (f0 * win_sum * win_sum));
	}
	// the envelope of frame t at f Hz, linear in dB on the mel scale between the centers of the bands
	value envelope_at(int t, value f) const
	{
		const value *env = envelope + t * bands;
		if (f <= band_center[0])
			return env[0];
		if (f >= band_center[bands - 1])
			return env[bands - 1];
		value x = mel(f) * bands / mel(band_max) - value(0.5);
		int i = std::min(std::max(int(x), 0), bands - 2);
		return env[i] + (x - i) * (env[i + 1] - env[i]);
	}
	// the noise of voiced frames at amount times its share, from all harmonic at zero to as analyzed at one,
	// for the synthesis and the encoder, which codes less noise in fewer bits
	void scale_noise(value amount)
	{
		amount = std::min(std::max(amount, value(0)), value(1));
		for (int t = 0; t < frames; ++t)
			if (pitch[t] > 0)
				for (int b = 0; b < mix_bands; ++b)
					mix[t * mix_bands + b] = 1 - amount * (1 - mix[t * mix_bands + b]);
	}
	// the harmonic share of frame t at f Hz, linear on the mel scale between the centers of the mix bands
	value mix_at(int t, value f) const
	{
		const value *m = mix + t * mix_bands;
		value x = mel(f) * mix_bands / mel(band_max) - value(0.5);
		if (x <= 0)
			return m[0];
		if (x >= mix_bands - 1)
			return m[mix_bands - 1];
		int i = int(x);
		return m[i] + (x - i) * (m[i + 1] - m[i]);
	}
	value sample(int i)
	{
		return 0 <= i && i < length ? audio[i] : value(0);
	}
	value filtered_sample(int i)
	{
		return 0 <= i && i < length ? filtered[i] : value(0);
	}
	static value dB(value power)
	{
		return DSP::decibel(power + value(1e-20));
	}
	// remove DC and rumble below about 20 Hz with a one pole high pass, in place
	void highpass()
	{
		const value a = 1 - 2 * DSP::Const<value>::Pi() * 20 / rate;
		value x1 = 0, y1 = 0;
		for (int i = 0; i < length; ++i) {
			value x0 = audio[i];
			value y0 = x0 - x1 + a * y1;
			audio[i] = y0;
			x1 = x0;
			y1 = y0;
		}
		DSP::BiquadCascade<value, value, 4> hp, lp;
		hp.highpass(100, rate);
		for (int i = 0; i < length; ++i)
			filtered[i] = hp(audio[i]);
		// and without what is above band_max, where hiss and fricatives only lower the correlation
		lp.lowpass(band_max, rate);
		for (int i = 0; i < length; ++i)
			filtered[i] = lp(filtered[i]);
	}
	// the normalized cross correlation of the frame, and its best peaks as candidates
	void candidates(int t)
	{
		int start = t * hop - corr_len / 2;
		const int span = corr_len + lag_max + 2;
		for (int i = 0; i < corr_fft; ++i) {
			value b = i < span ? filtered_sample(start + i) : value(0);
			tmp0[i] = i < corr_len ? b : value(0);
			tmp1[i] = b;
		}
		corr_fwd(tmp2, tmp0);
		corr_fwd(tmp0, tmp1);
		for (int i = 0; i < corr_fft; ++i)
			tmp0[i] = conj(tmp2[i]) * tmp0[i];
		corr_bwd(tmp2, tmp0);
		value e0 = 0;
		for (int i = 0; i < corr_len; ++i)
			e0 += tmp1[i].real() * tmp1[i].real();
		value e1 = 0;
		for (int i = lag_min - 1; i < lag_min - 1 + corr_len; ++i)
			e1 += tmp1[i].real() * tmp1[i].real();
		const value floor = value(1e-12) * corr_len;
		for (int lag = lag_min - 1; lag <= lag_max + 1; ++lag) {
			value c = tmp2[lag].real() / corr_fft;
			nccf[lag] = c / std::sqrt(std::max(e0 * std::max(e1, value(0)), floor * floor));
			value out = tmp1[lag].real(), in = tmp1[lag + corr_len].real();
			e1 += in * in - out * out;
		}
		int count = 0;
		value *cp = cand_pitch + t * cand_max, *cc = cand_corr + t * cand_max, *cl = cand_lag + t * cand_max;
		for (int lag = lag_min; lag <= lag_max; ++lag) {
			value l = nccf[lag - 1], c = nccf[lag], r = nccf[lag + 1];
			if (c < corr_min || c < l || c <= r)
				continue;
			// a parabola through the three for the fraction of the lag and the height of the peak
			value d = l - 2 * c + r;
			value frac = d < 0 ? value(0.5) * (l - r) / d : value(0);
			frac = std::min(std::max(frac, value(-0.5)), value(0.5));
			value peak = std::min(c - value(0.25) * (l - r) * frac, value(1));
			value fl = lag + frac;
			// keep the best, sorted by correlation
			int pos = count < cand_max ? count++ : cand_max;
			while (pos > 0 && cc[pos - 1] < peak) {
				if (pos < cand_max) {
					cc[pos] = cc[pos - 1];
					cl[pos] = cl[pos - 1];
				}
				--pos;
			}
			if (pos < cand_max) {
				cc[pos] = peak;
				cl[pos] = fl;
			}
		}
		for (int i = 0; i < count; ++i)
			cp[i] = rate / cl[i];
		cand_count[t] = count;
	}
	// the power spectrum of the frame
	void spectrum(int t)
	{
		int start = t * hop - spec_len / 2;
		for (int i = 0; i < spec_fft; ++i)
			stmp[i] = i < spec_len ? sample(start + i) * win[i] : value(0);
		spec_fwd(sfreq, stmp);
		for (int i = 0; i < bins; ++i)
			power[i] = norm(sfreq[i]);
	}
	// dB of a full scale sine: its peak bin has an amplitude of win_sum / 2
	void paint(int t)
	{
		const value scale = 4 / (win_sum * win_sum);
		unsigned char *row = spectrogram + t * bins;
		for (int i = 0; i < bins; ++i) {
			value v = (dB(scale * power[i]) + spec_range) * (255 / spec_range);
			row[i] = std::min(std::max(int(v + value(0.5)), 0), 255);
		}
	}
	// the spectrum of mix_len samples from start on, shifted earlier by frac samples
	void mix_spectrum(cmplx *out, int start, value frac)
	{
		for (int i = 0; i < mix_fft; ++i)
			mtmp[i] = i < mix_len ? sample(start + i) * mix_win[i] : value(0);
		mix_fwd(out, mtmp);
		for (int i = 0; i < mix_fft / 2; ++i) {
			value phase = DSP::Const<value>::TwoPi() * i * frac / mix_fft;
			out[i] *= cmplx(DSP::cos(phase), DSP::sin(phase));
		}
	}
	// the mean of the mix over r frames before and after each voiced frame, within its voiced run: the correlation of
	// 15 ms in a few bins is a noisy measure, frame to frame it moved by about 0.15, as much as a voice doesn't
	void steady(int r)
	{
		for (int t = 0; t < frames;) {
			if (pitch[t] <= 0) {
				++t;
				continue;
			}
			int u = t;
			while (u < frames && pitch[u] > 0)
				++u;
			for (int b = 0; b < mix_bands; ++b) {
				for (int i = t; i < u; ++i) {
					value sum = 0;
					int n = 0;
					for (int j = std::max(t, i - r); j <= std::min(u - 1, i + r); ++j, ++n)
						sum += mix[j * mix_bands + b];
					mix_tmp[i - t] = sum / n;
				}
				for (int i = t; i < u; ++i)
					mix[i * mix_bands + b] = mix_tmp[i - t];
			}
			t = u;
		}
	}
	// the normalized correlation of the spectra of mix_spectrum() in the bins from lo to hi
	value correlation(int lo, int hi)
	{
		value cross = 0, pow0 = 0, pow1 = 0;
		for (int i = lo; i < hi; ++i) {
			cross += mfreq0[i].real() * mfreq1[i].real() + mfreq0[i].imag() * mfreq1[i].imag();
			pow0 += norm(mfreq0[i]);
			pow1 += norm(mfreq1[i]);
		}
		return cross / std::sqrt(std::max(pow0 * pow1, value(1e-30)));
	}
	// the normalized correlation of the frame with itself a period later, in each mix band: for harmonics with noise
	// of uncorrelated phase, the share of their power that is harmonic
	void mixture(int t)
	{
		value *m = mix + t * mix_bands;
		if (pitch[t] <= 0) {
			for (int b = 0; b < mix_bands; ++b)
				m[b] = 0;
			return;
		}
		value lag = rate / pitch[t];
		const value bin = value(rate) / mix_fft;
		// the lag of the best correlation above about 1 kHz: a few cents off the pitch already turn the
		// correlation of the higher harmonics, so even a harmonic synthesis read as half noise at the top
		value best_lag = lag, best = -2;
		for (int k = -mix_search; k <= mix_search; ++k) {
			value l = lag * (1 + value(0.001) * k);
			int whole = int(l + value(0.5));
			int start = int(t * hop - l / 2 - mix_len / 2 + value(0.5));
			mix_spectrum(mfreq0, start, 0);
			mix_spectrum(mfreq1, start + whole, l - whole);
			value c = correlation(int(band_edge[3 * mix_group] / bin + value(0.5)), std::min(int(band_max / bin + value(0.5)), mix_fft / 2));
			if (c > best) {
				best = c;
				best_lag = l;
			}
		}
		lag = best_lag;
		int whole = int(lag + value(0.5));
		int start = int(t * hop - lag / 2 - mix_len / 2 + value(0.5));
		mix_spectrum(mfreq0, start, 0);
		mix_spectrum(mfreq1, start + whole, lag - whole);
		for (int b = 0; b < mix_bands; ++b) {
			int lo = std::max(int(band_edge[b * mix_group] / bin + value(0.5)), 1);
			int hi = std::min(int(band_edge[(b + 1) * mix_group] / bin + value(0.5)), mix_fft / 2);
			m[b] = std::min(std::max(correlation(lo, hi), value(0)), value(1));
		}
		// the lowest band, with the fundamental of most voices, stays harmonic: with noise there, the pitch search
		// found the octave below in the synthesis of a female voice
		m[0] = 1;
	}
	// the energy of the frame, a full scale sine has a mean square of a half
	void measure(int t)
	{
		int start = t * hop - spec_len / 2;
		value sum = 0;
		for (int i = 0; i < spec_len; ++i) {
			value v = sample(start + i) * win[i];
			sum += v * v;
		}
		energy[t] = dB(2 * sum / win_pow);
	}
	// the amplitude of each harmonic from the power of the bins around it, a full scale sine has an amplitude of one,
	// with all of its power, N * sum(win^2) / 4, on the positive side
	void harmonize(int t)
	{
		value f0 = pitch[t];
		value *amp = harmonics + t * harm_max;
		int count = 0;
		if (f0 > 0) {
			count = std::min(harm_max, int((band_max - f0 / 2) / f0));
			const value scale = 4 / (spec_fft * win_pow);
			const value bin = value(spec_fft) / rate;
			for (int k = 1; k <= count; ++k) {
				int lo = int((k - value(0.5)) * f0 * bin + value(0.5));
				int hi = std::min(int((k + value(0.5)) * f0 * bin + value(0.5)), bins);
				value sum = 0;
				for (int i = lo; i < hi; ++i)
					sum += power[i];
				amp[k - 1] = dB(scale * sum);
			}
		}
		harm_count[t] = count;
	}
	// the measured harmonics of frame t at f Hz on the scale of the envelope, linear in dB from one harmonic to the next
	value harmonic_at(int t, value f) const
	{
		value f0 = pitch[t];
		int count = harm_count[t];
		const value *amp = harmonics + t * harm_max;
		value x = f / f0 - 1;
		int i = int(x);
		value v;
		if (x <= 0)
			v = amp[0];
		else if (i >= count - 1)
			v = amp[count - 1];
		else
			v = amp[i] + (x - i) * (amp[i + 1] - amp[i]);
		return v + density(f0);
	}
	// the envelope of the frame: the mean in dB of the density in each band, of the curve through the harmonics of
	// voiced frames and of the power spectrum of unvoiced ones
	void smooth(int t)
	{
		value *env = envelope + t * bands;
		const value bin = value(rate) / spec_fft;
		const value scale = 4 / (win_sum * win_sum);
		bool voiced = pitch[t] > 0 && harm_count[t] > 0;
		for (int i = 0; i < bands; ++i) {
			int lo = int(band_edge[i] / bin + value(0.5));
			int hi = std::min(int(band_edge[i + 1] / bin + value(0.5)), bins);
			// a band narrower than a bin takes the bin of its center
			if (lo >= hi) {
				lo = std::min(int(band_center[i] / bin + value(0.5)), bins - 1);
				hi = lo + 1;
			}
			value sum = 0;
			for (int k = lo; k < hi; ++k)
				sum += voiced ? harmonic_at(t, k * bin) : dB(scale * power[k]);
			env[i] = sum / (hi - lo);
		}
		// the mean in dB keeps the shape but loses power where a band has peaks and valleys,
		// so shift the whole envelope until it has the power of the frame
		value have = 0, want = 0;
		for (int k = 1; k < bins && k * bin < band_max; ++k) {
			have += DSP::exp10(envelope_at(t, k * bin) / 10);
			want += voiced ? DSP::exp10(harmonic_at(t, k * bin) / 10) : scale * power[k];
		}
		value shift = dB(want) - dB(have);
		for (int i = 0; i < bands; ++i)
			env[i] += shift;
	}
	value lag_cost(value lag, value corr)
	{
		return 1 - corr * (1 - lag_weight * lag / lag_max);
	}
	// dynamic programming over the whole recording: the path of least cost through the candidates of all frames,
	// with state zero unvoiced and state one plus i the candidate i
	void track()
	{
		value loudest = -1000;
		for (int t = 0; t < frames; ++t)
			loudest = std::max(loudest, energy[t]);
		// state zero carries the pitch of the voiced state before the unvoiced stretch, and its length
		value log_lag[states], prev_log_lag[states];
		int prev_count = 0, gap = pitch_memory, prev_gap = pitch_memory;
		for (int t = 0; t < frames; ++t) {
			int count = cand_count[t];
			const value *cc = cand_corr + t * cand_max, *cl = cand_lag + t * cand_max;
			value *a = acc + t * states, *pa = acc + (t - 1) * states;
			unsigned char *b = back + t * states;
			value silent = energy[t] < loudest - silence_dB ? silence_cost : value(0);
			value best = count ? cc[0] : value(0);
			for (int j = 0; j <= count; ++j) {
				value local;
				if (j) {
					log_lag[j] = DSP::log2(cl[j - 1]);
					local = lag_cost(cl[j - 1], cc[j - 1]) + silent;
				} else {
					local = unvoiced_bias + best;
				}
				if (!t) {
					a[j] = local;
					b[j] = 0;
					if (!j)
						log_lag[0] = 0;
					continue;
				}
				int arg = 0;
				value min = 1000000;
				for (int i = 0; i <= prev_count; ++i) {
					value trans;
					if (i && j)
						trans = octave_cost * std::abs(log_lag[j] - prev_log_lag[i]);
					else if (i)
						trans = voicing_cost;
					else if (j)
						trans = voicing_cost + octave_cost * std::abs(log_lag[j] - prev_log_lag[0]) *
							std::max(value(1) - value(prev_gap) / pitch_memory, value(0));
					else
						trans = 0;
					value cost = pa[i] + trans;
					if (cost < min) {
						min = cost;
						arg = i;
					}
				}
				a[j] = min + local;
				b[j] = arg;
				if (!j) {
					log_lag[0] = prev_log_lag[arg];
					gap = arg ? 1 : prev_gap + 1;
				}
			}
			for (int j = 0; j <= count; ++j)
				prev_log_lag[j] = log_lag[j];
			prev_count = count;
			prev_gap = gap;
		}
		if (!frames)
			return;
		int state = 0;
		const value *last = acc + (frames - 1) * states;
		for (int j = 1; j <= cand_count[frames - 1]; ++j)
			if (last[j] < last[state])
				state = j;
		for (int t = frames - 1; t >= 0; --t) {
			path[t] = state;
			const value *cc = cand_corr + t * cand_max, *cp = cand_pitch + t * cand_max;
			if (state) {
				pitch[t] = cp[state - 1];
				voicing[t] = cc[state - 1];
			} else {
				pitch[t] = 0;
				voicing[t] = cand_count[t] ? cc[0] : value(0);
			}
			state = back[t * states + state];
		}
	}
	// analyze the first length samples in audio, returns the number of frames or -1
	int analyze(int len)
	{
		if (len < 0 || len > audio_max)
			return -1;
		length = len;
		frames = length ? length / hop + 1 : 0;
		highpass();
		for (int t = 0; t < frames; ++t) {
			candidates(t);
			measure(t);
			spectrum(t);
			paint(t);
		}
		track();
		for (int t = 0; t < frames; ++t) {
			spectrum(t);
			harmonize(t);
			smooth(t);
			mixture(t);
		}
		steady(mix_steady);
		return frames;
	}
};

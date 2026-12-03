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

template <typename value, typename cmplx, int rate>
struct Voice
{
	static_assert(rate % 100 == 0, "rate must be a multiple of 100 Hz");
	static constexpr int pow2(int n)
	{
		int p = 1;
		while (p < n)
			p *= 2;
		return p;
	}
	// a frame every 10 ms
	static const int hop = rate / 100;
	static const int seconds_max = 60;
	static const int audio_max = rate * seconds_max;
	static const int frames_max = audio_max / hop + 1;
	// the range of the pitch search
	static const int f0_min = 50, f0_max = 500;
	static const int lag_min = rate / f0_max, lag_max = rate / f0_min;
	// the normalized cross correlation compares 25 ms with the same 25 ms up to lag_max later
	static const int corr_len = rate / 40;
	static const int corr_fft = pow2(corr_len + lag_max + 2);
	// the spectrum of 40 ms, long enough to resolve the harmonics of most voices
	static const int spec_len = rate / 25;
	static const int spec_fft = pow2(spec_len);
	static const int bins = spec_fft / 2;
	static const int harm_max = rate / 2 / f0_min;
	static const int cand_max = 8;
	static const int states = cand_max + 1;
	// the spectrogram maps this many dB below a full scale sine to 0 .. 255
	static constexpr value spec_range = 100;

	// the costs of the pitch tracker, in units of the normalized cross correlation
	// the costs of a voiced frame favour shorter lags by up to lag_weight, against doubling the period
	static constexpr value lag_weight = 0.3;
	// the cost of an unvoiced frame, on top of the best correlation of that frame
	static constexpr value unvoiced_bias = 0.1;
	// the cost of a change of pitch per octave between consecutive frames
	static constexpr value octave_cost = 2;
	// the cost of starting or ending a voiced stretch
	static constexpr value voicing_cost = 0.3;
	// an unvoiced stretch remembers the pitch before it, so a voiced stretch after it pays for a change of pitch too,
	// less the longer the unvoiced stretch, down to nothing after this many frames
	static const int pitch_memory = 20;
	// frames this many dB below the loudest frame are silence, and voicing them costs silence_cost more
	static constexpr value silence_dB = 50, silence_cost = 1;
	// candidates need at least this much correlation
	static constexpr value corr_min = 0.3;

	DSP::FastFourierTransform<corr_fft, cmplx, -1> corr_fwd;
	DSP::FastFourierTransform<corr_fft, cmplx, 1> corr_bwd;
	DSP::FastFourierTransform<spec_fft, cmplx, -1> spec_fwd;
	DSP::Hann<value> hann;
	value win[spec_len], win_sum, win_pow;
	cmplx tmp0[corr_fft], tmp1[corr_fft], tmp2[corr_fft];
	cmplx stmp[spec_fft], sfreq[spec_fft];
	value nccf[lag_max + 2];
	value power[bins];

	value audio[audio_max];
	// the audio for the pitch search, without what is below about 100 Hz, such as mains hum,
	// while the harmonics above it still show the period of the lowest voices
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

	Voice() : length(0), frames(0)
	{
		win_sum = win_pow = 0;
		for (int i = 0; i < spec_len; ++i) {
			win[i] = hann(i + 1, spec_len + 2);
			win_sum += win[i];
			win_pow += win[i] * win[i];
		}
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
		DSP::BiquadCascade<value, value, 4> hp;
		hp.highpass(100, rate);
		for (int i = 0; i < length; ++i)
			filtered[i] = hp(audio[i]);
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
			count = std::min(harm_max, int((rate / 2 - f0 / 2) / f0));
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
			if (pitch[t] > 0)
				spectrum(t);
			harmonize(t);
		}
		return frames;
	}
};

/*
Voice synthesis from the analysis: harmonics for voiced frames and shaped noise for unvoiced ones

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#pragma once

#include "voice.hh"
#include "sincos.hh"
#include "exp.hh"

template <typename value, typename cmplx, int rate>
struct Synth
{
	typedef Voice<value, cmplx, rate> voice_type;
	static const int hop = voice_type::hop;
	static const int audio_max = voice_type::audio_max;
	static const int harm_max = voice_type::harm_max;
	static const int bins = voice_type::bins;
	static const int spec_fft = voice_type::spec_fft;
	// the noise of each frame is as long as the spectrum it was measured with, four hops, so it doesn't smear the spectrum
	// more than the analysis did, overlap added with a sine window over a square root of two, whose squares add up to one
	static const int noise_len = 4 * hop;
	static_assert(noise_len <= spec_fft, "noise must fit into the transform");
	DSP::FastFourierTransform<spec_fft, cmplx, 1> bwd;
	cmplx fdom[spec_fft], tdom[spec_fft];
	value noise_win[noise_len];
	// a fixed random phase for each harmonic, so they don't all peak at once
	cmplx offset[harm_max];
	// the amplitudes of the harmonics at the frames before and after the current sample
	value amp0[harm_max], amp1[harm_max];
	value audio[audio_max];
	int length;
	unsigned seed;
	// the level of the noise above the band of the envelope in dB against the top of the envelope, none at or below hiss_off
	static constexpr value hiss_off = -100;
	value hiss;

	Synth() : length(0), seed(1), hiss(0)
	{
		for (int i = 0; i < noise_len; ++i)
			noise_win[i] = DSP::sin(DSP::Const<value>::Pi() * (i + value(0.5)) / noise_len) * DSP::Const<value>::InvSqrtTwo();
		for (int k = 0; k < harm_max; ++k) {
			value phase = DSP::Const<value>::TwoPi() * uniform();
			offset[k] = cmplx(DSP::cos(phase), DSP::sin(phase));
		}
	}
	// xorshift32, uniform from 0 to 1
	value uniform()
	{
		seed ^= seed << 13;
		seed ^= seed >> 17;
		seed ^= seed << 5;
		return value(seed) / value(4294967296.0);
	}
	static value amplitude(value dB)
	{
		return DSP::exp10(dB / 20);
	}
	// the pitch to synthesize frame t with, zero when unvoiced
	static value target(const voice_type &voice, int t, value monotone)
	{
		value f0 = voice.pitch[t];
		if (f0 <= 0)
			return 0;
		return monotone > 0 ? monotone : f0;
	}
	// the amplitudes at the harmonics of pitch f of frame t, from its smooth envelope: the density at each harmonic,
	// spread over f Hz, so a lower pitch gets more but smaller harmonics of about the same power
	static void envelope(value *amp, const voice_type &voice, int t, value f, int count)
	{
		if (voice.pitch[t] <= 0) {
			for (int k = 0; k < count; ++k)
				amp[k] = 0;
			return;
		}
		value density = voice.density(f);
		for (int k = 0; k < count; ++k) {
			// the noise() of the frame adds the rest of the power
			value share = voice.mix_at(t, (k + 1) * f);
			amp[k] = std::sqrt(share) * amplitude(voice.envelope_at(t, (k + 1) * f) - density);
		}
	}
	// noise with the smooth envelope of frame t, overlap added around its center, of voiced frames only the share
	// of the power that isn't harmonic
	void noise(const voice_type &voice, int t)
	{
		const value bin = value(rate) / spec_fft;
		for (int i = 0; i < spec_fft; ++i)
			fdom[i] = 0;
		value power = 0;
		// above the band of the envelope, all noise at hiss dB against its top, falling 6 dB per octave: without it, a
		// voice recorded close sounded unnatural, as if warbling, and carrying the hiss on to half the rate took that
		// away, as the reverberation of a recording further away did
		for (int i = 1; i < bins; ++i) {
			value f = i * bin;
			bool above = f >= voice_type::band_max;
			if (above && hiss <= hiss_off)
				break;
			value dB = voice.envelope_at(t, f) + (above ? hiss - value(6.0205999132796239) * DSP::log2(f / voice_type::band_max) : 0);
			value share = voice.pitch[t] > 0 && !above ? 1 - voice.mix_at(t, f) : 1;
			power += share * DSP::exp10(dB / 10);
			value mag = std::sqrt(share) * amplitude(dB);
			value phase = DSP::Const<value>::TwoPi() * uniform();
			fdom[i] = cmplx(mag * DSP::cos(phase), mag * DSP::sin(phase));
			fdom[spec_fft - i] = conj(fdom[i]);
		}
		bwd(tdom, fdom);
		value sum = 0;
		for (int i = 0; i < noise_len; ++i)
			sum += tdom[i].real() * tdom[i].real();
		// the envelope shows a bin of noise as 4 |X|^2 / sum(win)^2, and the mean square of a frame is the sum of
		// |X|^2 over both sides, over the length of the transform and over sum(win^2)
		value target = power * voice.win_sum * voice.win_sum / (2 * spec_fft * voice.win_pow);
		value scale = std::sqrt(target * noise_len / std::max(sum, value(1e-30)));
		int start = t * hop - noise_len / 2;
		for (int i = 0; i < noise_len; ++i) {
			int n = start + i;
			if (0 <= n && n < length)
				audio[n] += scale * noise_win[i] * tdom[i].real();
		}
	}
	// the harmonics from the center of frame t to that of frame t + 1, with the pitch and amplitudes linear in between
	cmplx harmonics(const voice_type &voice, int t, value monotone, cmplx phasor)
	{
		int frames = voice.frames;
		int u = std::min(t + 1, frames - 1);
		value f0 = target(voice, t, monotone), f1 = target(voice, u, monotone);
		if (f0 <= 0 && f1 <= 0)
			return phasor;
		// a voiced frame next to an unvoiced one fades in or out at its own pitch
		if (f0 <= 0)
			f0 = f1;
		if (f1 <= 0)
			f1 = f0;
		int count = std::min(harm_max, int(voice_type::band_max / std::max(f0, f1)));
		envelope(amp0, voice, t, f0, count);
		envelope(amp1, voice, u, f1, count);
		int begin = std::max(t * hop, 0), end = std::min(t * hop + hop, length);
		for (int n = begin; n < end; ++n) {
			value frac = value(n - t * hop) / hop;
			value f = f0 + frac * (f1 - f0);
			cmplx step(DSP::cos(DSP::Const<value>::TwoPi() * f / rate), DSP::sin(DSP::Const<value>::TwoPi() * f / rate));
			phasor *= step;
			// keep the phasor on the unit circle
			phasor /= abs(phasor);
			cmplx z = phasor;
			value sum = 0;
			for (int k = 0; k < count; ++k) {
				value a = amp0[k] + frac * (amp1[k] - amp0[k]);
				sum += a * (z * offset[k]).real();
				z *= phasor;
			}
			audio[n] += sum;
		}
		return phasor;
	}
	// synthesize as many samples as the voice analyzed, with the pitch of all voiced frames at monotone Hz,
	// or as analyzed when monotone is zero, returns the number of samples
	int synthesize(const voice_type &voice, value monotone)
	{
		length = voice.length;
		seed = 1;
		if (monotone > 0)
			monotone = std::min(std::max(monotone, value(voice_type::f0_min)), value(voice_type::f0_max));
		for (int n = 0; n < length; ++n)
			audio[n] = 0;
		cmplx phasor(1, 0);
		for (int t = 0; t < voice.frames; ++t) {
			noise(voice, t);
			phasor = harmonics(voice, t, monotone, phasor);
		}
		return length;
	}
};

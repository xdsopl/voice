/*
Voice analysis WebAssembly module

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#include "voice.hh"
#include "synth.hh"
#include "codec.hh"

typedef float value;
typedef DSP::Complex<value> cmplx;
typedef Voice<value, cmplx, RATE> voice_type;
static voice_type voice;
static Synth<value, cmplx, RATE> synth;
static Codec<value, cmplx, RATE> codec;
/* the pitch, envelope and mix of the analysis, while the decoder overwrites them for the synthesis */
static float kept_pitch[voice_type::frames_max], kept_envelope[voice_type::frames_max * voice_type::bands];
static float kept_mix[voice_type::frames_max * voice_type::mix_bands];

/* the buffers are returned as addresses into the memory of the module, for typed arrays on memory.buffer */
extern "C" {

__attribute__((visibility("default")))
int sample_rate() { return RATE; }

__attribute__((visibility("default")))
int hop_length() { return voice_type::hop; }

__attribute__((visibility("default")))
int audio_max() { return voice_type::audio_max; }

__attribute__((visibility("default")))
int bin_count() { return voice_type::bins; }

__attribute__((visibility("default")))
int harmonic_max() { return voice_type::harm_max; }

__attribute__((visibility("default")))
int candidate_max() { return voice_type::cand_max; }

__attribute__((visibility("default")))
float spectrogram_range() { return voice_type::spec_range; }

__attribute__((visibility("default")))
int band_count() { return voice_type::bands; }

/* the centers of the bands of the envelope in Hz */
__attribute__((visibility("default")))
float *band_centers() { return voice.band_center; }

/* the envelope and the mix go up to this many Hz, the synthesis has nothing above it */
__attribute__((visibility("default")))
int band_limit() { return voice_type::band_max; }

/* the input, written by JavaScript before analyze() */
__attribute__((visibility("default")))
float *audio() { return voice.audio; }

/* the number of frames, one every hop_length() samples, or -1 */
__attribute__((visibility("default")))
int analyze(int length) { return voice.analyze(length); }

/* per frame */
__attribute__((visibility("default")))
float *energy() { return voice.energy; }

__attribute__((visibility("default")))
float *pitch() { return voice.pitch; }

__attribute__((visibility("default")))
float *voicing() { return voice.voicing; }

__attribute__((visibility("default")))
int *candidate_count() { return voice.cand_count; }

__attribute__((visibility("default")))
int *harmonic_count() { return voice.harm_count; }

/* candidate_max() per frame */
__attribute__((visibility("default")))
float *candidate_pitch() { return voice.cand_pitch; }

__attribute__((visibility("default")))
float *candidate_corr() { return voice.cand_corr; }

/* harmonic_max() per frame */
__attribute__((visibility("default")))
float *harmonics() { return voice.harmonics; }

/* bin_count() per frame */
__attribute__((visibility("default")))
unsigned char *spectrogram() { return voice.spectrogram; }

__attribute__((visibility("default")))
int mix_band_count() { return voice_type::mix_bands; }

/* mix_band_count() per frame, the share of the power of each band that is harmonic, zero when unvoiced */
__attribute__((visibility("default")))
float *mix() { return voice.mix; }

/* band_count() per frame, the smooth envelope in dB on the scale of the spectrogram */
__attribute__((visibility("default")))
float *envelope() { return voice.envelope; }

/* the level of the hiss above the band of the envelope in dB against its top for all synthesis from now on, none at -100
   and below, 0 as it starts */
__attribute__((visibility("default")))
void set_hiss(float dB) { synth.hiss = dB; }

/* whether analyze() paints the spectrogram from now on, for the views, or leaves it as it was, as it starts, which saves
   a pass of the spectrum over all frames where only the coded voice is wanted */
__attribute__((visibility("default")))
void set_views(int on) { voice.views = on; }

/* the weights of the pitch and of the mix against the envelope for all coding from now on, 0 to 3, each one less leaving a
   plane of it to the envelope, 2 as it starts */
__attribute__((visibility("default")))
void set_weights(int pitch, int mix) { codec.pitch_weight = pitch; codec.mix_weight = mix; }

/* synthesize from the envelope and pitch of the latest analysis, with all voiced frames at monotone Hz, or as analyzed when monotone is zero,
   returns the number of samples in synthesis() */
/* the mix of the latest analysis with its noise scaled by noise, kept in kept_mix, and as it was again */
static void scale_noise(float noise)
{
	for (int i = 0; i < voice.frames * voice_type::mix_bands; ++i)
		kept_mix[i] = voice.mix[i];
	voice.scale_noise(noise);
}
static void restore_noise()
{
	for (int i = 0; i < voice.frames * voice_type::mix_bands; ++i)
		voice.mix[i] = kept_mix[i];
}

/* with the noise of voiced frames at noise times its share, all harmonic at zero and as analyzed at one */
__attribute__((visibility("default")))
int synthesize(float monotone, float noise)
{
	scale_noise(noise);
	int count = synth.synthesize(voice, monotone);
	restore_noise();
	return count;
}

__attribute__((visibility("default")))
float *synthesis() { return synth.audio; }

/* code the latest analysis with at most bitrate bits per second, with all voiced frames at monotone Hz, or as analyzed
   when monotone is zero, and their noise at noise times its share: a pitch that doesn't move and less noise cost
   less and leave their bits to the envelope, returns the number of bytes in coded(), the analysis stays as it was */
__attribute__((visibility("default")))
int encode(int bitrate, float monotone, float noise)
{
	int capacity = int((long long)bitrate * voice.length / RATE / 8);
	scale_noise(noise);
	for (int t = 0; t < voice.frames; ++t) {
		kept_pitch[t] = voice.pitch[t];
		if (monotone > 0 && voice.pitch[t] > 0)
			voice.pitch[t] = monotone;
	}
	int bytes = codec.encode(voice, capacity);
	for (int t = 0; t < voice.frames; ++t)
		voice.pitch[t] = kept_pitch[t];
	restore_noise();
	return bytes;
}

__attribute__((visibility("default")))
unsigned char *coded() { return codec.data; }

/* the most bytes coded() holds */
__attribute__((visibility("default")))
int coded_max() { return codec.bytes_max; }

/* decode the first bytes of coded(), written by JavaScript, and synthesize them as they are, returns the number of samples
   in synthesis(), or -1 when they are too few or no voice, the analysis is lost and wants the synthesis analyzed */
__attribute__((visibility("default")))
int decode(int bytes)
{
	if (!codec.decode(&voice, bytes))
		return -1;
	return synth.synthesize(voice, 0);
}

/* synthesize like synthesize() from the first bytes of coded() instead, returns the number of samples in synthesis(),
   or -1 when they are too few, the analysis stays as it was */
__attribute__((visibility("default")))
int synthesize_coded(float monotone, int bytes)
{
	int frames = voice.frames, length = voice.length;
	for (int t = 0; t < frames; ++t)
		kept_pitch[t] = voice.pitch[t];
	for (int i = 0; i < frames * voice_type::bands; ++i)
		kept_envelope[i] = voice.envelope[i];
	for (int i = 0; i < frames * voice_type::mix_bands; ++i)
		kept_mix[i] = voice.mix[i];
	int count = codec.decode(&voice, bytes) ? synth.synthesize(voice, monotone) : -1;
	voice.frames = frames;
	voice.length = length;
	for (int t = 0; t < frames; ++t)
		voice.pitch[t] = kept_pitch[t];
	for (int i = 0; i < frames * voice_type::bands; ++i)
		voice.envelope[i] = kept_envelope[i];
	for (int i = 0; i < frames * voice_type::mix_bands; ++i)
		voice.mix[i] = kept_mix[i];
	return count;
}

}

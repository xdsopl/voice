/*
Voice analysis WebAssembly module

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#include "voice.hh"
#include "synth.hh"

typedef float value;
typedef DSP::Complex<value> cmplx;
typedef Voice<value, cmplx, RATE> voice_type;
static voice_type voice;
static Synth<value, cmplx, RATE> synth;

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

/* band_count() per frame, the smooth envelope in dB on the scale of the spectrogram */
__attribute__((visibility("default")))
float *envelope() { return voice.envelope; }

/* synthesize from the envelope and pitch of the latest analysis, with all voiced frames at monotone Hz, or as analyzed when monotone is zero,
   returns the number of samples in synthesis() */
__attribute__((visibility("default")))
int synthesize(float monotone) { return synth.synthesize(voice, monotone); }

__attribute__((visibility("default")))
float *synthesis() { return synth.audio; }

}

/*
Voice analysis WebAssembly module

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#include "voice.hh"

typedef float value;
typedef DSP::Complex<value> cmplx;
typedef Voice<value, cmplx, RATE> voice_type;
static voice_type voice;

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

}

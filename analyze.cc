/*
Voice analysis of a WAV file

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#include <iostream>
#include <iomanip>
#include <cstdlib>
#include "voice.hh"
#include "synth.hh"
#include "codec.hh"
#include "wav.hh"
#include "pcm.hh"

template <typename value, typename cmplx, int rate>
int analyze(DSP::ReadPCM<value> *pcm, const char *output_name, value monotone, int bitrate, value noise, value hiss)
{
	typedef Voice<value, cmplx, rate> voice_type;
	auto *voice = new voice_type();
	int channels = pcm->channels();
	if (channels < 1 || channels > 16) {
		std::cerr << "Unsupported number of channels " << channels << "." << std::endl;
		return 1;
	}
	value frame[16];
	int length = 0;
	while (length < voice_type::audio_max) {
		pcm->read(frame, 1);
		if (!pcm->good())
			break;
		value sum = 0;
		for (int c = 0; c < channels; ++c)
			sum += frame[c];
		voice->audio[length++] = sum / channels;
	}
	if (length == voice_type::audio_max)
		std::cerr << "only the first " << voice_type::seconds_max << " seconds" << std::endl;
	int frames = voice->analyze(length);
	int voiced = 0;
	std::cout << std::fixed;
	for (int t = 0; t < frames; ++t) {
		voiced += voice->pitch[t] > 0;
		std::cout << std::setprecision(2) << t / 100.
			<< " " << std::setprecision(2) << voice->pitch[t]
			<< " " << std::setprecision(3) << voice->voicing[t]
			<< " " << std::setprecision(1) << voice->energy[t]
			<< " " << voice->harm_count[t] << std::endl;
	}
	std::cerr << "frames: " << frames << ", voiced: " << voiced << std::endl;
	// the noise of the voiced frames scaled, for the synthesis and the encoder alike
	voice->scale_noise(noise);
	if constexpr (voice_type::band_max < 8000) {
		if (bitrate > 0) {
			std::cerr << "coding needs a rate of at least 16000 Hz" << std::endl;
			return 1;
		}
	} else if (output_name && bitrate > 0) {
		// the synthesis from what a decoder gets from bitrate bits per second, at most, coded at the monotone if given,
		// which leaves the bits of the pitch to the envelope
		if (monotone > 0)
			for (int t = 0; t < frames; ++t)
				if (voice->pitch[t] > 0)
					voice->pitch[t] = monotone;
		auto *codec = new Codec<value, cmplx, rate>();
		int capacity = int((long long)bitrate * length / rate / 8);
		int bytes = codec->encode(*voice, value(0.25), capacity);
		std::cerr << "coded: " << bytes << " bytes, " << int((long long)bytes * 8 * rate / std::max(length, 1)) << " bits per second" << std::endl;
		if (!codec->decode(voice, bytes)) {
			std::cerr << "too few bits to decode" << std::endl;
			return 1;
		}
		delete codec;
	}
	if (output_name) {
		auto *synth = new Synth<value, cmplx, rate>();
		synth->hiss = hiss;
		synth->synthesize(*voice, monotone);
		DSP::WriteWAV<value> output_file(output_name, rate, 32, 1);
		output_file.write(synth->audio, synth->length);
		delete synth;
	}
	delete voice;
	return 0;
}

int main(int argc, char **argv)
{
	if (argc < 2 || argc > 7) {
		std::cerr << "usage: " << argv[0] << " INPUT.wav [OUTPUT.wav [MONOTONE [BITRATE [NOISE [HISS]]]]]" << std::endl;
		std::cerr << "prints a line per 10 ms: seconds, pitch in Hz (zero when unvoiced), voicing, energy in dB and the number of harmonics" << std::endl;
		std::cerr << "and writes the synthesis to OUTPUT.wav, with all voiced frames at MONOTONE Hz if not zero," << std::endl;
		std::cerr << "from the voice coded with at most BITRATE bits per second if not zero," << std::endl;
		std::cerr << "with the noise of voiced frames at NOISE times its share, from 0 for all harmonic to 1 as analyzed, 0.5 by default," << std::endl;
		std::cerr << "and the hiss above 8 kHz at HISS dB against the top of the envelope, 0 by default, none at -100" << std::endl;
		return 1;
	}
	const char *output_name = argc > 2 ? argv[2] : nullptr;
	float monotone = argc > 3 ? std::atof(argv[3]) : 0;
	int bitrate = argc > 4 ? std::atoi(argv[4]) : 0;
	float noise = argc > 5 ? std::atof(argv[5]) : 0.5;
	float hiss = argc > 6 ? std::atof(argv[6]) : 0;
	const char *input_name = argv[1];
	if (input_name[0] == '-' && input_name[1] == 0)
		input_name = "/dev/stdin";
	DSP::ReadWAV<float> input_file(input_name);
	if (!input_file.good()) {
		std::cerr << "Couldn't open file \"" << input_name << "\" for reading." << std::endl;
		return 1;
	}
	typedef float value;
	typedef DSP::Complex<value> cmplx;
	switch (input_file.rate()) {
	case 8000:
		return analyze<value, cmplx, 8000>(&input_file, output_name, monotone, bitrate, noise, hiss);
	case 16000:
		return analyze<value, cmplx, 16000>(&input_file, output_name, monotone, bitrate, noise, hiss);
	case 44100:
		return analyze<value, cmplx, 44100>(&input_file, output_name, monotone, bitrate, noise, hiss);
	case 48000:
		return analyze<value, cmplx, 48000>(&input_file, output_name, monotone, bitrate, noise, hiss);
	}
	std::cerr << "Unsupported sample rate " << input_file.rate() << ", only 8000, 16000, 44100 and 48000 Hz." << std::endl;
	return 1;
}

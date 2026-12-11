/*
Voice analysis of a WAV file

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#include <iostream>
#include <iomanip>
#include <fstream>
#include <cstdlib>
#include <cstring>
#include "voice.hh"
#include "synth.hh"
#include "codec.hh"
#include "wav.hh"
#include "pcm.hh"

// whether a file is a coded voice, by the end of its name
static bool coded_name(const char *name)
{
	int n = std::strlen(name);
	return n >= 6 && !std::strcmp(name + n - 6, ".voice");
}

// the bytes of a coded voice as the decoder reads them
static bool write_coded(const char *name, const uint8_t *data, int bytes)
{
	std::ofstream file(name, std::ios::binary);
	file.write(reinterpret_cast<const char *>(data), bytes);
	if (!file) {
		std::cerr << "Couldn't write file \"" << name << "\"." << std::endl;
		return false;
	}
	return true;
}

// a line per frame: seconds, pitch in Hz (zero when unvoiced), voicing, energy in dB and the number of harmonics
template <typename voice_type>
void print(const voice_type *voice, int frames)
{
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
}

template <typename value, typename cmplx, int rate>
int analyze(DSP::ReadPCM<value> *pcm, const char *output_name, value monotone, int bitrate, value noise, value hiss, int weight)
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
	print(voice, frames);
	// the noise of the voiced frames scaled, for the synthesis and the encoder alike
	voice->scale_noise(noise);
	bool coded = output_name && coded_name(output_name);
	if constexpr (voice_type::band_max < 8000) {
		if (bitrate > 0 || coded) {
			std::cerr << "coding needs a rate of at least 16000 Hz" << std::endl;
			return 1;
		}
	} else if (output_name && (bitrate > 0 || coded)) {
		// the synthesis from what a decoder gets from bitrate bits per second, at most, coded at the monotone if given,
		// which leaves the bits of the pitch to the envelope, or the coded bytes themselves, all of the voice without a bitrate
		if (monotone > 0)
			for (int t = 0; t < frames; ++t)
				if (voice->pitch[t] > 0)
					voice->pitch[t] = monotone;
		auto *codec = new Codec<value, cmplx, rate>();
		codec->pitch_weight = weight;
		int capacity = bitrate > 0 ? int((long long)bitrate * length / rate / 8) : codec->bytes_max;
		int bytes = codec->encode(*voice, capacity);
		std::cerr << "coded: " << bytes << " bytes, " << int((long long)bytes * 8 * rate / std::max(length, 1)) << " bits per second" << std::endl;
		if (coded) {
			bool good = write_coded(output_name, codec->data, bytes);
			delete codec;
			delete voice;
			return good ? 0 : 1;
		}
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

// a coded voice, peeled to the first bytes an encoder at bitrate writes over its length if not zero, as the page does,
// decoded at rate and synthesized, written to output_name as a WAV file, or those bytes as they are to a coded one,
// and the synthesis analyzed and printed, in place of an original
template <typename value, typename cmplx, int rate>
int decode(const char *input_name, const char *output_name, value monotone, int bitrate, value hiss)
{
	typedef Voice<value, cmplx, rate> voice_type;
	auto *codec = new Codec<value, cmplx, rate>();
	std::ifstream input_file(input_name, std::ios::binary);
	if (!input_file) {
		std::cerr << "Couldn't open file \"" << input_name << "\" for reading." << std::endl;
		return 1;
	}
	input_file.read(reinterpret_cast<char *>(codec->data), codec->bytes_max);
	int bytes = input_file.gcount();
	auto *voice = new voice_type();
	if (!codec->decode(voice, bytes)) {
		std::cerr << "not a coded voice, or too little of one" << std::endl;
		return 1;
	}
	if (bitrate > 0) {
		int peeled = std::min(bytes, std::max(int((long long)bitrate * voice->length / rate / 8), 1));
		std::cerr << "peeled: " << peeled << " of " << bytes << " bytes" << std::endl;
		if (peeled < bytes && !codec->decode(voice, peeled)) {
			std::cerr << "too few bits to decode" << std::endl;
			return 1;
		}
		bytes = peeled;
	}
	std::cerr << "decoded: " << bytes << " bytes, " << int((long long)bytes * 8 * rate / std::max(voice->length, 1)) << " bits per second" << std::endl;
	if (output_name && coded_name(output_name) && !write_coded(output_name, codec->data, bytes))
		return 1;
	delete codec;
	auto *synth = new Synth<value, cmplx, rate>();
	synth->hiss = hiss;
	int length = synth->synthesize(*voice, monotone);
	if (output_name && !coded_name(output_name)) {
		DSP::WriteWAV<value> output_file(output_name, rate, 32, 1);
		output_file.write(synth->audio, length);
	}
	for (int i = 0; i < length; ++i)
		voice->audio[i] = synth->audio[i];
	delete synth;
	print(voice, voice->analyze(length));
	delete voice;
	return 0;
}

int main(int argc, char **argv)
{
	if (argc < 2 || argc > 8) {
		std::cerr << "usage: " << argv[0] << " INPUT.wav [OUTPUT.wav [MONOTONE [BITRATE [NOISE [HISS [WEIGHT]]]]]]" << std::endl;
		std::cerr << "prints a line per 10 ms: seconds, pitch in Hz (zero when unvoiced), voicing, energy in dB and the number of harmonics" << std::endl;
		std::cerr << "and writes the synthesis to OUTPUT.wav, with all voiced frames at MONOTONE Hz if not zero," << std::endl;
		std::cerr << "from the voice coded with at most BITRATE bits per second if not zero," << std::endl;
		std::cerr << "with the noise of voiced frames at NOISE times its share, from 0 for all harmonic to 1 as analyzed, 0.5 by default," << std::endl;
		std::cerr << "and the hiss above 8 kHz at HISS dB against the top of the envelope, 0 by default, none at -100," << std::endl;
		std::cerr << "or the coded voice to OUTPUT.voice, all of it without BITRATE," << std::endl;
		std::cerr << "coding the pitch at WEIGHT against the envelope, from 0 to 3, 2 by default, each one less leaving a plane of it to the envelope" << std::endl;
		std::cerr << "usage: " << argv[0] << " INPUT.voice [OUTPUT.wav [MONOTONE [BITRATE [NOISE [HISS [RATE]]]]]]" << std::endl;
		std::cerr << "decodes the coded voice at RATE Hz, 16000, 44100 or 48000, 48000 by default, peeled to BITRATE bits per second if not zero," << std::endl;
		std::cerr << "writes its synthesis to OUTPUT.wav, or the peeled bytes to OUTPUT.voice, and prints the analysis of that synthesis," << std::endl;
		std::cerr << "NOISE is ignored, as the coded voice has its own" << std::endl;
		return 1;
	}
	const char *output_name = argc > 2 ? argv[2] : nullptr;
	float monotone = argc > 3 ? std::atof(argv[3]) : 0;
	int bitrate = argc > 4 ? std::atoi(argv[4]) : 0;
	float noise = argc > 5 ? std::atof(argv[5]) : 0.5;
	float hiss = argc > 6 ? std::atof(argv[6]) : 0;
	const char *input_name = argv[1];
	typedef float value;
	typedef DSP::Complex<value> cmplx;
	if (coded_name(input_name)) {
		int rate = argc > 7 ? std::atoi(argv[7]) : 48000;
		switch (rate) {
		case 16000:
			return decode<value, cmplx, 16000>(input_name, output_name, monotone, bitrate, hiss);
		case 44100:
			return decode<value, cmplx, 44100>(input_name, output_name, monotone, bitrate, hiss);
		case 48000:
			return decode<value, cmplx, 48000>(input_name, output_name, monotone, bitrate, hiss);
		}
		std::cerr << "Unsupported sample rate " << rate << ", only 16000, 44100 and 48000 Hz for a coded voice." << std::endl;
		return 1;
	}
	int weight = argc > 7 ? std::atoi(argv[7]) : 2;
	if (weight < 0 || weight > 3) {
		std::cerr << "WEIGHT goes from 0 to 3." << std::endl;
		return 1;
	}
	if (input_name[0] == '-' && input_name[1] == 0)
		input_name = "/dev/stdin";
	DSP::ReadWAV<float> input_file(input_name);
	if (!input_file.good()) {
		std::cerr << "Couldn't open file \"" << input_name << "\" for reading." << std::endl;
		return 1;
	}
	switch (input_file.rate()) {
	case 8000:
		return analyze<value, cmplx, 8000>(&input_file, output_name, monotone, bitrate, noise, hiss, weight);
	case 16000:
		return analyze<value, cmplx, 16000>(&input_file, output_name, monotone, bitrate, noise, hiss, weight);
	case 44100:
		return analyze<value, cmplx, 44100>(&input_file, output_name, monotone, bitrate, noise, hiss, weight);
	case 48000:
		return analyze<value, cmplx, 48000>(&input_file, output_name, monotone, bitrate, noise, hiss, weight);
	}
	std::cerr << "Unsupported sample rate " << input_file.rate() << ", only 8000, 16000, 44100 and 48000 Hz." << std::endl;
	return 1;
}

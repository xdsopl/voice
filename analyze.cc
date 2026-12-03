/*
Voice analysis of a WAV file

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#include <iostream>
#include <iomanip>
#include "voice.hh"
#include "wav.hh"
#include "pcm.hh"

template <typename value, typename cmplx, int rate>
int analyze(DSP::ReadPCM<value> *pcm)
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
	delete voice;
	return 0;
}

int main(int argc, char **argv)
{
	if (argc != 2) {
		std::cerr << "usage: " << argv[0] << " INPUT.wav" << std::endl;
		std::cerr << "prints a line per 10 ms: seconds, pitch in Hz (zero when unvoiced), voicing, energy in dB and the number of harmonics" << std::endl;
		return 1;
	}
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
		return analyze<value, cmplx, 8000>(&input_file);
	case 16000:
		return analyze<value, cmplx, 16000>(&input_file);
	}
	std::cerr << "Unsupported sample rate " << input_file.rate() << ", only 8000 and 16000 Hz." << std::endl;
	return 1;
}

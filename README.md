### VOICE analyzer

Analyzes a whole recording of a voice the way a harmonic speech codec sees it: the pitch, the voicing, the energy and the amplitude of each harmonic every 10 ms, and shows them over a spectrogram.
It also synthesizes the voice back from that analysis, as it is or with all of it at one pitch, a monotone, or from what a decoder gets of the voice coded into as few as 125 bits per second.
The coded voice can be cut anywhere: one coded at 4000 bits per second holds every lower bitrate, byte for byte as the encoder writes it, and the page peels it to any of them while it plays.
This is the analysis and synthesis of a codec, for looking at and playing with voices, and for experiments with coding.

The analysis is C++ compiled to WebAssembly, without Emscripten and without libc, and the page around it is plain JavaScript, like [ROBUSTO](https://github.com/aicodix/robusto).

Try it in the browser: [xdsopl.github.io/voice](https://xdsopl.github.io/voice/)

### Building

It needs [aicodix/dsp](https://github.com/aicodix/dsp) as a sibling checkout:

```
git clone https://github.com/aicodix/dsp.git
git clone https://github.com/xdsopl/voice.git
cd voice
make
```

If libc++ is not installed, build with `make CXX="g++ -march=native"`.

`make wasm` builds the modules `voice_16000.wasm`, `voice_44100.wasm` and `voice_48000.wasm` with clang for `wasm32`, and `make webserver` serves the page on http://127.0.0.1:8080/index.html.

### Native analysis

The native program analyzes a WAV file at 8000, 16000, 44100 or 48000 Hz and prints a line every 10 ms: the time, the pitch in Hz (zero when unvoiced), the voicing, the energy in dB of a full scale sine and the number of harmonics:

```
./analyze voice.wav
```

With a second file name, it also writes the synthesis from the analysis as a 32 bit float WAV, and with a pitch in Hz after it, all voiced frames at that pitch:

```
./analyze voice.wav robot.wav 140
```

And with a bitrate after the pitch, the synthesis from the voice coded with at most that many bits per second, at 16000 Hz or more, here as analyzed at 1200 bits per second:

```
./analyze voice.wav coded.wav 0 1200
```

And with a share of the noise after the bitrate, from 0 for all harmonic to 1 as analyzed, 0.5 by default, which sounds less rough and leaves bits to the envelope, here the synthesis and the coded voice with all of the noise, which takes more bits:

```
./analyze voice.wav coded.wav 0 1200 1
```

And with a hiss after the noise, the level of the noise above 8 kHz in dB against the top of the envelope, 0 by default, none at -100, here 6 dB louder:

```
./analyze voice.wav coded.wav 0 1200 0.5 6
```

With an output file ending in `.voice`, it writes the coded voice itself, the bytes the page saves and opens, here at 4000 bits per second, and all of it without a bitrate:

```
./analyze voice.wav voice.voice 0 4000
```

And with an input file ending in `.voice`, it decodes it, at 48000 Hz or at the rate after the hiss, writes the synthesis and prints the analysis of that synthesis, as the page does, here peeled to 500 bits per second at 16000 Hz, with the noise left as it was coded:

```
./analyze voice.voice decoded.wav 0 500 0.5 0 16000
```

Peeled into another `.voice` file, it writes just those first bytes:

```
./analyze voice.voice voice_500.voice 0 500
```

Convert other files with sox or ffmpeg, for example:

```
sox input.ogg -c 1 -r 48000 -b 16 voice.wav
```

`make check` runs `check.mjs` with Node.js at 16000, 44100 and 48000 Hz: it analyzes a synthetic voice of known pitch, gliding over two octaves with a pause of noise and mains hum, with the module and with the native program, and checks the pitch, the voicing and that both agree. It then analyzes the synthesis, as analyzed, at a monotone of 120 Hz, coded with 1000 bits per second and both, and checks that it gives the same voicing and energy, and the same pitch or the monotone, and that decoding the coded bytes alone synthesizes the same, and that the examples still decode, whole and peeled to 500 bits per second, and that the native program peels and decodes them as the module does and writes a coded voice the module decodes. Then `check_version.mjs` checks the version of the page.

### How it works

* The audio loses DC and rumble below about 20 Hz.
* Every 10 ms, the normalized cross correlation of 25 ms of audio with the same 25 ms up to 20 ms later, computed with FFTs, gives up to eight candidates for the period of the pitch from 50 to 500 Hz, refined with a parabola through the peaks. The correlation runs on a copy without what is below 100 Hz, so mains hum doesn't look like a voice, while the harmonics still show the period of the lowest voices, and without what is above 8 kHz, so hiss doesn't hide it.
* Dynamic programming over the whole recording picks the path through the candidates, or unvoiced, of least cost: a voiced frame costs less for higher correlation and slightly less for shorter periods, against doubling the period, an unvoiced frame costs as much as its best correlation, a change of pitch costs by the octave, starting or ending a voiced stretch costs a little, and voicing frames 50 dB below the loudest costs more.
* The power spectrum of 40 ms with a Hann window, zero padded to bins of 12.5 Hz, gives the spectrogram, and for voiced frames the amplitude of each harmonic from the power of the bins within half the pitch around it.
* A smooth envelope of 32 values per frame, in bands of equal width on the mel scale up to 8 kHz, the band of a wide band speech codec, describes both kinds of frame: the curve through the harmonics of voiced frames, and the power spectrum of unvoiced ones, as a density, so a harmonic counts as its power spread over the pitch.
* Voiced frames also get a mix of harmonics and noise in 8 bands, as in MELP: the correlation of 15 ms with the same 15 ms a period later, in each band, is the share of its power that is harmonic. Real voices are harmonic below about 1 kHz and mostly noise above 4 kHz.
* The synthesis uses only the pitch, the envelope and the mix. It sums the harmonics of voiced frames with a fixed random phase each, their amplitudes from the envelope and their share of the mix, with the pitch and the amplitudes linear from one frame to the next, and fades them in and out next to unvoiced frames. Noise with the envelope, 40 ms of it overlap added with a sine window, makes the rest: all of unvoiced frames, and what the mix leaves of voiced ones, and above 8 kHz, at 44100 and 48000 Hz, it carries on at the level of the top of the envelope, falling 6 dB per octave.
* For a monotone, the harmonics at the new pitch take their amplitudes from the same envelope, so the vowels stay where they were while the pitch doesn't move.
* The codec codes the whole recording at once: the voicing as runs, and the pitch, the mix of the voiced frames and the envelope, as images of one band, of 7 mix bands and of 32 bands by the frames, with the CDF 9/7 wavelet over time and, for the mix and the envelope, a DCT over their bands, all of it bit by bit through a binary arithmetic coder with adaptive contexts, as in [xdsopl/photo](https://github.com/xdsopl/photo). Nothing in it was trained on voices, so it favours no language: it starts from a few simple rules, the same for everybody, and learns from each voice as it goes how large its coefficients are at each level over time and in each band, and how its envelope changes where the voicing does. The next bit is always the one that brings the voice the closest for what it takes, whatever it belongs to, so cutting anywhere sets the bitrate, only that those of pauses, far from any voiced frame, come a bit plane later, and the decoder gets as much of the pitch, the mix and the envelope as there is. As fewer bits flatten the formants, the decoder sharpens them again with a postfilter, which expands the envelope of each frame in dB around its local mean, by more the fewer bits it got.
* The format of the coded voice is version 2, which takes about 18% fewer bytes than version 1 for the same distance of the envelope over the loud frames, 10 to 28% in each of 17 languages and accents at 500 bits per second, and can't decode it. It has no header, as the container it goes into knows it, and decodes at 16000, 44100 and 48000 Hz alike.

### The page

Listen to the microphone, with a meter of its peak level, and record while record or the space bar is held, cutting 20 ms after the press and before the release against their noise, with the delay of the sound to the page set where the browser doesn't know it, until stop listening, or open an audio file, up to 60 seconds, analyzed at 16000, 44100 or 48000 Hz without resampling: a WAV file at its own rate, anything else and the microphone at the rate of the output, either resampled to 48000 Hz when that is another rate.
Both are made louder unless louder is unticked, as a voice can come in quiet, such as from the microphone, which has no automatic gain. A coded voice stays as loud as it was coded.
A coded voice decodes at any of them.
The views show the spectrogram with the harmonics, the mix of harmonics and noise in each band of voiced frames, the tracked pitch with all the candidates, the energy, voicing and voiced frames, and the spectrum of the frame under the pointer with its harmonics, smooth envelope, pitch and the nearest note.
Click to set where playback starts, drag or use the wheel with shift to pan, the wheel to zoom and double click to see all.
Play the original recording, the decoded `.voice` file or the synthesis, with or without a monotone, which starts at the median pitch of the voice, as analyzed or coded with 125 to 4000 bits per second, and save any of them as WAV.
A monotone is coded as one: its pitch costs next to nothing, and leaves 100 to 165 bits per second more to the envelope.
The noise slider sets how much of the noise of voiced frames the synthesis and the coded voice keep, from all harmonic to as analyzed, half by default: less noise also leaves its bits to the envelope. The hiss slider sets the noise above 8 kHz, at 44100 and 48000 Hz, against the top of the envelope, from off to +12 dB, for the decoded `.voice` file and the synthesis alike: it costs no bits and the page keeps it. The original WAV group plays the recording or audio file as it is, the original VOICE group the opened `.voice` file, decoded at the hiss and peeled to the bitrate of its slider, from 125 to 4000 bits per second or off, all the way right, where an opened file starts, and the synthesis group what the module makes of the analysis.
Peeling keeps only the first bytes of the file, as many as that bitrate allows over its length: as the bits go from those worth the most to those worth the least, they are exactly the bytes an encoder at that bitrate writes, so a file coded at 4000 bits per second holds all the lower bitrates, and the slider plays any of them, while the views show the analysis of all of the file.
Save the coded voice as a `.voice` file of just those bytes, and open such a file, or one of the three examples of the author as Rick, as Roboto and saying "test one two", coded at 4000 bits per second and peeled to 500, 500 and 1000 when opened, the first of which the page opens with, to hear and see what a decoder gets of it: the page synthesizes it and analyzes that synthesis in place of an original, so saving it coded again codes the coded voice once more.
The footer shows the version of the page, a fingerprint of the files it runs from: in a checkout, `make version` or `node version.mjs` prints the same, and `node version.mjs` with a fingerprint finds the commits that have it.

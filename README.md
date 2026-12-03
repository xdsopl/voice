### VOICE analyzer

Analyzes a whole recording of a voice the way a harmonic speech codec sees it: the pitch, the voicing, the energy and the amplitude of each harmonic every 10 ms, and shows them over a spectrogram.
No quantization and no compression yet: this is the analysis front end, for looking at voices and for later experiments with harmonic synthesis and coding.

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

`make wasm` builds the module `voice_16000.wasm` with clang for `wasm32`, and `make webserver` serves the page on http://127.0.0.1:8080/index.html.

### Native analysis

The native program analyzes a WAV file at 8000 or 16000 Hz and prints a line every 10 ms: the time, the pitch in Hz (zero when unvoiced), the voicing, the energy in dB of a full scale sine and the number of harmonics:

```
./analyze voice.wav
```

Convert other files with sox or ffmpeg, for example:

```
sox input.ogg -c 1 -r 16000 -b 16 voice.wav
```

`make check` runs `check.mjs` with Node.js: it analyzes a synthetic voice of known pitch, gliding over two octaves with a pause of noise and mains hum, with the module and with the native program, and checks the pitch, the voicing and that both agree.

### How it works

* The audio loses DC and rumble below about 20 Hz.
* Every 10 ms, the normalized cross correlation of 25 ms of audio with the same 25 ms up to 20 ms later, computed with FFTs, gives up to eight candidates for the period of the pitch from 50 to 500 Hz, refined with a parabola through the peaks. The correlation runs on a copy without what is below 100 Hz, so mains hum doesn't look like a voice, while the harmonics still show the period of the lowest voices.
* Dynamic programming over the whole recording picks the path through the candidates, or unvoiced, of least cost: a voiced frame costs less for higher correlation and slightly less for shorter periods, against doubling the period, an unvoiced frame costs as much as its best correlation, a change of pitch costs by the octave, starting or ending a voiced stretch costs a little, and voicing frames 50 dB below the loudest costs more.
* The power spectrum of 40 ms with a Hann window gives the spectrogram, and for voiced frames the amplitude of each harmonic from the power of the bins within half the pitch around it.

### The page

Record from the microphone or open an audio file, which the browser resamples to 16000 Hz, up to 60 seconds.
The views show the spectrogram with the harmonics, the tracked pitch with all the candidates, the energy, voicing and voiced frames, and the spectrum of the frame under the pointer with its harmonics, pitch and the nearest note.
Click to set where playback starts, drag or use the wheel with shift to pan, the wheel to zoom and double click to see all.

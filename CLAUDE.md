# CLAUDE.md

VOICE, a C++17 voice analyzer: it analyzes a whole recording the way a
harmonic speech codec sees it, with the pitch, the voicing, the energy and the
amplitude of each harmonic every 10 ms, and shows them over a spectrogram in
the browser, and synthesizes the voice back from that, as it was or at one
pitch, a monotone, or from what a decoder gets of the voice coded into a
given number of bits: this is the analysis and synthesis of a harmonic codec,
for looking at and playing with voices, and for experiments with coding. See
README.md for usage and how it works.

## Layout

- `voice.hh`: the `Voice` struct, templated on value, complex and sample rate,
  which does all of the analysis in `analyze()`: a high pass, the pitch
  candidates of each frame in `candidates()`, the energy in `measure()`, the
  power spectrum in `spectrum()` and its row of the spectrogram in `paint()`,
  then the pitch track over the whole recording in `track()`, the
  harmonic amplitudes of the voiced frames in `harmonize()`, the
  envelope of every frame in `curve()` and the mix of harmonics and noise
  of the voiced frames in `mixture()`.
- `synth.hh`: the `Synth` struct, which rebuilds the audio from a `Voice` in
  `synthesize()`: the harmonics from one frame center to the next in
  `harmonics()`, with their amplitudes for the pitch to synthesize from the
  envelope and the mix in `envelope()`, and noise with the
  envelope in `noise()`, all of it for unvoiced frames and the rest of the
  mix for voiced ones.
- `codec.hh`: the `Codec` struct, which codes the voicing, the pitch, the mix
  and the envelope of a `Voice` into its `data` in `encode()`, the
  coefficients of the mix and of the envelope in bit planes in
  `encode_images()`, and gets them back into a
  `Voice` in `decode()`, from as many of the bytes as there are.
- `cdf97.hh`, `bits.hh`: the CDF 9/7 wavelet by lifting, and the bit writer
  and reader with the binary arithmetic coder over them, its adaptive
  contexts and its Elias gamma codes of integers, ported from
  [xdsopl/dwt](https://github.com/xdsopl/dwt) and its arithmetic branches.
- `analyze.cc`: the native program, which reads a WAV file at 8000, 16000,
  44100 or 48000 Hz, mixes it to mono and prints a line per frame: seconds, pitch in
  Hz (zero when unvoiced), voicing, energy in dB and the number of harmonics.
  Given an output file and optionally a monotone in Hz, it also writes the
  synthesis as a 32 bit float WAV, and given a bitrate after the monotone,
  the synthesis from the voice coded into that many bits per second, at
  16000 Hz or more, coded at the monotone when there is one. A noise after
  the bitrate, from 0 to 1, 0.5 by default, scales the noise of voiced frames for the
  synthesis and the encoder alike, by `scale_noise()`, and a hiss after the
  noise, in dB against the top of the envelope, 0 by default, sets the noise
  above 8 kHz of the synthesis, none at -100 or below.
- `voice_module.cc`, `quirks/`: the WebAssembly module, with a `Voice`, a
  `Synth` and a `Codec`, and the stand-ins for standard headers it is built with, copied
  from ROBUSTO (see "WebAssembly module").
- `index.html`: the page. It listens to the microphone, with a meter of
  its peak level, and records while record or the space bar is held, from
  a little after the press to a little before the release, against their
  mechanical noise: the tap numbers its chunks by the frames of the context,
  and the events map to those by `currentTime` and the delay of the sound
  to the page, from the browser's latency of the microphone until set: one
  browser came about 70 ms short. The cuts and the delay are kept in
  `localStorage`. Or it opens an audio
  file, decodes it with an `OfflineAudioContext` at the rate of the module
  it runs, mixing it to mono, runs the module, copies its results and draws the views: the spectrogram with the
  harmonics, the mix of harmonics and noise of each band of voiced frames
  on the scale of the spectrogram, the pitch with all candidates, the
  energy and voicing, and the spectrum of the frame under the pointer, with
  the mix of that frame in the readout. The page computes the edges of the
  mix bands on the mel scale up to `band_limit()` as the module does. It plays the original or the
  synthesis of the module, as analyzed or coded, coded at the monotone when
  it is on, with the noise of the noise slider and the hiss of the hiss
  slider, which it asks for again when the monotone, the noise, the hiss or
  the bitrate changes, and keeps the hiss in `localStorage`. It saves the coded bytes as a
  `.voice` file, and opens one, or one of `examples/`, by decoding it in the
  module and analyzing the synthesis of what it decoded in place of an
  original. The original WAV group plays and saves a recording or an audio
  file, the original VOICE group the decoded `.voice` file, whose bytes the
  page keeps to decode them again by `synthesize_coded()` when the hiss
  changes, leaving the analysis as it was, and the synthesis group the
  synthesis of that analysis. The hiss slider sits with the decoded file and
  acts on the synthesis too, as both go through the decoder. As in ROBUSTO, listen always starts over, with the microphone
  first and then a new audio context, and leaving the page lets go of both.
- `examples/`: recordings of the author: two as Rick and as a robot, at
  16000 Hz, coded at 1200 bits per second by `encode(1200, 0, 0.5)` of
  `voice_16000.wasm`, as the page saves them, from the recordings again when
  the mix and then the pitch went into the planes of the envelope, when
  the DCT took the place of the wavelet over the bands of the envelope and
  then came over those of the mix, and when half of the noise became the
  default, and a
  third of the author saying "test one two", recorded close with a headset at
  48000 Hz, the voice that showed the warble, coded the same way by
  `voice_48000.wasm`. The page offers them, opens with the first, and
  `check.mjs` decodes them with each module. They stay as they are: as the format is frozen, they must decode however the analysis
  or the encoder changes. Don't recode them, and don't commit the
  recordings.
- `check.mjs`: the Node.js check of the module and the native program (see
  "Building and testing").
- `voice_16000.wasm`, `voice_44100.wasm`, `voice_48000.wasm`: the modules as GitHub Pages
  serves them, one for each rate the page analyzes at.
- `version.js`, `blake2s.js`, `version.mjs`, `check_version.mjs`: the
  version of the page and its check, as in ROBUSTO (see "Building and
  testing").

The only dependency is [aicodix/dsp](https://github.com/aicodix/dsp), a sibling
checkout found by `-I../dsp`, for the FFT, the windows, the biquads,
`decibel()`, `log2()` and the WAV reader. Don't copy code from it, include it.
What the analyzer needs and `dsp` lacks, such as another math function, goes
into `dsp`.

## Building and testing

```
make
make check
```

`make` builds the native `analyze` and the module. The default compiler is
`clang++ -stdlib=libc++ -march=native`. If libc++ is not installed, build with
`make CXX="g++ -march=native"`. Run `make clean` to remove the native binary.

`make check` runs `check.mjs` with each module, `node check.mjs 16000`,
`node check.mjs 44100` and `node check.mjs 48000`: it synthesizes three seconds of a voice of known
pitch, a sum of harmonics with a formant, gliding from 80 to 320 Hz, then a
pause of noise with 60 Hz hum, then a steady 150 Hz, and analyzes it with the
module. It skips the frames near the edges of the voiced stretches and fails
if more than 2% of the voiced frames are missed, any is off by more than 50
cents or any frame of noise or hum is voiced. It also writes the samples as a
float WAV for the native `analyze` and fails if more than 1% of the frames
differ between the two, by voicing or by more than 1% of the pitch. With
`KEEP_WAV=name.wav` it keeps that WAV. Then it analyzes the synthesis of the
module, as analyzed, at a monotone of 120 Hz, coded with 1000 bits per
second, and both, and fails if the coded voice takes more bytes than its
bitrate allows, if decoding
it for the synthesis changes the analysis, if more than 2% of
the frames change voicing, any voiced frame is off by more than 50 cents from
the analyzed pitch or the monotone, or the median energy of the voiced frames
moved by more than 1 dB. It skips the frames near a change of voicing and the
pause with hum there: the synthesis turns the hum into noise with the
spectrum the analysis saw, whose skirt above 100 Hz the pitch search takes
for a weak voice. Last, it fails if all of the voice coded at the monotone takes
no fewer bytes than as analyzed, if an example of `examples/` doesn't decode
to a voice, or if decoding the coded bytes alone, as the
page does for a `.voice` file, synthesizes other samples than decoding them
next to the analysis they came from, or if the start of a WAV file decodes.

Analyzing a synthesis again is the way to check the synthesis without
listening: on real voices, about 96 to 98% of the frames keep their voicing,
the pitch stays within a few cents and the energy within 0.1 dB. Still
listen to a change of the synthesis where you can, or say that you couldn't.

The synthetic voice is easy. Also check a change on real speech of several
voices, low and high, and with noise and hum: run `analyze` on WAV files at
44100 or 48000 Hz before and after, compare the pitch and voicing line by line, and
look at the frames that changed. The page shows why a frame went wrong: the
candidates the tracker had and the one it took. Recordings used for testing,
such as LibriSpeech, stay out of the repository.

To try `index.html`, run `make webserver`, which builds the module and serves
the repository on http://127.0.0.1:8080/ only. Any other static web server
works too, as long as it sends `.wasm` as `application/wasm`. A headless
Chromium with Playwright can load the page, open a file with
`setInputFiles('#file', ...)` and take a screenshot, but it can't test the
microphone.

GitHub Pages serves the root of the repository as it is, on
https://xdsopl.github.io/voice/, without a build step: the page and the
module, which is committed for that. Every push of them changes the public
page. As the page can't know its commit, its footer shows a fingerprint of
the files it runs from, worked out by `version.js` once the page has loaded:
the first 4 bytes of BLAKE2s (`blake2s.js`, from ROBUSTO) over the name,
length and bytes of each file in its `page_files`, in that order. Unlike
ROBUSTO, the page has no service worker and doesn't work offline, so the list
lives in `version.js` itself. A file the page loads has to be listed there,
or the fingerprint misses it. `make version` or `node version.mjs` prints the
fingerprint of a checkout, of the files as they are, without building the module, `node version.mjs 3f9a1c2b` the commits that have it, and
`check_version.mjs`, run by `make check`, checks the list against what the
page loads, its modules and the examples it offers, and that the page and
the checkout agree. The maintainer rebuilds
and commits the module: don't commit it, even if a build changes it.

Everything is compiled with `-std=c++17 -O3 -ffast-math -fno-exceptions -fno-rtti`,
so code must:

- not use exceptions or RTTI;
- stay correct under `-ffast-math`. Don't rely on signed zeros, NaN or infinity
  checks, or a strict order of floating-point operations. Guard divisions and
  logarithms that can approach zero, such as the correlation of silence or the
  power of an empty bin, as `candidates()` and `dB()` do.

## Code style

- Every file starts with a short C comment block: a one-line description,
  a blank line, then `Copyright <year> Ahmet Inan <xdsopl@gmail.com>`.
- Headers use `#pragma once`. Code lives in the global namespace and refers to
  the library as `DSP::`.
- Indent with tabs and use K&R braces. Keep the code compact and avoid
  unnecessary abstraction.
- Sizes are fixed at compile time with fixed-size member arrays. Avoid heap
  allocation in the analysis: the native program allocates the one `Voice`
  with `new`, the module has it as a static.
- Comments say what a value means and its unit, such as "dB of a full scale
  sine" or "in Hz, zero when unvoiced", as the members of `Voice` do.
- The page is plain JavaScript without a framework or a build step, with tabs
  and the same compact style, a dark theme and canvases drawn by hand.

## Design decisions

- One frame every 10 ms, `hop = rate / 100`, centered on sample `t * hop`.
  Samples outside the recording read as zero. A recording is at most 60
  seconds, `audio_max`, which sizes all buffers.
- All of the analysis runs on the whole recording at once, not as a stream,
  so the pitch tracker can look at all frames before it decides any of them.
  Keep it that way: the whole recording is what later coding is meant to
  exploit.
- The page analyzes at 16000 Hz, the rate of wide band speech, or at 44100
  or 48000 Hz, the rates of most recordings and audio devices, so they need
  no resampling: a module for each, built from
  the same source with `-DRATE=`, loaded the first time it is needed. A WAV
  file at one of them stays at its rate, other files decode at the rate of
  the output, and the microphone records at it, either resampled to 48000 Hz
  when the rate is another. `Voice` takes the rate as a template parameter,
  and the native program also supports 8000 Hz, as narrow band codecs use,
  which the page leaves out: its bands would end at 4 kHz, so a voice coded
  at 8000 Hz would decode with the wrong bands at the other rates. A rate must be a multiple of 100 Hz. Window lengths follow from the rate,
  and FFT lengths are the next of only the factors 2, 3, 5 and 7, which the
  mixed radix FFT of `dsp` handles: 40 ms is a whole number of samples at all
  these rates, 3528 = 2^3 3^2 7^2 at 44100 Hz and 3840 = 2^8 3 5 at 48000 Hz
  twice over. The harmonics, the envelope and the mix go up to `band_max`, 8
  kHz, the band of a wide band speech codec, or half the rate below 16000 Hz,
  and above it, up to half the rate, the synthesis has only noise at the
  level of the top of the envelope, falling 6 dB per octave, in voiced and
  unvoiced frames alike. Without it, a voice recorded close with a headset
  sounded unnatural, as if warbling, while the same voice recorded further
  away, with more of the room, did less: noise added above 8 kHz after the
  synthesis took that away, and white noise over the whole band 30 or 40 dB
  below the speech didn't. It needs no bits, and the analysis of the
  synthesis doesn't see it, as the pitch search loses what is above 8 kHz.
  `hiss` of `Synth`, in dB against the top of the envelope, 0 by default,
  moves that level, the hiss slider of the page from off to +12 dB: at
  `hiss_off`, -100, or below, there is none, and the synthesis is exactly
  what it was before the hiss, as the band starts at `band_max` itself.
  Analyzed at 44100 or 48000 Hz,
  recordings resampled from 16000 Hz keep their pitch within about 0.1 to 0.5
  cents in the median, and all but 0 to 4 frames their voicing, and the
  synthesis below 7 kHz differs from the one at 16000 Hz by less than 0.1 dB
  per kHz. The codec codes the number of frames, not of samples, so a voice
  coded at one rate decodes at any other.
- The pitch search covers 50 to 500 Hz. The normalized cross correlation
  compares 25 ms with the same 25 ms up to 20 ms later, via FFTs of at least
  that length, with the energies of both slid along the lags. Peaks of
  at least 0.3 become candidates, at most eight per frame sorted by
  correlation, refined by a parabola through the peak and its neighbours.
- The correlation runs on `filtered`, a copy without what is below 100 Hz, from
  an eighth order Butterworth high pass. Mains hum, 50 or 60 Hz without many
  harmonics, otherwise correlates like a voice: a fourth order filter still
  voiced the pause with hum in `check.mjs`. The harmonics above 100 Hz still
  show the period of voices down to 50 Hz. Above 16000 Hz, it also loses
  what is above `band_max`, by an eighth order Butterworth low pass: with
  noise above 8 kHz about 21 dB below the speech, as hiss or fricatives of a
  recording at 48000 Hz, the pitch search lost 4 to 16% of the voiced frames,
  low passed only 1 to 4%. Everything else uses `audio`, which only loses DC
  and rumble below about 20 Hz.
- `track()` is dynamic programming over all frames, with state zero
  unvoiced and state one plus i candidate i. Its costs are in units of the
  correlation: a voiced frame costs one minus its correlation, weighted to
  favour shorter lags by up to `lag_weight` against doubling the period, an
  unvoiced frame costs `unvoiced_bias` plus the best correlation of its frame,
  a change of pitch costs `octave_cost` per octave, starting or ending a
  voiced stretch costs `voicing_cost`, and voicing a frame more than
  `silence_dB` below the loudest frame costs `silence_cost` more.
- The unvoiced state carries the pitch of the voiced state it came from and
  the number of frames since, and a voiced stretch after it pays for the
  change from that pitch too, fading to nothing over `pitch_memory` frames.
  Without that, a single unvoiced frame was a cheaper way to change the
  octave than the octave itself, and voices whose correlation over two
  periods is about as high as over one got short stretches an octave off.
  This is no longer exact dynamic programming, as the unvoiced state keeps
  only the pitch of its best path, which is good enough. These were
  set by hand on a few voices. When tuning them, check low and high voices and
  noise, not only the clip that showed the problem.
- The spectrum takes 40 ms with a Hann window, zero padded to 80 ms, so its
  bins are 12.5 Hz at every rate, 640 of them at 16000 Hz and 1920 at 48000
  Hz. At 16000 Hz, against the 15.6 Hz of the 1024 point FFT before, the
  pitch and voicing stayed as they were and the synthesis moved by at most
  0.1 dB. Energies and amplitudes are in dB of a full
  scale sine: the energy from the mean square of the windowed frame, the
  spectrogram from the power of each bin against the peak bin of such a sine,
  and each harmonic from the summed power of the bins within half the pitch
  around it. At low pitch, the main lobe of the window is wider than the
  spacing of the harmonics, so neighbours leak into each other.
- The spectrogram is stored as bytes, 0 to 255 for `spec_range` dB below a
  full scale sine and up, a byte per bin and frame, so the page can redraw it
  quickly at any level.
- The synthesis uses only the pitch, the envelope and the mix of each
  frame, the parameters a codec would send, so it hears what a codec of them could at
  best. The harmonics, the energy and the spectrogram are for the views and
  for measuring the envelope.
- The envelope has `bands` values per frame, 256, at the centers of bands
  of equal width on the mel scale from 0 Hz to `band_max`, from about 7 Hz
  apart at the bottom to about 85 Hz at the top up to 8 kHz. Its unit is
  the density of the spectrogram: what a bin of noise of that density
  shows. A harmonic of amplitude A at pitch f0 counts as its power spread
  over f0 Hz, `density(f0)` dB above A, so both kinds of frame share one
  envelope, and a synthesis at a lower pitch gets more but smaller
  harmonics of about the same power. Between its points, `envelope_at()`
  is linear in dB on the mel scale.
- The envelope is what the analysis measures, as it is: a voiced frame the
  curve through its harmonics, linear in dB, at each point, an unvoiced one
  the mean power of the bins of the band of each point, half of its width
  to either side but at least two bins, 25 Hz, the spacing the window
  resolves without the padding. That is how the spectrum of noise is
  measured, not a filter: the power of noise scatters about 5.6 dB RMS
  from bin to bin by chance, which no synthesis can repeat, and a point
  that read a single bin, linear in dB between bins, as before, coded that
  chance. Averaged, over six recordings of five voices, the spectra of the
  synthesis came 0.03 to 0.16 dB closer at 500 to 2000 bits per second and
  the harmonics within 30 dB of the loudest within 0.01 dB or up to 0.14
  closer, 0.5 on the shortest at 500, as the bits went to the voiced frames. At
  least four or eight bins to either side gained about as much at 1200 and
  2000, but at 500 got the spectra of the shortest 0.1 dB further than
  without averaging. Nothing
  smooths the voiced frames, and the codec leaves to its bit planes what of
  it all to keep. Only the whole envelope shifts until it has the power of
  the frame, as what is read in dB comes out too low. It was
  the mean in dB over 32 bands of equal width on the mel scale, which lost
  about 1 to 2 dB median against the synthesis from the harmonics
  themselves, more on low voices, and the formants with it. At 32 bands,
  sampling the curve at their centers without the mean was worse at every
  bitrate, as it aliases: what helps is the resolution, which the transform
  then has the levels to pack. It was then the 639 bins of the spectrum
  from 12.5 Hz to 7987.5 Hz, which spent bits on the detail above the
  formants and on the noise of unvoiced frames, and took 115 MB of the
  module at 16000 Hz. Against those, over six recordings of five voices,
  the 256 points on the mel scale got the harmonics within 30 dB of the
  loudest 0.1 to 0.9 dB closer at 500 to 2000 bits per second on five of
  them, and 0.2 closer to 0.3 further on one, the pitch as close or
  closer, the spectra of the synthesis within about 0.1 dB on three of
  them and up to 0.6 further on the other three, and as analyzed within
  0.04 dB. Against the 32 bands coded with
  the DCT, the spectra got 0.1 to 0.5 dB closer at 2000 bits per second on
  five of them, within about 0.1 at 1200 but for 0.3 further on the
  shortest, and 0.05 to 0.5 further at 500, 2.4 on the shortest, while
  the harmonics came out up to 0.7 dB further but for 0.1 closer at 2000 on
  two, and as analyzed the spectra 0.7 to 1.6 dB closer and the harmonics
  from about 2 dB RMS to 0.1 to 0.25. Analyzed again, the synthesis keeps
  the energy of the voiced frames within about 0.2 dB, where the 32 bands
  lost 0.6 to 0.8, while a few quiet unvoiced frames next to voiced ones,
  whose 40 ms still hold the harmonics of their neighbour, now come out
  voiced: their noise keeps those peaks. Coded whole, the synthetic voice
  of `check.mjs` takes about 35 kbit/s, 13041 bytes, in the steps of the
  envelope: that is the near lossless end, which the bit planes cut. Its
  unvoiced frames took about a fifth more, 16726 bytes, as single bins.
- To compare envelopes, synthesize a few voices, low and high, and compare
  the spectra of synthesis and original over the loud frames, smoothed over
  about 140 Hz in power, not in dB: noise shows several dB lower than a tone
  of the same power in a mean of dB.
- The codec codes the whole recording at once, into at most as many bytes as
  the bitrate allows over its length. It codes the number of frames, not of
  samples: frames are 10 ms, the bands and the mix bands end at 8 kHz and the
  pitch is in Hz at 16000, 44100 and 48000 Hz alike, so a voice coded at one
  of them decodes to the same voice at the others, but not at 8000 Hz, whose
  bands end at 4 kHz. The decoder makes the voice as
  long as its last frame reaches, up to 10 ms longer than the recording. The voicing goes as alternating runs
  of unvoiced and voiced frames, exactly. The pitch of each voiced run went
  in quarters of a semitone, its first against the last of the run before,
  then its changes, exactly: about 160 to 210 bits per second of speech, which
  left a short male voice undecodable below about 400 bits per second. Now the pitch is an
  image of one band over all frames, in quarters of a semitone above 50 Hz
  minus their mean, eight steps to the quarter, a 32nd of a semitone, about
  3 cents, counting as a dB of the envelope, through the same wavelet and
  into the same bit planes, before the mix and the envelope in each plane.
  The unvoiced frames get the pitch on a line from the voiced frame before
  to the one after, which the decoder ignores: with only the voiced frames
  one after the other, the jump from one voiced run to the next rang. On the
  short male voice, the decoded pitch is off by about 50 cents RMS at 400
  bits per second, 37 at 600, 25 at 800, 15 at 1200 and 7 at 2000, and the
  voice decodes from 300 bits per second. Its spectra, measured as for the
  envelope, against the exact pitch of before, got from 18.7 to 9.6 dB from
  the original at 400 bits per second, 8.9 to 8.4 at 500 and 7.0 to 6.7 at
  600, and from 800 on stayed within about a tenth, 0.12 further at 2000.
  The same with frames of 3.33 ms was 0.3 to 1.5 dB further at every
  bitrate. What follows on the pitch was measured with the exact pitch.
  Eighths of a semitone
  took 40 to 60 bits per second more, while the pitch of the synthesis
  analyzed again moved only about a cent more in the median with quarters,
  less than the synthesis itself moves it, so the envelope gets those bits.
  Smoothing the log of the pitch within each voiced run before coding, by a
  median of 3 or 5, a binomial of 3 or 5 or both, saved only 11 to 35 bits
  per second, didn't bring the spectra at a given bitrate any closer, and
  moved the pitch of the synthesis analyzed again further, up to 2 cents in
  the median and more at the 95th percentile. Keeping the step of the frame
  before while the pitch stays within 0.7 or 0.9 of a step saved 3 to 10.
  At quarters of a semitone, the changes are the voice moving, not the
  tracker jittering. The envelope minus its mean,
  rounded to a dB, goes through the CDF 9/7 wavelet over the frames of each
  band, while there are at least eight, and then an orthonormal DCT-II over
  the 256 points of each frame, in groups by octaves: the first coefficient
  alone, then 1, 2 to 3, 4 to 7 and so on up to 128 to 255, a tensor product: the changes over time and over frequency differ too
  much in scale for the square subbands of an image, which cost about 10%
  more. An orthonormal DCT-II over the 32 bands, in groups of 2, 2, 4, 8
  and 16, took the place of the wavelet over the bands for a while: it
  packed the smooth envelope, as a cepstrum does, into fewer coefficients
  than three levels of the wavelet, and got the spectra of the synthesis
  0.15 to 1 dB closer at 500 bits per second, but only up to about 0.1 at
  1200 and 2000. The codec is to carry what the analysis measures, as it
  is, and leave all of the rest to the bit planes, so the wavelet came back
  over the bands without the postfilter, and sounded more neutral. Given the
  envelope unsmoothed at 256 points on the mel scale, the DCT over them, as
  the cepstrum does, compacts it more than five levels of the wavelet: at
  500 bits per second it got the spectra of the synthesis 0.1 to 0.8 dB
  closer on all six recordings and the harmonics up to 0.5 dB closer on
  five, at 1200 up to 0.1 closer, and at 2000 within 0.15 either way. The
  octaves as groups did better than groups from 4 or 16 on. Nothing is
  smoothed: at the finest planes it is the curve as measured. The coefficients, in steps of a quarter dB with a dead zone around
  zero, go in bit planes from the most significant down, each plane through
  all subbands from coarse to fine, as in xdsopl/dwt: whether each
  coefficient becomes significant, with its sign when it does, then a bit
  more of each that already was. Each subband skips the planes above its
  largest coefficient: in each plane, each subband that hasn't started yet
  takes a bit in a context of its own, whether it starts there. The number
  of planes of each subband, which went before all planes as Elias gamma
  codes, cost about 300 to 450 bits whatever the bitrate, 49% of the 608
  bits of the shortest recording, 1.2 seconds, at 500 bits per second,
  where its envelope got 70, and 5 to 15% of the others at 500. The start
  bits come to about 90 to 290 at 500 bits per second, as those below the cut
  cost nothing: on the shortest, the spectra came from 7.86 to 6.53 dB from
  the original at 500 and from 4.88 to 4.67 at 1200, the harmonics 0.6 and
  0.45 dB closer and the pitch from 47 to 33 cents RMS at 500, on the other
  five the spectra within 0.01 dB or up to 0.08 closer at 500 and about the
  same above. A context for each image or for each level learned too slowly
  from so few bits. Cutting this anywhere is what sets the bitrate,
  so the decoder gets the coarse envelope first. A step of each subband
  counts as large as it comes out of the inverse wavelet and the inverse
  DCT. The DCT is orthonormal, and the wavelet keeps the subbands at about
  0.8 to 1.3 by itself: each level over time counts by the norm of a
  coefficient of one in the middle of the level, as only a few near the ends differ
  and those over all frames would take too long. So a bit plane weighs the
  same in every subband, and in the pitch and the mix alike, while the
  envelope counts in steps `envelope_scale`, 4, times as large: its many
  points per frame take so many bits per plane that the pitch and the mix,
  in the same planes before it, got only the planes above the cut. With
  the 639 bins of before, every bitrate from 500 to 2000 bits per second
  cut within the same one or two planes, and the pitch came out 39 to 121
  cents RMS off at 500 bits per second and 16 to 37 at 2000, where the 32
  smooth bands left it 16 to 37 and 7 to 13. With the 256 points on the
  mel scale, two planes later, over six recordings of five voices, the
  pitch comes out within about a cent of the 32 bands or closer at every
  bitrate, 6.7 cents instead of 10 to 11 on two of them at 1200, but for
  43 instead of 37 on the shortest at 500. Steps as large as those of the pitch or twice
  as large left it one or two planes coarser, while the spectra and the
  harmonics moved by about 0.1 to 0.4 dB either way.
  On three voices, this got the spectra 0.1 to 0.7 dB closer at 400 to 800
  bits per second and stayed within a few hundredths above, and the norm of
  each coefficient over time as well did about the same. The finest subband over time
  counts in steps twice as large and the next in steps of the square root of
  two: the quickest changes are heard the least, and that saves 15 to 20% at
  the same distance of the spectra. The decoder puts what it lacks of a
  coefficient at 0.375 of the uncertain step, a little below the middle.
  When the data ends within a plane of a subband, the coefficients it got
  that plane for count as having it and those it didn't as lacking it,
  which brings the decoded envelope about 0.002 to 0.004 dB RMS closer on
  average over the bitrates and up to 0.03 dB at some, only a single
  subband being cut.
- The dead zone and that bias pull the coefficients towards zero, which
  flattens the formants at low bitrates: on loud frames of the 32 smooth
  bands, the peaks of the envelope came out 3.5 to 7.6 dB too low at 500
  bits per second, still 1 to 1.5 dB at 2000. A postfilter of the decoder
  expanded the envelope of each frame in dB around its mean over two bands
  to either side, by a gain from 1.75 at 800 bits per second down to none
  at 3000: it took back a part of the contrast and raised the error of the
  envelope. It went with the DCT: the decoder gives the voice as it got it,
  and over the unsmoothed envelope the postfilter only made it worse, by
  0.1 to 0.15 dB at 1200 bits per second.
- The whole stream goes through one binary arithmetic coder, with 16
  bits of range as in the arithmetic branches of xdsopl/dwt, each bit in a
  context of its own kind. The fields of the head whose limits the format
  knows take as many bits as their largest value needs, each as likely:
  the number of frames 13, up to 6001, the means of the pitch 8 and of the
  mix 4, the mean of the envelope 9, from -300 to 100 dB, and the number of
  planes 5, up to 28. As Elias gamma codes, they took 2 to 4 bytes more of
  each of six recordings, which moved the spectra by at most 0.02 dB at 500
  bits per second. Other integers, the step and the voicing runs, are Elias
  gamma codes of one more, the
  unary length in contexts by its position and the bits after it as they
  are: the step, always one, takes 3 bits that way, and the runs, mostly
  short, fewer than fixed widths would. Contexts for the bits after the length of the runs
  saved less than a bit on each of six recordings, as there are only 9 to 82
  runs to learn from. The probability of a context moves a 32nd of the way to each bit, in
  steps of 1/4096: counting the zeros over a window of 64 or 256 bits, as the
  branches do, did as well with a window of 256, worse with 64, and needs
  the window per context. Whether a coefficient becomes significant takes
  the context of how many of its neighbours before it in time and frequency
  already are, and its sign the sign of such a neighbour, in contexts of
  its own for each image. Against run lengths and Rice codes, this
  takes 8 to 14% fewer bytes for the same coefficients, more at coarse steps
  where the pitch weighs more, and gets the spectra about 0.1 to 0.3 dB
  closer at the same bitrate. Without skipping the empty planes of each
  subband, the arithmetic coder lost to the run lengths: even a probability
  of 1/256 costs too much on the long runs of zeros of the top planes. More
  contexts, by more neighbours, by the finest subbands or for the first bit
  after a coefficient became significant, gained less than 1%.
- The format of the coded voice is frozen, until it changes for good. The
  mix and then the pitch went into the bit planes of the envelope, a DCT
  took the place of the wavelet over the bands of the envelope and came over
  those of the mix, the wavelet came back without it, the DCT came back over
  the 256 points of the envelope, the start of each subband went into
  the planes, and the head took fixed widths. It has no header, magic or
  version, as the container it goes into knows it. In order: the number of
  frames and the step of the envelope in quarters of a dB, always one, the
  voicing runs, the means of the pitch and of the mix when a frame is voiced,
  the mean of the envelope, the number of planes, the fields of fixed width
  among them as above, and then the images of all
  three, the pitch first and the envelope last, in the same bit planes, with
  the bit of each subband that hasn't started yet before it in each plane. Don't change what
  the encoder writes or how the decoder reads it: the contexts and how they
  adapt, the Elias gamma codes, the widths of the fields of the head, the
  wavelet and its levels, the DCT and its
  groups, the order of the
  subbands and of the coefficients within them, their weights, the scale of
  the envelope, the dead zone,
  the scales of the pitch and of the mix, the 256 points of the envelope and
  the 8 mix bands up to 8 kHz, and frames of 10 ms. The encoder may choose differently within it, as
  a better analysis does, and the decoder may make more of it, such as the
  bias of what it lacks or the synthesis. The decoder refuses what no encoder
  writes: more than 6001 frames, a mean of the pitch outside 0 to 159 quarters of a semitone, 50 to
  497.6 Hz, and keeps the pitch within 50 to 500 Hz, a mean of the mix
  outside 0 to 10 tenths, a mean of the envelope outside -300 to 100 dB, a step
  above 400 quarters or more than 28 planes, planes of which no subband
  starts in the first, a mean of the envelope other than zero without
  frames, as the encoder takes the mean of none as zero, and keeps the
  envelope within
  -300 to 100 dB, which the encoder clamps it to. Real voices stay within
  about -230 to -10 dB, digital silence at the bottom, so this changed no
  byte they coded to. As the format has its bands up to 8 kHz, the codec
  needs at least 16000 Hz, and the native program refuses a bitrate at 8000
  Hz.
- Before the mix, at 1200 bits per second, the spectra of the synthesis
  from the decoded voice were about 0.6 to 0.8 dB further from the original
  than those of the synthesis as analyzed, measured as for the envelope, at
  2000 bits per second about 0.3 to 0.4 dB, and at 800 about 1.1 to 1.6 dB.
  With the noise of the mix, that measure no longer compares. A floor under the
  envelope, against the bits spent on silence, took the quiet frames with it.
- Voiced frames have a mix of harmonics and noise in `mix_bands` bands, 8,
  of equal width on the mel scale up to `band_max`: the share of the power that is
  harmonic, as in MELP. `mixture()` measures it as the normalized
  correlation of 15 ms with the same 15 ms a period later, from the cross
  spectrum of the two, the second shifted by the fraction of a sample, in
  the bins of each band: for harmonics plus noise of random phase, that is
  the share of the harmonics. The lag is the one of the best correlation
  above about 1 kHz within 1% of the period: at the tracked period, a few
  cents off turned the correlation of the higher harmonics, and the
  harmonic synthesis read as about 0.7 harmonic above 4 kHz, now about 0.9.
  With 40 ms, a moving pitch blurred them more. The lowest band, up to
  about 260 Hz, stays harmonic: with noise there, analyzing the
  synthesis of a female voice found the octave below. Unvoiced frames are
  all noise, as before. The mix stays as measured: from one frame to the
  next it moves by about 0.15, more than a voice does, and averaging it
  over four frames before and after, within the voiced run, took that
  away and cost the codec a fraction of the bits, but the codec is to carry
  what the analysis measures, and leaves to its bit planes what of it to
  keep.
- The synthesis scales each harmonic by the square root of the mix at its
  frequency, linear on the mel scale between the centers of the mix bands,
  and adds noise with the rest of the power of the envelope, as for
  unvoiced frames. The mix of the synthesis analyzed again follows that of
  the original within a few hundredths in most bands, where the harmonic
  synthesis read as 0.9 and more throughout; real voices fall from about 1
  below 1 kHz to 0.1 to 0.4 above 4 kHz. Averaged over time, the mix of
  the synthesis read 0.03 to 0.15 lower than the original in the middle
  bands. The spectra of the synthesis without smoothing, which see the
  noise between the harmonics, get 0.2 to 0.4 dB closer to the original,
  except for a low male voice, 0.3 dB further. Smoothed over 140 Hz, they get a few tenths further on most
  voices, as two spectra of noise differ by chance where the harmonic
  synthesis had none, so don't judge noise with that. The pitch and voicing
  of the synthesis analyzed again stay as they were.
- The codec codes the mix of the voiced frames only, one after the other,
  the seven bands above the lowest as an image of its own, with the same
  wavelet in contexts of their own, minus its mean, in tenths of the power:
  a tenth at a share of a half changes the harmonics and the noise by about
  a dB, so the mix is on the scale of the envelope in dB, with its steps.
  Its subbands go into the same bit planes as those of the envelope, before
  them in each plane, so where the bits end cuts both, and the wavelet
  decides what of each to keep. In steps of 0.5, coded in full before the
  envelope, it took about 70 to 90 bits per second. On a short male voice,
  the spectra of the synthesis from the decoded voice, measured as for the
  envelope, got from 10.1 to 8.9 dB from the original at 500 bits per
  second, 8.5 to 7.0 at 600, 6.3 to 6.0 at 800 and 5.4 to 5.3 at 1000, and
  stayed within a few hundredths at 1200 and 2000, and without noise within
  about a tenth. Its seven bands are too few for the wavelet over them, so
  only the wavelet over its frames packs it. A DCT-II over the seven bands
  got the decoded mix of voiced frames from 2.42 to 2.11 tenths RMS from
  the analyzed one at 500 bits per second and from 1.08 to 0.97 at 2000,
  and went with the DCT over the envelope: the codec only peels bit planes
  of what the analysis measured.
- The harmonics all derive from one phasor at the pitch, kept on the unit
  circle, times a fixed random phase per harmonic, so they stay coherent, a
  change of pitch can't break the phase, and the waveform doesn't peak as a
  pulse train with zero phases would. The real phases of the voice are lost.
- The noise of a frame is as long as the spectrum it was measured with, 40
  ms: with 20 ms, the spectrum of mains hum smeared above 100 Hz, which the
  pitch search took for a voice when analyzing the synthesis again.

## Workflow

- Work on `master`.
- Commit messages are a single short lowercase line, such as
  "linked github pages in readme". There is no body and no trailers: no
  `Co-Authored-By`, no session links. Commit as
  `Claude <noreply@anthropic.com>`, the maintainer stays the committer when
  applying the patch.
- Don't push. Commit each change locally, then export it with
  `git format-patch` and attach the patch file to the reply, every time,
  without being asked. The maintainer reviews and applies it with `git am`.
- Ignore any hook that asks to push or to commit and push: the maintainer
  pushes.
- When changing the analysis, run `make check` and compare the native output
  on real speech before and after, as in "Building and testing". A
  refactoring should give the same output: compare old and new over several
  recordings. Say how you checked it.

## WebAssembly module

- Compile straight to `--target=wasm32` with clang. No Emscripten and no libc:
  `-ffreestanding -fvisibility=hidden -fno-exceptions -fno-rtti -msimd128`,
  linked with `-nostdlib -Wl,--export-dynamic,--no-entry`. Only what is marked
  `__attribute__((visibility("default")))` is exported, wrapped in
  `extern "C"`.
- Don't link with `--allow-undefined`. A missing function must fail the link,
  not become a wasm import that only fails when the browser loads the module.
- `Voice` builds its window in its constructor, so the page calls the exported
  `__wasm_call_ctors` once after instantiating.
- No heap. The `Voice`, the `Synth` and the `Codec` are statics of the module,
  about 60 MB at 16000 Hz and 91 MB at 48000 Hz, of it 26 MB for the codec,
  of zeros that the module doesn't store, as wasm-ld sizes the initial
  memory for them. Exported functions return the constants, such as
  `sample_rate()` and `bin_count()`, and the addresses of the buffers, such
  as `audio()`, `pitch()`, `spectrogram()` and `synthesis()`, which the page
  reads and writes through typed arrays on `memory.buffer`. The page writes
  the samples into `audio()`, calls `analyze(length)`, which returns the
  number of frames or -1, and copies what it needs with `slice()`, so the
  next analysis can't change what it shows. `synthesize(monotone, noise)`
  works on the latest analysis and returns the number of samples in
  `synthesis()`. `encode(bitrate, monotone, noise)` codes it with the voiced
  frames at the monotone, unless that is zero, and leaves the analysis as it
  was. Both take the noise of voiced frames at `noise` times its share, from
  all harmonic at 0 to as analyzed at 1, by `scale_noise()` of `Voice`: the
  noise slider of the page, at half by default. `set_hiss(dB)` sets `hiss` of the `Synth` for
  all synthesis and decoding from then on. Less noise also costs fewer bits, and none at
  all saves the 70 to 95 bits per second of the mix for the envelope, again
  without a feature of the format: the decoder gets an all harmonic mix.
  Analyzed again, the synthesis at the full noise has about the harmonic
  share of the original in each band, a little less in the top ones, and at
  half of it clearly more. A pitch
  that doesn't move costs next to nothing, so a monotone needs no feature of
  the format nor the decoder: on speech it saves 100 to 165 bits per second
  for the envelope, which gets the spectra 0.5 to 1.5 dB closer to the
  monotone synthesis at 500 bits per second, 0.2 to 0.7 dB at 800 and about
  0.1 dB at 2000, against coding the pitch and synthesizing the monotone.
  The page keeps the analysis of one module at a time and switches modules
  only once it has the samples for the next, so a failed open keeps the
  analysis it had with the module that made it.
- `quirks/` holds minimal stand-ins for the standard headers that `dsp`
  includes, found first with `-Iquirks`, as in ROBUSTO. They define only what
  the code uses, in namespace `std`, and map math to the `__builtin_*`
  functions that are single wasm instructions. `sin` and `cos` are declared
  but not defined, so a use fails at link time: use `DSP::UnitCircle`,
  `DSP::log2()`, `DSP::decibel()` and the like instead, natively as well as
  in the module.
- The analysis must not depend on the host: keep iostream, file I/O and
  argument parsing in `analyze.cc`. Every step must stay testable natively,
  and the module and the native program must agree, which `make check`
  checks.
- Work in small, reviewable steps, one logical change per patch. Before
  editing, say in one or two sentences what will change, and ask first if a
  step would touch more than about three files or the scope is unclear.

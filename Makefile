CXXFLAGS = -std=c++17 -W -Wall -O3 -ffast-math -fno-exceptions -fno-rtti -I../dsp
#CXXFLAGS += -g -fsanitize=address
CXX = clang++ -stdlib=libc++ -march=native
#CXX = g++ -march=native

WASMCXX = clang++
WASMFLAGS = -std=c++17 -W -Wall -O3 -ffast-math -fno-exceptions -fno-rtti -ffreestanding -fvisibility=hidden --target=wasm32 -msimd128 -Iquirks -I../dsp
WASMLDFLAGS = -nostdlib -Wl,--export-dynamic,--no-entry,--export=__wasm_call_ctors
QUIRKS = quirks/algorithm quirks/cassert quirks/cmath quirks/cstdint quirks/cstdlib quirks/cstring quirks/functional quirks/limits quirks/type_traits

.PHONY: all

all: analyze wasm

analyze: analyze.cc voice.hh synth.hh codec.hh cdf97.hh arith.hh
	$(CXX) $(CXXFLAGS) $< -o $@

.PHONY: wasm

wasm: voice_16000.wasm voice_44100.wasm voice_48000.wasm

voice_%.wasm: voice_module.cc voice.hh synth.hh codec.hh cdf97.hh arith.hh $(QUIRKS)
	$(WASMCXX) $(WASMFLAGS) $(WASMLDFLAGS) -DRATE=$* -o $@ $<

.PHONY: check

check: analyze voice_16000.wasm voice_44100.wasm voice_48000.wasm
	node check.mjs 16000
	node check.mjs 44100
	node check.mjs 48000
	node check_version.mjs

.PHONY: version

version:
	node version.mjs

.PHONY: webserver

webserver: wasm
	python3 -m http.server 8080 --bind 127.0.0.1

.PHONY: clean

clean:
	rm -f analyze

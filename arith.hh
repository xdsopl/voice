/*
Binary arithmetic coding with adaptive contexts into a byte buffer that may end anywhere

Ported from https://github.com/xdsopl/photo

Copyright 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#pragma once

#include <cstdint>

// the probability of a zero, which starts where voices have it on average and then follows this one
struct ACContext
{
	static const int bits = 24, factor = 1 << bits;
	// it mostly starts as if it had seen this many bits before, and never counts more than the last of them
	static const int start = 100, limit = 250;
	int freq, seen;
	// prob in 1/65536
	void init(int prob, int already = start)
	{
		freq = prob << (bits - 16);
		seen = already;
	}
	int prob() const
	{
		const int least = factor >> 16;
		return freq < least ? least : freq > factor - least ? factor - least : freq;
	}
	void update(int bit)
	{
		freq += ((bit ? 0 : factor) - freq) / (seen + 2);
		if (seen < limit)
			++seen;
	}
};

// all calls return a negative number once the buffer is full, and keep doing so
struct ACWriter
{
	uint8_t *buf;
	int cap, cnt, cache, pending;
	uint64_t low;
	uint32_t range;
	bool full;
	ACWriter(uint8_t *buf, int cap) : buf(buf), cap(cap), cnt(0), cache(-1), pending(0), low(0), range(0xffffffff), full(false) {}
	void put_byte(int byte)
	{
		if (cnt >= cap)
			full = true;
		else
			buf[cnt++] = byte;
	}
	void shift()
	{
		if (low < 0xff000000u || low >> 32) {
			int carry = low >> 32;
			if (cache >= 0)
				put_byte((cache + carry) & 255);
			for (; pending; --pending)
				put_byte((255 + carry) & 255);
			cache = (low >> 24) & 255;
		} else {
			++pending;
		}
		low = (low & 0xffffff) << 8;
	}
	// the bit, a zero with the probability freq / ACContext::factor
	int encode(int bit, int freq)
	{
		uint32_t split = (uint64_t(range) * freq) >> ACContext::bits;
		if (bit) {
			low += split;
			range -= split;
		} else {
			range = split;
		}
		while (range < 1 << 24) {
			range <<= 8;
			shift();
		}
		return full ? -1 : 0;
	}
	int put(int bit, ACContext *ctx)
	{
		bit = !!bit;
		int ret = encode(bit, ctx->prob());
		ctx->update(bit);
		return ret;
	}
	int put_raw(int bit)
	{
		return encode(!!bit, ACContext::factor / 2);
	}
	// the fewest bytes after which the reader knows all bits, whatever would follow
	void flush()
	{
		for (int keep = 0; keep <= 4; ++keep) {
			uint64_t rest = (uint64_t(1) << (32 - 8 * keep)) - 1, first = (low + rest) & ~rest;
			if (first + rest > low + range - 1)
				continue;
			low = first;
			for (int i = 0; i <= keep; ++i)
				shift();
			return;
		}
	}
};

// all calls return a negative number once the bit depends on what is missing after the end of the data
struct ACReader
{
	const uint8_t *buf;
	int len, cnt;
	// the most that the missing bytes could add to code
	uint32_t code, range, unknown;
	ACReader(const uint8_t *buf, int len) : buf(buf), len(len), cnt(0), code(0), range(0xffffffff), unknown(0)
	{
		for (int i = 0; i < 4; ++i)
			fill();
	}
	void fill()
	{
		bool more = cnt < len;
		code = (code << 8) | (more ? buf[cnt++] : 0);
		unknown = (unknown << 8) | (more ? 0 : 255);
	}
	int decode(int freq)
	{
		uint32_t split = (uint64_t(range) * freq) >> ACContext::bits;
		int bit = code >= split;
		if (bit) {
			code -= split;
			range -= split;
		} else {
			if (unknown >= split - code)
				return -1;
			range = split;
		}
		while (range < 1 << 24) {
			range <<= 8;
			fill();
		}
		return bit;
	}
	int get(ACContext *ctx)
	{
		int bit = decode(ctx->prob());
		if (bit >= 0)
			ctx->update(bit);
		return bit;
	}
	int get_raw()
	{
		return decode(ACContext::factor / 2);
	}
};

/*
Bits in a byte buffer and binary arithmetic coding of them with adaptive contexts

The arithmetic coder is ported from the arithmetic branches of https://github.com/xdsopl/dwt

Copyright 2025, 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#pragma once

#include <cstdint>
#include <cstdlib>
#include <algorithm>

// all calls return a negative number once the buffer is full or read to its end, and keep doing so
struct BitWriter
{
	uint8_t *buf;
	int cap, cnt;
	BitWriter(uint8_t *buf, int bytes) : buf(buf), cap(8 * bytes), cnt(0) {}
	int put_bit(int bit)
	{
		if (cnt >= cap)
			return -1;
		if (!(cnt & 7))
			buf[cnt >> 3] = 0;
		buf[cnt >> 3] |= (!!bit) << (cnt & 7);
		++cnt;
		return 0;
	}
	int bytes() const
	{
		return (cnt + 7) / 8;
	}
};

struct BitReader
{
	const uint8_t *buf;
	int cap, cnt;
	BitReader(const uint8_t *buf, int bytes) : buf(buf), cap(8 * bytes), cnt(0) {}
	int get_bit()
	{
		if (cnt >= cap)
			return -1;
		int bit = (buf[cnt >> 3] >> (cnt & 7)) & 1;
		++cnt;
		return bit;
	}
};

// the probability of a zero in a context, in 1/factor, moving a 2^-shift of the way towards each bit coded in it:
// a window of about 2^shift bits, with a resolution the counting of zeros over such a window lacks, after the first
// bits, of which it takes the mean, moving a 1/(seen+2) of the way, so it learns as fast as it can at the start
struct ACContext
{
	static const int factor = 1 << 12, shift = 5, start = (1 << shift) - 2;
	int freq, seen;
	ACContext() : freq(factor / 2), seen(0) {}
	int prob() const
	{
		return freq < 1 ? 1 : freq > factor - 1 ? factor - 1 : freq;
	}
	void update(int bit)
	{
		int diff = (bit ? 0 : factor) - freq;
		if (seen < start)
			freq += diff / (2 + seen++);
		else
			freq += diff >> shift;
	}
};

// binary arithmetic coding with 16 bits of range
struct ACBase
{
	static const int factor = ACContext::factor;
	static const int code_bits = 16, max_value = (1 << code_bits) - 1;
	static const int first_half = 1 << (code_bits - 1), first_quarter = 1 << (code_bits - 2);
	static const int last_quarter = first_quarter | first_half;
	// how many contexts a number takes: one for each length of its Elias gamma prefix, up to the last one
	static const int number_contexts = 8;
	// and a signed number: whether it is zero, its sign, then its magnitude less one
	static const int signed_contexts = 2 + number_contexts;
};

template <int contexts>
struct ACWriter : ACBase
{
	BitWriter *bits;
	ACContext ctx[contexts];
	int count, lower, upper;
	ACWriter(BitWriter *bits) : bits(bits), count(0), lower(0), upper(max_value) {}
	// the bit, then as many of the other as were pending
	int put_bits(int bit)
	{
		if (count < 0)
			return count;
		if (bits->put_bit(bit))
			return count = -1;
		for (; count; --count)
			if (bits->put_bit(!bit))
				return count = -1;
		return 0;
	}
	// the bit, a zero with the probability freq / factor
	int encode(int bit, int freq)
	{
		if (count < 0)
			return count;
		int offset = (upper - lower + 1) * freq / factor;
		if (bit)
			lower += offset;
		else
			upper = lower + offset - 1;
		while (1) {
			if (upper < first_half) {
				if (put_bits(0))
					return -1;
			} else if (lower >= first_half) {
				if (put_bits(1))
					return -1;
				lower -= first_half;
				upper -= first_half;
			} else if (lower >= first_quarter && upper < last_quarter) {
				count += 1;
				lower -= first_quarter;
				upper -= first_quarter;
			} else {
				break;
			}
			lower <<= 1;
			upper <<= 1;
			upper |= 1;
		}
		return 0;
	}
	int put(int bit, int c)
	{
		bit = !!bit;
		if (encode(bit, ctx[c].prob()))
			return -1;
		ctx[c].update(bit);
		return 0;
	}
	int put_raw(int bit)
	{
		return encode(!!bit, factor / 2);
	}
	// Elias gamma of val + 1: its length in unary with contexts c to c + number_contexts - 1, then its bits after the leading one as they are
	int put_number(int val, int c)
	{
		unsigned m = val + 1;
		int len = 0;
		while (m >> (len + 1))
			++len;
		for (int i = 0; i < len; ++i)
			if (put(1, c + std::min(i, number_contexts - 1)))
				return -1;
		if (put(0, c + std::min(len, number_contexts - 1)))
			return -1;
		for (int i = len - 1; i >= 0; --i)
			if (put_raw((m >> i) & 1))
				return -1;
		return 0;
	}
	int put_signed(int val, int c)
	{
		if (put(val != 0, c))
			return -1;
		if (!val)
			return 0;
		if (put(val < 0, c + 1))
			return -1;
		return put_number(std::abs(val) - 1, c + 2);
	}
	// enough bits for the reader to tell where in the range the coding ended
	int flush()
	{
		if (count < 0)
			return count;
		count += 1;
		return put_bits(lower >= first_quarter);
	}
};

template <int contexts>
struct ACReader : ACBase
{
	BitReader *bits;
	ACContext ctx[contexts];
	int count, value, lower, upper;
	ACReader(BitReader *bits) : bits(bits), count(0), value(0), lower(0), upper(max_value)
	{
		// a stream shorter than this leaves count negative, so decoding fails
		for (int i = 0; i < code_bits; ++i)
			value = (value << 1) | (get_abit() > 0);
	}
	// zeros for the bits after the end, as many as the writer could have left out, then an error
	int get_abit()
	{
		if (count) {
			if (count < 0)
				return count;
			if (++count > code_bits - 2)
				return count = -1;
			return 0;
		}
		int bit = bits->get_bit();
		if (bit < 0) {
			count = 1;
			return 0;
		}
		return bit;
	}
	int decode(int freq)
	{
		if (count < 0)
			return count;
		int range = upper - lower + 1;
		int bit = range * freq < (value - lower + 1) * factor;
		int offset = range * freq / factor;
		if (bit)
			lower += offset;
		else
			upper = lower + offset - 1;
		while (1) {
			if (upper < first_half) {
				// nothing to see here
			} else if (lower >= first_half) {
				value -= first_half;
				lower -= first_half;
				upper -= first_half;
			} else if (lower >= first_quarter && upper < last_quarter) {
				value -= first_quarter;
				lower -= first_quarter;
				upper -= first_quarter;
			} else {
				break;
			}
			lower <<= 1;
			upper <<= 1;
			upper |= 1;
			int b = get_abit();
			if (b < 0)
				return b;
			value = (value << 1) | b;
		}
		return bit;
	}
	int get(int c)
	{
		int bit = decode(ctx[c].prob());
		if (bit < 0)
			return bit;
		ctx[c].update(bit);
		return bit;
	}
	int get_raw()
	{
		return decode(factor / 2);
	}
	int get_number(int c)
	{
		int len = 0, bit;
		while ((bit = get(c + std::min(len, number_contexts - 1))) == 1)
			if (++len > 30)
				return -1;
		if (bit < 0)
			return bit;
		unsigned m = 1;
		for (int i = 0; i < len; ++i) {
			if ((bit = get_raw()) < 0)
				return bit;
			m = (m << 1) | bit;
		}
		return int(m - 1);
	}
	// false when out of bits
	bool get_signed(int *val, int c)
	{
		int nz = get(c);
		if (nz <= 0) {
			*val = 0;
			return !nz;
		}
		int neg = get(c + 1), mag = get_number(c + 2);
		if (neg < 0 || mag < 0)
			return false;
		*val = neg ? -(mag + 1) : mag + 1;
		return true;
	}
};

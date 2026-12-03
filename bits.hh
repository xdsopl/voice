/*
Bits in a byte buffer, variable length integers by adaptive Rice coding and run lengths of mostly zero bits

Ported from https://github.com/xdsopl/dwt

Copyright 2021, 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#pragma once

#include <cstdint>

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
	int write_bits(int val, int num)
	{
		for (int i = 0; i < num; ++i)
			if (put_bit((val >> i) & 1))
				return -1;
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
	int read_bits(int *val, int num)
	{
		*val = 0;
		for (int i = 0; i < num; ++i) {
			int bit = get_bit();
			if (bit < 0)
				return bit;
			*val |= bit << i;
		}
		return 0;
	}
};

// Rice coding whose order follows the values: up by one for each escape, down by two after each value
struct VLIWriter
{
	BitWriter *bits;
	int order;
	VLIWriter(BitWriter *bits) : bits(bits), order(0) {}
	int put_bit(int bit)
	{
		return bits->put_bit(bit);
	}
	int put(int val)
	{
		while (val >= 1 << order) {
			if (bits->put_bit(0))
				return -1;
			val -= 1 << order;
			order += 1;
		}
		if (bits->put_bit(1) || bits->write_bits(val, order))
			return -1;
		order = order > 2 ? order - 2 : 0;
		return 0;
	}
	// signed values, zigzag: 0, -1, 1, -2, 2 ..
	int put_signed(int val)
	{
		return put(val < 0 ? -2 * val - 1 : 2 * val);
	}
};

struct VLIReader
{
	BitReader *bits;
	int order;
	VLIReader(BitReader *bits) : bits(bits), order(0) {}
	int get_bit()
	{
		return bits->get_bit();
	}
	int get()
	{
		int sum = 0, bit, val;
		while ((bit = bits->get_bit()) == 0) {
			sum += 1 << order;
			order += 1;
		}
		if (bit < 0 || bits->read_bits(&val, order))
			return -1;
		order = order > 2 ? order - 2 : 0;
		return val + sum;
	}
	// false when out of bits
	bool get_signed(int *val)
	{
		int v = get();
		if (v < 0)
			return false;
		*val = v & 1 ? -(v + 1) / 2 : v / 2;
		return true;
	}
};

// the zero bits as their run lengths, the one bits ending them implied, plain bits wherever they are needed
struct RLEWriter
{
	VLIWriter *vli;
	int cnt;
	RLEWriter(VLIWriter *vli) : vli(vli), cnt(0) {}
	int put(int bit)
	{
		if (cnt < 0)
			return cnt;
		if (bit)
			return cnt = vli->put(cnt);
		++cnt;
		return 0;
	}
	int put_bit(int bit)
	{
		if (cnt < 0)
			return cnt;
		if (cnt > 0 && put(1))
			return -1;
		return vli->put_bit(bit);
	}
	int flush()
	{
		if (cnt < 0)
			return cnt;
		return cnt = vli->put(cnt);
	}
};

struct RLEReader
{
	VLIReader *vli;
	int cnt;
	RLEReader(VLIReader *vli) : vli(vli), cnt(0) {}
	int get()
	{
		if (cnt < 0)
			return cnt;
		if (!cnt) {
			cnt = vli->get();
			if (cnt < 0)
				return cnt;
			return !cnt;
		}
		return cnt-- == 1;
	}
	int get_bit()
	{
		if (cnt < 0)
			return cnt;
		if (cnt > 0) {
			int ret = get();
			if (ret < 0)
				return ret;
			if (ret != 1)
				return cnt = -1;
		}
		return vli->get_bit();
	}
};

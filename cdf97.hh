/*
Cohen–Daubechies–Feauveau 9/7 wavelet

Code and coefficients below based on paper:
Factoring wavelet transforms into lifting steps
by Ingrid Daubechies and Wim Sweldens - 1996

Ported from https://github.com/xdsopl/dwt

Copyright 2021, 2026 Ahmet Inan <xdsopl@gmail.com>
*/

#pragma once

// N samples of in with stride SI to out with stride SO: the lowpass half first, then the highpass half,
// with symmetric extension at both ends, so any N works. Lifts in place, so in is overwritten
template <typename value>
void cdf97(value *out, value *in, int N, int SO, int SI)
{
	const value A = -1.586134342, B = -0.05298011854, C = 0.8829110762, D = 0.4435068522, E = 1.149604398;
	if (N < 2) {
		if (N == 1)
			out[0] = in[0];
		return;
	}
	int M = N & ~1, K = N + (N & 1);
	for (int i = 1; i < N - 1; i += 2)
		in[i * SI] += A * (in[(i - 1) * SI] + in[(i + 1) * SI]);
	if (!(N & 1))
		in[(N - 1) * SI] += A * (2 * in[(N - 2) * SI]);

	in[0] += B * (2 * in[SI]);
	for (int i = 2; i < M; i += 2)
		in[i * SI] += B * (in[(i - 1) * SI] + in[(i + 1) * SI]);

	for (int i = 1; i < N - 1; i += 2)
		in[i * SI] += C * (in[(i - 1) * SI] + in[(i + 1) * SI]);
	if (!(N & 1))
		in[(N - 1) * SI] += C * (2 * in[(N - 2) * SI]);

	in[0] += D * (2 * in[SI]);
	for (int i = 2; i < M; i += 2)
		in[i * SI] += D * (in[(i - 1) * SI] + in[(i + 1) * SI]);

	for (int i = 0; i < M; i += 2) {
		out[i / 2 * SO] = in[i * SI] * E;
		out[(i + K) / 2 * SO] = in[(i + 1) * SI] / E;
	}
	if (N & 1)
		out[(N - 1) / 2 * SO] = in[(N - 1) * SI] * E;
}

// the inverse of cdf97, in is left as it was
template <typename value>
void icdf97(value *out, const value *in, int N, int SO, int SI)
{
	const value A = -1.586134342, B = -0.05298011854, C = 0.8829110762, D = 0.4435068522, E = 1.149604398;
	if (N < 2) {
		if (N == 1)
			out[0] = in[0];
		return;
	}
	int M = N & ~1, K = N + (N & 1);
	for (int i = 0; i < M; i += 2) {
		out[i * SO] = in[i / 2 * SI] / E;
		out[(i + 1) * SO] = in[(i + K) / 2 * SI] * E;
	}
	if (N & 1)
		out[(N - 1) * SO] = in[(N - 1) / 2 * SI] / E;

	out[0] -= D * (2 * out[SO]);
	for (int i = 2; i < M; i += 2)
		out[i * SO] -= D * (out[(i - 1) * SO] + out[(i + 1) * SO]);

	for (int i = 1; i < N - 1; i += 2)
		out[i * SO] -= C * (out[(i - 1) * SO] + out[(i + 1) * SO]);
	if (!(N & 1))
		out[(N - 1) * SO] -= C * (2 * out[(N - 2) * SO]);

	out[0] -= B * (2 * out[SO]);
	for (int i = 2; i < M; i += 2)
		out[i * SO] -= B * (out[(i - 1) * SO] + out[(i + 1) * SO]);

	for (int i = 1; i < N - 1; i += 2)
		out[i * SO] -= A * (out[(i - 1) * SO] + out[(i + 1) * SO]);
	if (!(N & 1))
		out[(N - 1) * SO] -= A * (2 * out[(N - 2) * SO]);
}

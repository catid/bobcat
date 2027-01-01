#!/usr/bin/env python3
# Bobcat 2.0
# SPDX-License-Identifier: BSD-3-Clause
"""Numerical single-output converse at the short edge of the 31/32 band."""

import math

import numpy as np

N = 2049
P = 64
A = math.sqrt(2 * 10 ** (5.15 / 10))
U = 5.6
CUT = P * math.log(2) + U


def discrete(scale):
    """Round each penalty down. Wrapping its sum only decreases it further."""
    x = np.arange(64 * scale, dtype=np.float64) / scale
    z = (np.log(np.expm1(x[1:])) + 2 * A * A) / (math.sqrt(8) * A)
    tail = np.fromiter((.5 * math.erfc(v) for v in z), float, count=len(z))
    probs = -np.diff(np.r_[1., tail, 0.])
    # The last bin also contains all values beyond its upper endpoint.
    mass = np.fft.irfft(np.fft.rfft(probs) ** N, n=len(x))
    if abs(sum(mass) - 1) > 1e-8 or mass.min() < -1e-10:
        raise ArithmeticError('Convolution error')
    return mass.dot(np.exp(np.minimum(x - CUT, 0))) - math.exp(-U)


def lower(n, k, alpha):
    """Invert the one-sided binomial upper tail for a lower confidence limit."""
    if not k:
        return 0.
    low, high = 0., k / n
    choose = math.lgamma(n + 1) - math.lgamma(k + 1) - math.lgamma(n - k + 1)
    for _ in range(60):
        p = (low + high) / 2
        term = math.exp(choose + k * math.log(p) + (n - k) * math.log1p(-p))
        total = term
        for i in range(k, n):
            term *= (n - i) * p / ((i + 1) * (1 - p))
            total += term
            if term < 1e-23:
                break
        if total < alpha:
            low = p
        else:
            high = p
    return low


def check_normal():
    # Randomization turns the expectation of a bounded integrand into
    # a binomial proportion. This path uses continuous Gaussian samples.
    rng = np.random.Generator(np.random.PCG64(187000000))
    trials, hit = 500000, 0
    for _ in range(trials // 500):
        z = rng.standard_normal((500, N))
        d = np.log1p(np.exp(-2 * A * (A + z))).sum(axis=1)
        hit += int(np.count_nonzero(rng.random(500) < np.exp(np.minimum(0., d - CUT))))
    estimate = hit / trials - math.exp(-U)
    bound = lower(trials, hit, .00001) - math.exp(-U)
    print(f'{hit}/{trials} random tests, estimate {estimate:.6%}, lower limit {bound:.6%}')
    if bound <= .01:
        raise ArithmeticError('Inconclusive comparison')


if __name__ == '__main__':
    for resolution in (1024, 4096, 16384):
        print(f'Step 1/{resolution} nat, numerical loss bound {discrete(resolution):.6%}', flush=True)
    check_normal()

// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
// Soft decoding of the long systematic BCH component. Polynomial
// coefficients use increasing powers except for the BM connection
// polynomial, whose reciprocal has the error locations as roots.
struct Algebraic {
    using F = uint16_t;
    static constexpr int M = 16; // p <= 127, m >= 15, t <= 8
    Receiver &f;
    Bits rem;
    int m, t, d, order;
    F *power, *log;
    int weak[M], mag[M];
    F syn[M];
    struct Poly {
        F a[M + 1]{};
    };
    F mul(F x, F y) const {
        if (!x || !y)
            return 0;
        int i = log[x] + log[y];
        return power[i >= order ? i - order : i];
    }
    F inv(F x) const {
        assert(x);
        return power[order - log[x]];
    }
    int pos(int i) const { return i < f.k ? d + i : i - f.k; }
    // Each table occupies at most 128 KiB. Evaluate the degree-bit
    // cyclic residual, not the extension or the supplementary rows.
    void init() {
        int taps = m == 15 ? 3 : 45;
        int a = 1;
        for (int j = 0; j < order; ++j) {
            power[j] = F(a);
            log[a] = F(j);
            a <<= 1;
            if (a > order)
                a ^= (order + 1) + taps;
        }
        assert(a == 1);
        power[order] = 1;
        for (int r = 1; r <= 2 * t; ++r) {
            if (!(r & 1))
                syn[r - 1] = mul(syn[r / 2 - 1], syn[r / 2 - 1]);
            else {
                F s = 0;
                for (int j = 0; j < d; ++j)
                    if (rem.test(j))
                        s ^= power[r * j];
                syn[r - 1] = s;
            }
        }
        for (int j = 0; j < 2 * t; ++j)
            mag[j] = 256;
        for (int i = 0; i < f.k + d; ++i) {
            int v = std::abs(f.y[i]), j = 2 * t - 1;
            if (v >= mag[j])
                continue;
            while (j && v < mag[j - 1]) {
                mag[j] = mag[j - 1];
                weak[j] = weak[j - 1];
                --j;
            }
            weak[j] = i;
            mag[j] = v;
        }
    }
    int bm(const F *s, int n, Poly &loc) const {
        Poly prev{};
        loc.a[0] = prev.a[0] = 1;
        int L = 0, h = 1;
        F b = 1;
        for (int r = 0; r < n; ++r) {
            F v = s[r];
            for (int i = 1; i <= L; ++i)
                v ^= mul(loc.a[i], s[r - i]);
            if (!v) {
                ++h;
                continue;
            }
            F coef = mul(v, inv(b));
            Poly old = loc;
            for (int j = 0; j + h <= n; ++j)
                loc.a[j + h] ^= mul(coef, prev.a[j]);
            if (2 * L <= r) {
                L = r + 1 - L;
                prev = old;
                b = v;
                h = 1;
            } else
                ++h;
        }
        return L;
    }
    void reduce(Poly &a, int end, const Poly &b, int len) const {
        for (int i = end; i >= len; --i)
            if (a.a[i]) {
                F x = a.a[i];
                for (int j = 0; j <= len; ++j)
                    a.a[i - len + j] ^= mul(x, b.a[j]);
            }
    }
    int monic(Poly &a, int n) const {
        while (n >= 0 && !a.a[n])
            --n;
        if (n >= 0 && a.a[n] != 1) {
            F v = inv(a.a[n]);
            for (int j = 0; j <= n; ++j)
                a.a[j] = mul(a.a[j], v);
        }
        return n;
    }
    // Compute gcd with a trace bit. The original locator must be square-free
    // and split completely over the field. Use linear leaves as locations.
    bool roots(const Poly &p, int n, F *out) const {
        if (!n)
            return true;
        if (n == 1) {
            out[0] = p.a[0];
            return out[0] != 0;
        }
        Poly powers[17]{};
        powers[0].a[1] = 1;
        for (int i = 1; i <= m; ++i) {
            for (int j = 0; j < n; ++j) {
                F x = powers[i - 1].a[j];
                powers[i].a[2 * j] = mul(x, x);
            }
            reduce(powers[i], 2 * n - 2, p, n);
        }
        for (int j = 0; j < n; ++j)
            if (powers[m].a[j] != (j == 1))
                return false;
        Poly part[8]{p};
        int size[8]{n}, count = 1;
        for (int bitno = 0; bitno < m && count < n; ++bitno) {
            F c = F(1 << bitno);
            Poly trace{};
            for (int i = 0; i < m; ++i) {
                for (int j = 0; j < n; ++j)
                    trace.a[j] ^= mul(c, powers[i].a[j]);
                c = mul(c, c);
            }
            for (int j = count - 1; j >= 0; --j) {
                int len = size[j];
                if (len == 1)
                    continue;
                Poly a = part[j], b = trace;
                reduce(b, n - 1, a, len);
                int x = len, y = monic(b, len - 1);
                while (y >= 0) {
                    reduce(a, x, b, y);
                    std::swap(a, b);
                    x = y;
                    y = monic(b, x - 1);
                }
                if (!x || x == len)
                    continue;
                Poly q = part[j], r{};
                for (int i = len; i >= x; --i) {
                    F u = q.a[i];
                    r.a[i - x] = u;
                    for (int k = 0; k < x; ++k)
                        q.a[i - x + k] ^= mul(u, a.a[k]);
                }
                part[j] = a;
                size[j] = x;
                part[count] = r;
                size[count++] = len - x;
            }
        }
        if (count != n)
            return false;
        for (int j = 0; j < n; ++j)
            out[j] = part[j].a[0];
        return true;
    }
    int best = INT_MAX, chosen[M + 4], length = 0;
    void trial(int erase, int mask) {
        F s[M], x[M]{};
        memcpy(s, syn, 2 * t * sizeof(F));
        int bits[M + 4], nb = 0;
        for (int i = 0; mask >> i; ++i)
            if (mask & (1 << i)) {
                bits[nb++] = weak[i];
                F v = power[pos(weak[i])], a = v;
                for (int j = 0; j < 2 * t; ++j) {
                    s[j] ^= a;
                    a = mul(a, v);
                }
            }
        // Applying (shift + X) deletes the contribution of location
        // X without assuming that the erased coordinate was wrong.
        F modified[M];
        memcpy(modified, s, 2 * t * sizeof(F));
        for (int i = 0; i < erase; ++i) {
            x[i] = power[pos(weak[i])];
            for (int j = 0; j < 2 * t - i - 1; ++j)
                modified[j] = modified[j + 1] ^ mul(x[i], modified[j]);
        }
        Poly c{}, p{};
        int e = bm(modified, 2 * t - erase, c);
        if (2 * e + erase > 2 * t)
            return;
        for (int j = 0; j <= e; ++j)
            p.a[j] = c.a[e - j];
        if (!roots(p, e, x + erase))
            return;
        // Forney magnitudes, including zero for correct erased coordinates.
        int L = e + erase;
        for (int i = 0; i < erase; ++i)
            for (int j = e + i + 1; j > 0; --j)
                c.a[j] ^= mul(x[i], c.a[j - 1]);
        F omega[M]{};
        for (int r = 0; r < L; ++r)
            for (int j = 0; j <= r; ++j)
                omega[r] ^= mul(c.a[j], s[r - j]);
        for (int i = 0; i < L; ++i) {
            if (!x[i] || log[x[i]] >= f.k + d)
                return;
            F z = inv(x[i]), num = 0, den = 0;
            for (int j = L - 1; j >= 0; --j) {
                num = mul(z, num) ^ omega[j];
                den = mul(z, den) ^ ((j & 1) ? 0 : c.a[j + 1]);
            }
            if (!den || (!num && i >= erase) || (num && num != den))
                return;
            if (!num)
                continue;
            int j = log[x[i]];
            int wire = j < d ? f.k + j : j - d;
            int a = 0;
            while (a < nb && bits[a] != wire)
                ++a;
            if (a == nb)
                bits[nb++] = wire;
            else
                bits[a] = bits[--nb];
        }
        // Validate the full cyclic syndrome. Complete each extra row and
        // charge all disagreements, including the extension and extra checks.
        int cost = 0;
        unsigned checks = 0;
        for (int i = 0; i < nb; ++i) {
            int w = bits[i];
            cost += std::abs(f.y[w]);
            if (w < f.k)
                checks ^= mix(w + 1);
        }
        if (cost >= best)
            return;
        for (int r = 1; r <= 2 * t; r += 2) {
            F u = syn[r - 1];
            for (int i = 0; i < nb; ++i)
                u ^= power[r * pos(bits[i]) % order];
            if (u)
                return;
        }
        // The residual extension includes parity of the systematic BCH
        // remainder. Add the residual BCH weight to recover received parity.
        int odd = nb;
        for (int j = 0; j <= d; ++j)
            odd += rem.test(j);
        if (odd & 1)
            cost += std::abs(f.y[f.k + d]);
        for (int j = d + 1; j < f.p; ++j)
            if (rem.test(j) != bool((checks >> (j - d - 1)) & 1))
                cost += std::abs(f.y[f.k + j]);
        if (cost >= best)
            return;
        best = cost;
        length = nb;
        memcpy(chosen, bits, nb * sizeof(int));
    }
    // A different cyclic word differs in at least 2t+1 positions.
    // Even if it agrees with every hard sign we changed, it must
    // disagree elsewhere. Omitted reliabilities are at least mag[2t-1].
    bool nearest() const {
        int need = 2 * t + 1 - length, lower = 0;
        for (int i = 0; need > 0 && i < 2 * t; ++i) {
            int j = 0;
            while (j < length && chosen[j] != weak[i])
                ++j;
            if (j == length) {
                lower += mag[i];
                --need;
            }
        }
        return need >= 0 && best < lower + need * mag[2 * t - 1];
    }
    static __attribute__((noinline)) bool run(Receiver &f, Arena scratch) {
        int m = f.n <= 32768 ? 15 : 16;
        int t = (f.p - 1) / m;
        auto exp = scratch.take<F>(1 << m), logs = scratch.take<F>(1 << m);
        if (!logs)
            return false;
        f.hard();
        BCH code(f.n, f.k);
        // A nonempty column cache also holds the full hard syndrome.
        // It remains valid even when the column window overflowed.
        Bits rem;
        if (f.columns && f.columns->count)
            rem = f.columns->syndrome;
        else {
            rem = code.parity(f.k, f.word);
            for (int j = 0; j < f.p; ++j)
                if (get(f.word, f.k + j))
                    rem ^= Bits::unit(j);
        }
        Algebraic a{f, rem, m, t, m * t, (1 << m) - 1, exp, logs, {}, {}, {}, INT_MAX, {}, 0};
        a.init();
        // Forney's even erasure prefixes, then Chase II on a fixed
        // four-coordinate subset. Each trial solves the BCH equations.
        for (int i = 0; i <= 2 * t; i += 2)
            a.trial(i, 0);
        for (int subset = 1; subset < 16; ++subset)
            a.trial(0, subset);
        if (a.best == INT_MAX)
            return false;
        for (int i = 0; i < a.length; ++i)
            if (a.chosen[i] < f.k)
                flip(f.word, a.chosen[i]);
        Bits par = code.parity(f.k, f.word);
        for (int j = 0; j < f.p; ++j)
            if (get(f.word, f.k + j) != par.test(j))
                flip(f.word, f.k + j);
        // Recheck the entire wire metric. Retain an uncertified candidate
        // for comparison with re-encoded words before spending a lone call.
        int cost = f.measure();
        assert(cost == a.best);
        if ((f.single || f.gate.diag.verify_calls + 1 == f.gate.cap) && !a.nearest()) {
            if (f.stride) {
                // Compact lists store sorted payload differences from the
                // systematic hard candidate, which was already rejected.
                Id changes[127 + 6]{};
                for (int i = 0; i < a.length; ++i)
                    if (a.chosen[i] < f.k)
                        changes[++changes[0]] = Id(a.chosen[i]);
                if (changes[0]) {
                    for (int i = 2; i <= changes[0]; ++i)
                        for (int j = i; j > 1 && changes[j] < changes[j - 1]; --j)
                            std::swap(changes[j], changes[j - 1]);
                    f.remember(reinterpret_cast<const Byte *>(changes), f.stride, cost);
                }
            } else
                f.save(cost);
        } else {
            f.trim();
            if (f.gate.offer(f.word))
                return true;
        }
        f.hard();
        return false;
    }
};

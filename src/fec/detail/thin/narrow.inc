// SPDX-License-Identifier: BSD-3-Clause
// 32 parity bits. Test 16 possible final positions together before
// evaluating their signed metrics. Preserve scalar acceptance order.
void narrow(int m, const Setup &set, int cap, int cut) {
    static_assert(W == 1);
    screen = 0;
    best.reset(cap);
    uint32_t h[L + 17]{};
    for (int i = 0; i <= m; i++) {
        h[i] = uint32_t(col[i].u[0]);
        score(syn ^ col[i], delta[i], i, 0, 0);
    }
    auto suffix = [&](int i, int j, int k, int start, int end, int limit) {
        int d = delta[i] + delta[j] + delta[k];
        uint32_t v = uint32_t(syn.u[0]) ^ h[i] ^ h[j] ^ h[k];
        int l = start;
        auto exact = [&](int u) {
            if (d + delta[u] < best.worst)
                score(C{{v ^ h[u]}}, d + delta[u], u, i, j, k);
        };
        for (; l <= end && d + delta[l] < best.worst; l++)
            if (std::popcount(v ^ h[l]) <= limit)
                exact(l);
    };
    for (int i = 1; i < min(set.pairs, m); i++)
        suffix(i, 0, 0, i + 1, min(set.pairs, m), cut + 2);
    for (int i = 1; i <= m && 3 * i < set.triples; i++)
        for (int j = i + 1; j <= m && i + 2 * j < set.triples; j++)
            suffix(j, i, 0, j + 1, min(m, set.triples - i - j), cut);
    for (int i = 1; i <= m && 4 * i < set.span; i++)
        for (int j = i + 1; j <= m && i + 3 * j < set.span; j++)
            for (int k = j + 1; k <= m && i + j + 2 * k < set.span; k++)
                suffix(k, j, i, k + 1, min(m, set.span - i - j - k), cut - 1);
}

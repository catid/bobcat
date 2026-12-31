// SPDX-License-Identifier: BSD-3-Clause
// Search for weight-six neighbors of the least-cost pooled word. Restrict
// the first three positions to the 16 lowest signed flip costs. Complete
// with any three degree-three columns, including very strong channel bits.
// A nonzero syndrome has a set bit that some remaining column must cover.
[[gnu::noinline]] void neighbors(const Code<W> &a, const I *q) {
    if (!pool.count)
        return;
    int pos = pool.top();
    a.encode(pool.words[pos], word);
    int base = cost(word, q, a.s.n), bins[257]{}, row[257]{};
    auto &t = table;
    memset(t.head, 0, sizeof t.head);
    // The neighborhood contains only small columns. Stop counting
    // once the remaining columns cannot cover the active coordinates.
    auto weight = [](const C &h, int limit) {
        int n = 0;
        for (U x : h.u)
            while (x) {
                if (++n > limit)
                    return n;
                x &= x - 1;
            }
        return n;
    };
    auto key = [](const C &h) {
        U tag = 0;
        for (U x : h.u)
            tag = ((tag << 13) | (tag >> 51)) ^ x;
        return ((tag ^ (tag >> 29)) * 0x9e3779b97f4a7c15ULL) >> 49;
    };
    for (int i = 0; i < a.s.n; i++) {
        v[i] = S(bit(word, i) ? -q[i] : q[i]);
        bins[v[i] + 128]++;
        C h = a.column(i);
        if (weight(h, 3) != 3)
            continue;
        h.each([&](int j) { ++row[j]; });
        auto &head = t.head[key(h)];
        t.next[i] = head;
        head = Id(i + 1);
    }
    int total = 0;
    for (int &x : bins) {
        int start = total;
        total += x;
        x = start;
    }
    for (int j = 1; j <= a.s.p; j++)
        row[j] += row[j - 1];
    for (int i = 0; i < a.s.n; i++) {
        prior[i] = S(bins[v[i] + 128]++);
        order[prior[i]] = Id(i);
        C h = a.column(i);
        if (weight(h, 3) == 3)
            h.each([&](int j) { t.pair[--row[j]] = Id(i); });
    }
    for (int k = 2; k < 16; k++)
        for (int j = 1; j < k; j++)
            for (int i = 0; i < j; i++) {
                C h = a.column(order[i]) ^ a.column(order[j]) ^ a.column(order[k]);
                if (h.zero() || weight(h, 9) > 9)
                    continue;
                int r = h.first();
                for (int s = row[r]; s < row[r + 1]; s++) {
                    int x = t.pair[s];
                    if (prior[x] <= k)
                        continue;
                    C u = h ^ a.column(x);
                    if (u.zero() || weight(u, 6) > 6)
                        continue;
                    int b = u.first();
                    for (int qidx = row[b]; qidx < row[b + 1]; qidx++) {
                        int y = t.pair[qidx];
                        if (prior[y] <= k || y == x)
                            continue;
                        C target = u ^ a.column(y);
                        if (weight(target, 3) != 3)
                            continue;
                        for (int link = t.head[key(target)]; link; link = t.next[link - 1]) {
                            int z = link - 1;
                            if (prior[z] <= k || z == x || z == y || !(target ^ a.column(z)).zero())
                                continue;
                            int ids[6] = {order[i], order[j], order[k], x, y, z};
                            int metric = base;
                            for (int id : ids) {
                                flip(word, id);
                                metric += v[id];
                            }
                            pool.save(metric, word, a.s.k() / 8);
                            for (int id : ids)
                                flip(word, id);
                        }
                    }
                }
            }
}

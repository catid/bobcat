// SPDX-License-Identifier: BSD-3-Clause
// Projected pairs versus triples on high reliability pivot coordinates.
// Every retained pattern is rescored on the original channel.
void five(int m, int p, int span, Table &t) {
    int bits = min(p, 12), lim = 12000;
    memset(t.head, 0, 2 << bits);
    auto key = [&](C v) {
        int k = 0;
        for (int j = 0; j < bits; j++)
            k = k * 2 + int(v.test(selected[p - 1 - j]));
        return k;
    };
    for (int i = 0; i <= m; i++)
        t.keys[i] = Id(key(col[i]));
    int target = key(syn), used = 0;
    for (int i = 4; i <= m && 2 * i < span; i++) {
        int u = i - 1;
        if (u <= 45) {
            for (int v = 2; v < u; v++)
                for (int w = 1; w < v; w++) {
                    auto &head = t.head[t.keys[u] ^ t.keys[v] ^ t.keys[w]];
                    t.next[++used] = head;
                    t.pair[used] = Id(u * 256 + v);
                    t.third[used] = B(w);
                    head = Id(used);
                }
        }
        for (int j = i + 1; j <= min(m, span - i); j++) {
            int key = target ^ t.keys[i] ^ t.keys[j];
            for (int h = t.head[key]; h; h = t.next[h]) {
                int x = t.pair[h] >> 8, y = t.pair[h] & 255, z = t.third[h];
                score(syn ^ col[i] ^ col[j] ^ col[x] ^ col[y] ^ col[z],
                      delta[i] + delta[j] + delta[x] + delta[y] + delta[z], j, i, x, y, z);
                if (!--lim)
                    return;
            }
        }
    }
}

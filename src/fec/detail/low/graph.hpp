// SPDX-License-Identifier: BSD-3-Clause
// One irregular repeat-accumulate graph per shape. The final information
// group is shortened and the final parity group is punctured, independently.
#pragma once
#include "sparse.hpp"
namespace sparse {
namespace {
#include "selected.inc"

// For small rates the core remains short. Each extra equation has its
// own parity pivot and two or three inputs from the completed core.
QC_LOW_KERNEL bool extend(Plan &p, int n, int k, int K, int P) {
    const int C = K == 9 ? 13 : K <= 11 ? 17 : 19;
    // P > 3K + 5 and K + P <= 65 give K <= 15, K+1+C <= 35.
    uint32_t used[38][38]{};
    U spec[5 + 57 * 9] = {U(K), 1, U(C), 32, U(P + 1)};
    int off = 5, next = 2;
    unsigned state = 101;
    for (int r = 0; r <= P; ++r) {
        int at = off++;
        auto add = [&](int c, int shift = -1) {
            if (shift < 0) {
                state = 1664525u * state + 1013904223u;
                shift = int(state >> 27);
                uint32_t deny = 0;
                for (int j = at + 1; j < off; j += 2)
                    if (spec[j] <= K + C)
                        deny |= uint32_t(rot<32>(used[spec[j]][c], (-spec[j + 1]) & 31));
                uint32_t choices = uint32_t(rot<32>(uint32_t(~deny), shift));
                if (choices)
                    shift = (shift + first_set64(choices)) & 31;
            }
            for (int j = at + 1; j < off; j += 2) {
                int x = spec[j], d = (shift - spec[j + 1]) & 31;
                if (x <= K + C) {
                    used[x][c] |= 1u << d;
                    used[c][x] |= 1u << ((-d) & 31);
                }
            }
            spec[off++] = U(c);
            spec[off++] = U(shift);
        };
        if (r <= C) {
            if (r < C)
                add(K + 1 + r, 0);
            if (r)
                add(K + r);
            // The two ends and five interior rows make the root odd.
            if (r == 0 || r == C || (r < 10 && (r & 1)))
                add(K, r == C ? 0 : -1);
            if (r == 0 || r == C)
                add(int(r == 0));
            while (off - at < 9)
                add(2 + (next++ % (K - 2)));
        } else {
            int i = r - C - 1, split = (P - C) / 2;
            add(K + r, 0);
            if (i < split) {
                if (i % 3 == 0) {
                    add(K + 1 + 5 * i % C);
                    add(2 + i % (K - 2));
                } else if (i % 3 == 1) {
                    add(K);
                    add(K + 1 + (7 * i + 3) % C);
                } else {
                    add((i / 3) % K);
                    add(K + 1 + 3 * i % C);
                }
            } else if ((i - split) % 3 == 0) {
                add(0);
                add(K);
                add(2 + 3 * i % (K - 2));
            } else if ((i - split) % 3 == 1) {
                add(1);
                add(K);
                add(K + 1 + 5 * i % C);
            } else {
                add(0);
                add(1);
                add(K + 1 + 7 * i % C);
            }
        }
        spec[at] = U((off - at - 1) / 2);
    }
    return prepare(p, n, k, spec);
}

inline bool eligible(int n, int k) {
    // Start the first dimension beyond the extended trellis at 768 bits.
    // This keeps 511, 512 and 513 transmitted parity bits on one route.
    return n <= 2048 && k > 256 && (3 * k <= n || (k == 257 && n >= 768));
}

QC_LOW_KERNEL bool graph(Plan &p, int n, int k) {
    if (n == 2048 && k == 512)
        return configure(p, n, k);
    if (!eligible(n, k))
        return false;
    const int K = (k + 31) / 32, C = (n - k + 31) / 32, rows = C + 1;
    if (C > 3 * K + 5)
        return extend(p, n, k, K, C);
    const int H = std::clamp((k + 64) / 128, 2, 4);
    const int degree = H == 4 ? std::clamp((3 * C + 1) / 8, 14, 18) : (3 * rows + H) / (2 * H);
    unsigned state = H == 2 ? 210 : H == 3 ? 55 : 111;
    auto draw = [&](int range) {
        state = 1664525u * state + 1013904223u;
        return int((uint64_t(state) * range) >> 32);
    };
    // Reserve three information edges for each auxiliary equation. Place
    // the rest as evenly as possible along the accumulator staircase.
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
    // Keep small aggregate initialization in scalar registers on Arm GCC.
    auto clear = [](auto &items) {
        for (auto &item : items) {
            volatile auto &slot = item;
            slot = 0;
        }
    };
    U count[60], order[57], hubs[60], info[66], loads[4];
    clear(count);
    clear(hubs);
    clear(loads);
#else
    U count[60]{}, order[57], hubs[60]{}, info[66], loads[4]{};
#endif
    for (int i = 0; i < rows; ++i)
        order[i] = U(i);
    for (int i = rows; i > 1; --i)
        std::swap(order[i - 1], order[draw(i)]);
    int edges = 3 * (K - H + 1);
    if (H == 2) {
        int offset = draw(rows);
        for (int i = 0; i < rows; ++i)
            count[i] = U(((i + 1) * edges + offset) / rows - (i * edges + offset) / rows);
    } else {
        for (int j = 0; j < edges; ++j)
            ++count[order[j % rows]];
    }
    int left = std::clamp(degree * H, rows, 2 * rows - 3);
    for (int j = 0; j < rows; ++j) {
        int i = order[rows - 1 - j];
        hubs[i] = U(std::min(3 - count[i], 1 + int(left > rows - j)));
        left -= hubs[i];
    }
    if (!count[0])
        hubs[0] = 2;
    if (!count[C])
        hubs[C] = 2;
    // Each information column has degree three. Inside a row a collision
    // can only straddle a permutation boundary, with K >= 9.
    for (int i = 0; i < 3 * K; ++i)
        info[i] = U(i % K);
    for (int a = 0; a < 3 * K; a += K)
        for (int b = K; b > 1; --b)
            std::swap(info[a + b - 1], info[a + draw(b)]);

    U spec[5 + 60 * 11] = {U(K), U(H), U(C), 32, U(C + H)};
    int off = 5, pos = 0, parity = 0, single = -1, startRow = 0, rowIndex = 0;
    // For a pair of columns avoid repeating a shift difference. A parity
    // column only occurs in two adjacent equations, so its history expires
    // as soon as its second row is complete.
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
    uint32_t seen[26], previous[26], current[26];
    clear(seen);
    clear(previous);
    clear(current);
    uint32_t used[26][26]{};
    uint16_t offsets[57];
    int net = 0;
#else
    uint32_t seen[26]{};
    uint16_t offsets[57];
    int net = 0;
    uint32_t used[26][26]{}, previous[26]{}, current[26]{};
#endif
    for (int i = 0; i < C + H; ++i) {
        if (i <= C)
            offsets[i] = uint16_t(off);
        int at = off++;
        auto add = [&](int c, int shift) {
            if (shift < 0) {
                shift = draw(32);
                if (c < K + H) {
                    uint32_t deny = 0;
                    for (int j = at + 1; j < off; j += 2) {
                        int x = spec[j];
                        uint32_t mask = x < K + H ? used[x][c] : x == K + H + i ? 0 : previous[c];
                        deny |= uint32_t(rot<32>(mask, (-spec[j + 1]) & 31));
                    }
                    if (H == 2 && i <= C)
                        deny |= uint32_t(rot<32>(seen[c], (-net) & 31));
                    uint32_t choices = uint32_t(rot<32>(uint32_t(~deny), shift));
                    if (choices)
                        shift = (shift + first_set64(choices)) & 31;
                }
            }
            if (c < K + H) {
                for (int j = at + 1; j < off; j += 2) {
                    int x = spec[j], t = (shift - spec[j + 1]) & 31;
                    if (x < K + H) {
                        used[x][c] |= 1u << t;
                        used[c][x] |= 1u << ((-t) & 31);
                    } else if (x == K + H + i)
                        current[c] = 1u << t;
                }
            }
            if (c < K + H && i <= C)
                seen[c] |= 1u << ((shift - net) & 31);
            if (c >= K + H && c != K + H + i)
                net = (net + shift) & 31;
            spec[off++] = U(c);
            spec[off++] = U(shift);
        };
        if (i < C)
            add(K + H + i, 0);
        if (i > 0 && i <= C)
            add(K + H + i - 1, -1);
        if (i > C) {
            add(K + i - C, 0);
            count[i] = 3;
        }
        int start = pos;
        for (int l = 0; l < count[i]; ++l) {
            for (int b = start; b < pos; ++b)
                if (info[b] == info[pos]) {
                    int t = pos + 1;
                    while (t < 3 * K && (info[t] == info[start] || info[t] == info[start + 1]))
                        ++t;
                    if (t == 3 * K)
                        return false;
                    std::swap(info[pos], info[t]);
                    break;
                }
            add(info[pos++], -1);
        }
        int last = -1;
        for (int l = 0; l < hubs[i]; ++l) {
            int u = draw(H), v = -1;
            for (int m = 0; m < H; ++m, u = (u + 1) % H)
                if (u != last && (v < 0 || loads[u] < loads[v]))
                    v = u;
            if (hubs[i] == 1) {
                single = off;
                startRow = at;
                rowIndex = i;
            }
            ++loads[v];
            last = v;
            parity ^= v == 0;
            add(K + v, -1);
        }
        spec[at] = U((off - at - 1) / 2);
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
        for (int z = 0; z < 26; ++z) {
            volatile uint32_t &slot = current[z];
            previous[z] = slot;
            slot = 0;
        }
#else
        __builtin_memcpy(previous, current, sizeof current);
        __builtin_memset(current, 0, sizeof current);
#endif
    }
    // Odd weight makes the closing polynomial invertible modulo x^32+1.
    // At least three single slots were reserved before filling the two ends.
    if (!parity) {
        if (single < 0)
            return false;
        const int target = spec[single] == K ? K + 1 : K;
        // Moving this last socket can introduce a repeated difference with
        // an information column or either neighboring accumulator column.
        uint32_t deny = 0;
        for (int j = startRow + 1; j < single; j += 2) {
            int c = spec[j];
            if (c < K)
                deny |= uint32_t(rot<32>(used[c][target], (-spec[j + 1]) & 31));
            else {
                // Accumulator c occurs only twice, in consecutive rows.
                const int r = c - K - H;
                int at = offsets[r == rowIndex ? r + 1 : r];
                int d = -1, h = -1;
                for (int l = 0; l < spec[at]; ++l) {
                    int x = spec[at + 1 + 2 * l], t = spec[at + 2 + 2 * l];
                    if (x == c)
                        d = t;
                    if (x == target)
                        h = t;
                }
                if (h >= 0)
                    deny |= 1u << ((spec[j + 1] + h - d) & 31);
            }
        }
        spec[single] = U(target);
        int shift = spec[single + 1];
        uint32_t choices = uint32_t(rot<32>(uint32_t(~deny), shift));
        if (!choices)
            return false;
        spec[single + 1] = U((shift + first_set64(choices)) & 31);
    }
    return prepare(p, n, k, spec);
}
} // namespace
} // namespace sparse

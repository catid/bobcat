// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace rates {

// Each pivot appears before all the other variables in its equation.
// A missing pivot leaves a free sign. Start from its posterior decision.
struct Completion {
    int size, stride, remaining;
    Word *matrix, *initial, *solution, *row;

    // When requested, replace each consumed equation by the dependence
    // of this bit on the free signs. Later rows are already in that form.
    void substitute(unsigned trial, bool expand) const {
        int left = remaining, span = words(remaining);
        memset(solution, 0, stride * 8);
        for (int i = size - 1; i >= 0; --i) {
            auto pivot = matrix + i * stride;
            if (expand)
                memset(row, 0, span * 8);
            int value;
            if (pivot[i / 64]) {
                Word v = (pivot[size / 64] >> (size % 64)) & 1;
                for (int j = i / 64; j < stride; ++j) {
                    v ^= pivot[j] & solution[j];
                    if (expand)
                        for (Word bits = pivot[j]; bits; bits &= bits - 1) {
                            int at = j * 64 + first_set64(bits);
                            if (at > i && at < size)
                                for (int w = 0; w < span; ++w)
                                    row[w] ^= matrix[at * stride + w];
                        }
                }
                value = __builtin_parityll(v);
            } else {
                int id = --left;
                value = int(initial[i / 64] >> (i % 64)) & 1;
                if (expand)
                    row[id / 64] |= Word(1) << (id % 64);
                else if (id < 3)
                    value ^= (trial >> id) & 1;
            }
            if (value)
                solution[i / 64] |= Word(1) << (i % 64);
            if (expand)
                memcpy(pivot, row, span * 8);
        }
        assert(!left);
    }

    int value(int i, int choice) const {
        int v = int(solution[i / 64] >> (i % 64)) & 1;
        if (choice) {
            int id = choice - 1;
            v ^= int(matrix[i * stride + id / 64] >> (id % 64)) & 1;
        }
        return v;
    }

    // Score every adjacent solution in a single scan of the observations.
    // Index zero is the starting solution. A changed bit adds its signed
    // channel value if it was zero, and subtracts it if it was one.
    template <class Observation> void score(int *delta, Observation observation) const {
        memset(delta, 0, (remaining + 1) * sizeof(int));
        for (int i = 0; i < size; ++i) {
            int cost = observation(i);
            if (!cost)
                continue;
            if (value(i, 0))
                cost = -cost;
            for (int j = 0; j < words(remaining); ++j)
                for (Word bits = matrix[i * stride + j]; bits; bits &= bits - 1)
                    delta[1 + 64 * j + first_set64(bits)] += cost;
        }
    }
};
} // namespace rates

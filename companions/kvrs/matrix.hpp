#pragma once
#include "kv.hpp"
#include "mass.hpp"
namespace bobcat_soft_rs {
inline Matrix matrix(const RS &rs, const F *s, const double *p, int width) {
    Matrix m(rs.n);
    for (auto &row : m) {
        row.reserve(width);
        double parts[16];
        for (int j = 0; j < width; ++j, ++s, ++p) {
            if (*s >= rs.size || !(*p >= 0 && *p <= 1) ||
                (j && *p > row[0].probability))
                throw std::invalid_argument("invalid hypothesis");
            for (auto entry : row)
                if (entry.symbol == *s) throw std::invalid_argument("duplicate");
            row.push_back({*s, *p});
        }
        if (!valid_mass(p - width, width, parts)) throw std::invalid_argument("invalid mass");
    }
    return m;
}
}

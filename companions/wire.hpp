#pragma once
#include <vector>
#include <cstdint>
struct Edge { int base, shift; };
struct Wire {
    int K=0, P=0, H=0, extra=0;
    std::vector<int> inverse, tx;
    int n, k, z = 1, v = 0, ticks = 0, m = 0;
    // Negative channel indices mean punctured (-1) and shortened (-2).
    std::vector<int> input, next, info, row{0}, obs, labels;
    std::vector<Edge> edge;
    Wire(int n, int k);
};

#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
"${CXX:-g++}" -std=c++20 -O3 -UNDEBUG -Iinclude tests/fec/awgn_probe.cpp build/libbobcat_static.a -o build/awgn_probe
echo 'n,k,low_ram,es_n0_db,trials,misses,bler,verification_calls'
{
    while read -r n k low center count; do
        for step in -10 0 10; do
            echo "$n $k $low $((center+step)) $count"
        done
    done <<'SHAPES'
96 48 0 -182 2000
128 64 0 -180 2000
128 64 1 -179 2000
512 172 0 -414 2000
512 256 0 -187 2000
512 256 1 -183 2000
640 320 0 -185 1000
1024 512 0 -187 1000
2048 1024 0 -198 1000
3072 1536 0 -201 1000
4096 2048 0 -205 1000
8192 4096 0 -215 1000
8192 4096 1 -224 1500
32768 16384 0 -247 250
65536 32768 0 -253 250
SHAPES
} | xargs -P "${PARALLEL_JOBS:-6}" -n 5 build/awgn_probe | sort -t, -k1,1n -k2,2n -k3,3n -k4,4n

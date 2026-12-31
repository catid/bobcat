// Bobcat 1.0 public wasm32 module checks.
// SPDX-License-Identifier: BSD-3-Clause
'use strict';
const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const zlib = require('node:zlib');
const [path, arch, regimes] = process.argv.slice(2);
assert.match(arch, /^(scalar|simd128)$/);
assert.match(regimes, /^[01]{4}$/);
const bin = fs.readFileSync(path);
const lib = new WebAssembly.Module(bin);
assert.deepEqual(WebAssembly.Module.imports(lib), []);
const names = WebAssembly.Module.exports(lib).filter(x => x.kind === 'function').map(x => x.name).sort();
assert.equal(names.length, 23);
assert.deepEqual(names, fs.readFileSync('abi/exports.txt', 'utf8').trim().split(/\s+/).sort());
const api = new WebAssembly.Instance(lib).exports;
const isa = arch === 'scalar' ? 1 : 8;
assert.equal(api.bobcat_detected_isa(), isa);
assert.equal(api.bobcat_workspace_alignment(), 64);
const mem = Buffer.from(api.memory.buffer);
const base = (api.__heap_base.value + 63) & ~63;
const guard = Buffer.alloc(64, 0xad);
const shapes = [
    [64, 51, 0], [96, 81, 0], [96, 11, 0], [224, 104, 1], [224, 168, 1], [592, 296, 2],
    [641, 256, 2], [641, 257, 2], [768, 96, 2], [1024, 512, 2], [1024, 552, 2],
    [1024, 853, 2], [1024, 992, 2], [2048, 512, 2], [2048, 1024, 2],
    [4096, 3840, 3], [4096, 3968, 3], [6144, 5952, 3], [8192, 4096, 3], [16384, 4096, 3],
    [16384, 8192, 3], [16384, 12288, 3], [32768, 16384, 3], [65536, 32768, 3],
];
const wire = {};
let roundtrips = 0;
for (const [n, k, regime] of shapes) {
    const enabled = Number(regimes[regime]);
    const bytes = Math.ceil(k / 8), cwBytes = Math.ceil(n / 8);
    const fp = BigInt.asUintN(64, api.bobcat_wire_fingerprint(n, k));
    const size = api.bobcat_plan_bytes(n, k);
    assert.equal(api.bobcat_params_valid(n, k), enabled);
    assert.equal(Number(fp !== 0n), enabled);
    if (enabled) assert(size > 0);
    else assert.equal(size, 0);
    let next = base;
    const bounds = [];
    function reserve(length) {
        const p = next + 64;
        next = (p + length + 127) & ~63;
        assert(next <= mem.length);
        bounds.push([p, length]);
        guard.copy(mem, p - 64);
        guard.copy(mem, p + length);
        return p;
    }
    function checkGuards() {
        for (const [p, length] of bounds) {
            assert.deepEqual(mem.subarray(p - 64, p), guard);
            assert.deepEqual(mem.subarray(p + length, p + length + 64), guard);
        }
    }
    const msg = reserve(bytes), cw = reserve(cwBytes), rx = reserve(n);
    const opt = reserve(32), diag = reserve(24), out = reserve(bytes), plan = reserve(size);
    const opts = new Uint32Array(mem.buffer, opt, 8);
    for (let j = 0; j < bytes; ++j) mem[msg + j] = (11 * j + n + k + 5) & 255;
    if (k % 8) mem[msg + bytes - 1] &= (1 << (k % 8)) - 1;
    const payload = Buffer.from(mem.subarray(msg, msg + bytes));
    const poison = Buffer.alloc(bytes, 0x57);
    if (!enabled) {
        const scratch = reserve(524288);
        const untouched = Buffer.alloc(cwBytes, 0x19);
        untouched.copy(mem, cw);
        poison.copy(mem, out);
        opts.set([3, 2, 64, isa, 0, 0, 0, 0]);
        assert.equal(api.bobcat_scratch_bytes(n, k, 3, 2), 0);
        assert.equal(api.bobcat_fec_plan_init(n, k, plan, 0), -3);
        assert.equal(api.bobcat_encode(n, k, msg, cw), -3);
        assert.equal(api.bobcat_decode_soft(n, k, rx, opt, scratch, 524288, out, diag), -3);
        assert.deepEqual(mem.subarray(cw, cw + cwBytes), untouched);
        assert.deepEqual(mem.subarray(out, out + bytes), poison);
        checkGuards();
        continue;
    }
    assert.equal(api.bobcat_fec_plan_init(n, k, plan, size - 1), -5);
    assert.equal(api.bobcat_fec_plan_init(n, k, plan, size), 0);
    const savedPlan = Buffer.from(mem.subarray(plan, plan + size));
    assert.equal(api.bobcat_encode(n, k, msg, cw), 0);
    const bits = Buffer.from(mem.subarray(cw, cw + cwBytes));
    mem.fill(0x5a, cw, cw + cwBytes);
    assert.equal(api.bobcat_encode_with_plan(plan, msg, cw), 0);
    assert.deepEqual(mem.subarray(cw, cw + cwBytes), bits);
    wire[n + '/' + k] = [fp.toString(16), crypto.createHash('sha256').update(bits).digest('hex')];
    for (let j = 0; j < n; ++j) mem[rx + j] = (bits[j >> 3] >> (j & 7)) & 1 ? 192 : 64;
    // This independent clean-input test opts into unverified decoding.
    // The verified channel test uses a separate module with a public callback.
    for (const [effort, flag] of [[0, 0], [1, 0], [2, 0], [3, 0], [3, 1], [0, 4]]) {
        opts.set([effort, flag | 2, 64, isa, 0, 0, 0, 0]);
        const ram = api.bobcat_scratch_bytes(n, k, effort, flag | 2);
        assert(ram > 0 && ram <= (flag === 4 ? 8192 : flag ? 32768 : 524288));
        const mark = next;
        const arena = reserve(ram);
        for (const usePlan of [false, true]) {
            const decode = space => usePlan ?
                api.bobcat_decode_soft_with_plan(plan, rx, opt, arena, space, out, diag) :
                api.bobcat_decode_soft(n, k, rx, opt, arena, space, out, diag);
            poison.copy(mem, out);
            assert.equal(decode(ram - 1), -5);
            assert.deepEqual(mem.subarray(out, out + bytes), poison);
            checkGuards();
            mem.fill(0xa3, diag, diag + 24);
            assert.equal(decode(ram), 0, JSON.stringify({n, k, arch, effort, flag, usePlan}));
            assert.equal(mem.readUInt32LE(diag), 0);
            assert.equal(mem.readUInt32LE(diag + 16), isa);
            assert.equal(mem.readUInt32LE(diag + 20), flag === 1 ? 6 : 2);
            assert.deepEqual(mem.subarray(out, out + bytes), payload);
            assert.deepEqual(mem.subarray(plan, plan + size), savedPlan);
            checkGuards();
            ++roundtrips;
        }
        bounds.pop();
        next = mark;
    }
}
const br = zlib.brotliCompressSync(bin, {params: {[zlib.constants.BROTLI_PARAM_QUALITY]: 11}});
assert.deepEqual(zlib.brotliDecompressSync(br), bin);
console.log(JSON.stringify({brotli11: br.length, imports: 0, exports: names.length,
                            probes: shapes.length, roundtrips, wire}));

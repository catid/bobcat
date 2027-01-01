// Bobcat 2.0 timing client for an unmodified public wasm32 module.
// SPDX-License-Identifier: BSD-3-Clause
'use strict';
const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const [codec, client, desc, inputFile, expectedFile, warmFile, outputFile, logFile] = process.argv.slice(2);
const {n, k, mode, count, chunk, input_sha256, trace_sha256, warm_sha256, wire} = JSON.parse(desc);
const digest = b => crypto.createHash('sha256').update(b).digest('hex');
const data = fs.readFileSync(inputFile);
const expected = fs.readFileSync(expectedFile);
const warm = fs.readFileSync(warmFile);
const size = k / 8, stride = size + n;
assert.equal(warm.length, 8 * stride);
assert.equal(digest(warm), warm_sha256);
assert.equal(data.length, count * stride);
assert.equal(expected.length, 4 * count);
assert.equal(digest(data), input_sha256);
assert.equal(digest(expected), trace_sha256);
assert(chunk > 0 && count > 0 && mode >= 0 && mode <= 4);
const moduleOf = f => new WebAssembly.Module(fs.readFileSync(f));
const lib = moduleOf(codec);
assert.equal(WebAssembly.Module.imports(lib).length, 0);
const api = new WebAssembly.Instance(lib).exports;
assert.equal(api.bobcat_detected_isa(), 8);
assert.equal(BigInt.asUintN(64, api.bobcat_wire_fingerprint(n, k)), BigInt('0x' + wire));
const table = api.__indirect_function_table, idx = table.grow(1);
const app = new WebAssembly.Instance(moduleOf(client), {env: {memory: api.memory}}).exports;
table.set(idx, app.client_check);
const x = Buffer.from(api.memory.buffer);
const ctx = (api.__heap_base.value + 127) & ~63;
const opts = ctx + 64, diag = opts + 64, input = diag + 64;
const output = input + 65536, buf = output + 8192 + 64;
const flags = Number(mode === 4), effort = Math.min(mode, 3);
const ram = api.bobcat_scratch_bytes(n, k, effort, flags);
assert(ram > 0 && ram <= (flags ? 32768 : 524288) && buf + ram + 64 <= x.length);
[effort, flags, 64, 8, idx, ctx, 0, 0].forEach((v,i) => x.writeUInt32LE(v, opts + i * 4));
x.writeUInt32LE(k, ctx + 8);
x.fill(0x91, buf - 64, buf + ram + 64);
const poison = Buffer.alloc(size, 0xc3);
const ns = Buffer.alloc(8 * count);
const trace = Buffer.alloc(4 * count);
const decode = api.bobcat_decode_soft;
function frame(i, frames) {
    const off = i * stride;
    frames.copy(x, input, off + size, off + stride);
    x.writeBigUInt64LE(0n, ctx);
    x.fill(0xc3, output, output + size);
    const t = process.hrtime.bigint();
    const rc = decode(n, k, input, opts, buf, ram, output, diag);
    const elapsed = process.hrtime.bigint() - t;
    const calls = x.readUInt32LE(ctx);
    const stage = x.readUInt32LE(diag + 12), status = x.readUInt32LE(diag + 20);
    assert(calls <= 64 && x.readUInt32LE(diag) === calls && x.readUInt32LE(diag + 16) === 8);
    assert.equal(x.readUInt32LE(ctx + 4), Number(rc === 0));
    if (rc === 0) {
        assert((status & 1) && stage <= effort);
        assert(x.subarray(output, output + size).equals(frames.subarray(off, off + size)));
    } else {
        assert([-1, -2, -18].includes(rc));
        assert(poison.equals(x.subarray(output, output + size)));
    }
    assert(status <= 255 && stage <= 255);
    if (frames === warm) return;
    trace[4*i] = -rc;
    trace[4*i + 1] = calls;
    trace[4*i + 2] = stage;
    trace[4*i + 3] = status;
    ns.writeBigInt64LE(elapsed, i * 8);
}
function sibling() {
    const row = fs.readFileSync('/proc/stat', 'utf8').split('\n').find(s => s.startsWith('cpu82 '));
    const a = row.trim().split(/\s+/).slice(1, 9).map(Number);
    return [a.reduce((a,b) => a+b) - a[3], a[3]];
}
assert(/^Cpus_allowed_list:\s*18\s*$/m.test(fs.readFileSync('/proc/self/status','utf8')));
for (let i = 0; i < (mode === 4 && n >= 32768 ? 8 : 160); ++i) frame(i % 8, warm);
const wait = new Int32Array(new SharedArrayBuffer(4));
let attempts = 0;
for (let start = 0; start < count; start += chunk) {
    const end = Math.min(start + chunk, count);
    let accepted = false;
    for (let rep = 1; rep <= 180; ++rep) {
        ++attempts;
        const before = sibling();
        const iv = process.resourceUsage().involuntaryContextSwitches;
        const t = process.hrtime.bigint();
        for (let j = start; j < end; ++j) frame(j, data);
        const elapsed = Number(process.hrtime.bigint() - t);
        const switches = process.resourceUsage().involuntaryContextSwitches - iv;
        // Keep the external sibling observation long enough for short blocks.
        if (elapsed < 30000000) Atomics.wait(wait, 0, 0, (30000000 - elapsed) / 1000000);
        const after = sibling();
        const busy = after[0] - before[0], idle = after[1] - before[1];
        accepted = busy === 0 && idle >= 2 && switches === 0;
        assert(expected.subarray(start * 4, end * 4).equals(trace.subarray(start * 4, end * 4)));
        const entry = {start, count: end - start, rep, cpu: 18, monitor: 82, busy, idle, switches,
                       accepted, elapsed, ns: ns.subarray(start * 8, end * 8).toString('base64')};
        fs.appendFileSync(logFile, JSON.stringify(entry) + '\n');
        if (accepted) break;
    }
    assert(accepted, 'No quiet V8 block');
}
assert(x.subarray(buf - 64, buf).every(v => v === 0x91));
assert(x.subarray(buf + ram, buf + ram + 64).every(v => v === 0x91));
assert(trace.equals(expected));
fs.writeFileSync(outputFile, ns);
console.log(JSON.stringify({n, k, mode, count, ram, attempts, v8: process.versions.v8,
                            input_sha256, trace_sha256, ns_sha256: digest(ns)}));

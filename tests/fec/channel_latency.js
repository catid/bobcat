// Bobcat 2.0 noisy frame replay for V8.
// SPDX-License-Identifier: BSD-3-Clause
const fs = require('node:fs');
const [modulePath, length, dimension, low, isa, count, path] = process.argv.slice(2);
const mod = new WebAssembly.Module(fs.readFileSync(modulePath));
if (WebAssembly.Module.imports(mod).length) throw Error('Unexpected imports');
const api = new WebAssembly.Instance(mod).exports;
const ptr = api.configure(+length, +dimension, +low, +isa);
const size = +length + Math.ceil(+dimension / 8);
const frames = fs.readFileSync(path);
if (frames.length !== count * size || !(count > 0)) throw Error('Bad fixture length');
const dest = new Uint8Array(api.memory.buffer, ptr, size);
const rows = [];
for (let i = 0; i < count; i++) {
    dest.set(frames.subarray(i * size, (i + 1) * size));
    if (!i) {
        for (let j = 0; j < 32; ++j) {
            api.reset_output();
            api.validate(api.decode_one());
        }
    }
    api.reset_output();
    const start = process.hrtime.bigint();
    const status = api.decode_one();
    const elapsed = process.hrtime.bigint() - start;
    rows.push([i, status, api.validate(status), elapsed, 0].join(','));
}
console.log(rows.join('\n'));

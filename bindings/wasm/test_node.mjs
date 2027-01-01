#!/usr/bin/env node
/**
 * Bobcat 2.0.0 WebAssembly SIMD128 vs Scalar Verification & Node V8 Benchmark Suite.
 *
 * Verifies:
 *   1. Primary `bobcat_{simd128,scalar}.wasm`: 0 WASM imports, exact 26/26 `BOBCAT_2.0` C99 ABI
 *      exports (`abi/exports.txt`), arbitrary-(n, k) Bit-FEC (1..65,536 bits),
 *      all 4 efforts, `LOW_RAM_32K`, `knownMask`, multi-candidate `sip40` & JS `verifyFn`
 *      Chase/list escalation, fail-closed non-mutation, and Layer-2 `boxplus` (65,536-pair
 *      FNV-1a = 0x836152349828b74b), `combineXor`, `glareFilter`, and `sip40Seal/Open`.
 *   2. Companion `bobcat_soft_decision_{simd128,scalar}.wasm`: 0 WASM imports, exact 67/67
 *      `BOBCAT_2.0` C99 ABI exports (`abi/soft_decision_exports.txt`), normative
 *      KATs & 100% bit-exact parity across all 8 classical standards subsystems.
 *
 * Usage: node bindings/wasm/test_node.mjs <build_wasm_dir>
 */
import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { performance } from "node:perf_hooks";
import {
  BOBCAT_ABI_VERSION,
  BOBCAT_DEFAULT_VERIFY_CALLS,
  BOBCAT_EXPERIMENTAL_ADSB,
  BOBCAT_LOG_ZERO,
  BOBCAT_MAX_N_BITS,
  BOBCAT_MAX_SHORT_BATCH_LOOKS,
  BOBCAT_NO_INDEX,
  BOBCAT_SIP40_KEY_BYTES,
  BOBCAT_SIP40_TAG_BITS,
  BOBCAT_WORKSPACE_ALIGN,
  BobcatCheckFlag,
  BobcatCodec,
  BobcatDecodeFlag,
  BobcatDiagFlag,
  BobcatEffort,
  BobcatHfRoundKind,
  BobcatIsa,
  BobcatLdpcGraph,
  BobcatLineCode,
  BobcatOsdProfile,
  BobcatRfidProfile,
  BobcatRsBasis,
  BobcatRsSoftMode,
  BobcatShortAlg,
  BobcatShortFlag,
  BobcatShortProfile,
  BobcatTermination,
  BobcatTrellisProfile,
  BobcatVaraControl,
  BobcatVaraRate,
  BobcatError,
  BobcatQrEcLevel,
  BobcatQrInputKind,
  BobcatQrFlag,
  BOBCAT_QR_MAX_DATA_BYTES,
  BOBCAT_QR_MAX_WORKSPACE_BYTES,
  decodedBytes,
  packedBytes,
  BobcatStatus,
  BobcatTpcProfile,
  BobcatVerifyFlag,
  loadBobcatWasm,
  loadBobcatSoftDecisionWasm,
  softDecision,
} from "./bobcat.mjs";

const wasmDir = path.resolve(process.argv[2] ?? "build-wasm");
const fecSimdPath = path.join(wasmDir, "bobcat_simd128.wasm");
const fecScalarPath = path.join(wasmDir, "bobcat_scalar.wasm");
const simdPath = path.join(wasmDir, "bobcat_soft_decision_simd128.wasm");
const scalarPath = path.join(wasmDir, "bobcat_soft_decision_scalar.wasm");

for (const p of [fecSimdPath, fecScalarPath, simdPath, scalarPath]) {
  assert.ok(fs.existsSync(p), `Missing ${p}`);
}

const repoRootDir = path.resolve(path.dirname(new URL(import.meta.url).pathname), "../..");

// ============================================================================
// 0. Primary BOBCAT_2.0 (26-symbol Arbitrary-(n, k) Bit-FEC & Layer-2) Suite
// ============================================================================
{
  const fecSimdBytes = fs.readFileSync(fecSimdPath);
  const fecScalarBytes = fs.readFileSync(fecScalarPath);
  const fecSimdMod = new WebAssembly.Module(fecSimdBytes);
  const fecScalarMod = new WebAssembly.Module(fecScalarBytes);

  assert.deepEqual(WebAssembly.Module.imports(fecSimdMod), [], "bobcat_simd128.wasm must have 0 imports");
  assert.deepEqual(WebAssembly.Module.imports(fecScalarMod), [], "bobcat_scalar.wasm must have 0 imports");

  const fecSimdFnExports = WebAssembly.Module.exports(fecSimdMod)
    .filter((e) => e.kind === "function")
    .map((e) => e.name)
    .sort();
  const fecScalarFnExports = WebAssembly.Module.exports(fecScalarMod)
    .filter((e) => e.kind === "function")
    .map((e) => e.name)
    .sort();
  assert.deepEqual(fecSimdFnExports, fecScalarFnExports, "FEC SIMD128 and Scalar function export sets must match");

  const fecManifestSyms = fs.readFileSync(path.join(repoRootDir, "abi/exports.txt"), "utf8")
    .split(/\r?\n/)
    .map((l) => l.trim())
    .filter((l) => l.length > 0)
    .sort();
  assert.equal(fecManifestSyms.length, 26, "abi/exports.txt must contain exact 26 BOBCAT_2.0 symbols");
  const fecWasmSyms = fecSimdFnExports.filter((n) => n.startsWith("bobcat_")).sort();
  assert.deepEqual(fecWasmSyms, fecManifestSyms, "bobcat_simd128.wasm bobcat_* exports must match abi/exports.txt 1:1");
  assert.ok(fecSimdFnExports.includes("malloc") && fecSimdFnExports.includes("free"));

  const fecSimd = await loadBobcatWasm(fecSimdMod);
  const fecScalar = await loadBobcatWasm(fecScalarMod);

  for (const api of [fecSimd, fecScalar]) {
    assert.notEqual(api.wireFingerprint(512, 256), 0n);
    const plan = api.createFecPlan(512, 256);
    const msg = api.allocAligned(32), cw = api.allocAligned(64);
    const llr = api.allocAligned(512), ws = api.allocScratch(512, 256), out = api.allocAligned(32);
    msg.u8.fill(42);
    plan.encode(msg, cw);
    for (let i = 0; i < 512; i++) llr.i8[i] = (cw.u8[i >>> 3] & (1 << (i & 7))) ? -48 : 48;
    let blocked = false;
    plan.decodeSoft(llr, ws, out, { verifyFn: () => {
      assert.throws(() => plan.encode(msg, cw), /reentrant/);
      assert.throws(() => ws.free(), /during verification/);
      blocked = true;
      return true;
    } });
    assert.ok(blocked);
    assert.deepEqual(out.u8, msg.u8);
    plan.free();
    assert.throws(() => plan.encode(msg, cw));
    for (const buf of [msg, cw, llr, ws, out]) buf.free();
  }

  for (const api of [fecSimd, fecScalar]) {
    const n = 65536, k = 32769, flags = BobcatDecodeFlag.LOW_RAM_32K;
    const plan = api.createFecPlan(n, k);
    assert.ok(Object.isFrozen(plan.info));
    assert.equal(plan.info.wireFingerprintU64, api.wireFingerprint(n, k));
    assert.equal(plan.info.nBits, n);
    assert.equal(plan.info.kBits, k);
    assert.equal(plan.info.engineId, 4);
    assert.equal(plan.info.wireId, 7);
    assert.equal(plan.info.scratchBytes, 524288);
    assert.equal(plan.info.scratchBytesLowRam, 32768);
    assert.equal(plan.info.scratchBytesGreedy, 8192);
    const msg = api.allocAligned(api.packedBytes(k)), cw = api.allocAligned(n / 8);
    const llr = api.allocAligned(2 * n), ws = api.allocAligned(32768), out = api.allocAligned(msg.byteLength);
    msg.u8.fill(0x53);
    msg.u8[msg.byteLength - 1] = 1;
    plan.encode(msg, cw);
    for (let i = 0; i < n; i++) llr.i16[i] = (cw.u8[i >>> 3] & (1 << (i & 7))) ? -32768 : 32767;
    const opts = { flags, verifyFn: (candidate, bits) => {
      assert.equal(bits, k);
      assert.deepEqual(candidate, msg.u8);
      candidate.fill(0);
      return true;
    } };
    out.u8.fill(0xa5);
    const untouched = out.u8.slice();
    let thenCalls = 0;
    for (const verifyFn of [
      async () => false,
      async () => { throw new Error("invalid async verifier"); },
      () => ({ then() { thenCalls++; } }),
      () => 1,
      () => "",
    ]) {
      assert.throws(() => plan.decodeSoftQ8(llr, ws, out, { flags, verifyFn, maxVerifyCalls: 1 }),
                    /synchronous boolean/);
      assert.deepEqual(out.u8, untouched);
    }
    assert.equal(thenCalls, 0);
    for (const value of [null, undefined]) {
      let caught = false;
      try {
        api.decodeHard(n, k, cw, ws, out, {
          flags, verifyFn: () => { throw value; }, maxVerifyCalls: 1,
        });
      } catch (err) {
        caught = true;
        assert.equal(err, value);
      }
      assert.ok(caught);
      assert.deepEqual(out.u8, untouched);
    }
    assert.equal(plan.decodeSoftQ8(llr, ws, out, opts).verifyCalls, 1);
    assert.deepEqual(out.u8, msg.u8);
    out.u8.fill(0);
    assert.equal(api.decodeSoftQ8(n, k, llr, ws, out, opts).verifyCalls, 1);
    assert.deepEqual(out.u8, msg.u8);
    assert.throws(() => plan.decodeSoftQ8(cw, ws, out, opts), RangeError);
    assert.throws(() => plan.decodeSoftQ8(llr, ws, out, { flags, verifyFn: () => false, maxVerifyCalls: 1 }),
                  err => err.code === BobcatStatus.ERR_BUDGET_EXHAUSTED);
    assert.deepEqual(out.u8, msg.u8);
    plan.free();
    assert.throws(() => plan.decodeSoftQ8(llr, ws, out, opts));
    for (const buf of [msg, cw, llr, ws, out]) buf.free();
  }

  assert.equal(fecSimd.abiVersion, BOBCAT_ABI_VERSION);
  assert.equal(fecScalar.abiVersion, BOBCAT_ABI_VERSION);
  assert.equal(fecSimd.version, "2.0.0");
  assert.equal(fecScalar.version, "2.0.0");
  assert.equal(fecSimd.workspaceAlignment, BOBCAT_WORKSPACE_ALIGN);
  assert.equal(fecSimd.detectedIsa, BobcatIsa.WASM_SIMD128);
  assert.equal(fecScalar.detectedIsa, BobcatIsa.SCALAR);
  assert.equal(fecSimd.isaName(fecSimd.detectedIsa), "WASM_SIMD128");
  assert.equal(fecScalar.isaName(fecScalar.detectedIsa), "Scalar");
  assert.equal(fecSimd.statusString(BobcatStatus.ERR_BUDGET_EXHAUSTED), "BOBCAT_ERR_BUDGET_EXHAUSTED");
  assert.equal(BOBCAT_MAX_N_BITS, 65536);
  assert.equal(BOBCAT_DEFAULT_VERIFY_CALLS, 64);
  assert.equal(BOBCAT_SIP40_TAG_BITS, 40);
  assert.equal(BOBCAT_SIP40_KEY_BYTES, 16);

  console.log(
    `[Bobcat 2.0 FEC WASM] Loaded zero-import reactor modules: bobcat_simd128.wasm (${fecSimdBytes.length.toLocaleString()} B, ISA=${fecSimd.detectedIsa} ${fecSimd.isaName(fecSimd.detectedIsa)}) ` +
    `& bobcat_scalar.wasm (${fecScalarBytes.length.toLocaleString()} B, ISA=${fecScalar.detectedIsa} ${fecScalar.isaName(fecScalar.detectedIsa)}), exports=${fecWasmSyms.length}/26 BOBCAT_2.0`
  );

  // Exhaustive 65,536-pair boxplusQ4I8 & boxplusQ4Array KAT + SIMD128 == Scalar parity
  {
    const total = 65536;
    const sA = fecSimd.allocAligned(total), cA = fecScalar.allocAligned(total);
    const sB = fecSimd.allocAligned(total), cB = fecScalar.allocAligned(total);
    const sO = fecSimd.allocAligned(total), cO = fecScalar.allocAligned(total);
    let idx = 0;
    for (let a = -128; a <= 127; a++) {
      for (let b = -128; b <= 127; b++) {
        sA.i8[idx] = a; cA.i8[idx] = a;
        sB.i8[idx] = b; cB.i8[idx] = b;
        idx++;
      }
    }
    fecSimd.boxplusQ4Array(sA, sB, total, sO);
    fecScalar.boxplusQ4Array(cA, cB, total, cO);
    assert.deepEqual(sO.i8, cO.i8, "boxplusQ4Array 65,536-pair SIMD128 == Scalar");
    let fnv = 0xcbf29ce484222325n;
    for (let i = 0; i < total; i++) {
      fnv ^= BigInt(sO.u8[i]);
      fnv = (fnv * 0x100000001b3n) & 0xffffffffffffffffn;
    }
    assert.equal(fnv, 0x836152349828b74bn, "Normative 65,536-pair Q4 boxplus FNV-1a digest mismatch");
    for (const [a, b] of [[-128, -128], [-128, 127], [0, 45], [31, -19], [127, 127]]) {
      assert.equal(fecSimd.boxplusQ4I8(a, b), fecScalar.boxplusQ4I8(a, b));
    }
    sA.free(); cA.free(); sB.free(); cB.free(); sO.free(); cO.free();
  }

  // Layer-2 glareFilterQ4, combineXorQ4, sip40Seal/Open parity & tamper checks
  {
    const cnt = 259;
    const mBytes = packedBytes(cnt);
    const sRaw = fecSimd.allocAligned(cnt * 2), cRaw = fecScalar.allocAligned(cnt * 2);
    const sMsk = fecSimd.allocAligned(mBytes), cMsk = fecScalar.allocAligned(mBytes);
    const sOut = fecSimd.allocAligned(cnt), cOut = fecScalar.allocAligned(cnt);
    for (let i = 0; i < cnt; i++) {
      const v = i === 0 ? -32768 : i === 1 ? 32767 : ((i * 37) % 700) - 350;
      sRaw.i16[i] = v; cRaw.i16[i] = v;
      if (i % 11 === 3) {
        sMsk.u8[i >> 3] |= 1 << (i & 7);
        cMsk.u8[i >> 3] |= 1 << (i & 7);
      }
    }
    fecSimd.glareFilterQ4(sRaw, sMsk, cnt, sOut);
    fecScalar.glareFilterQ4(cRaw, cMsk, cnt, cOut);
    assert.deepEqual(sOut.i8, cOut.i8, "glareFilterQ4 SIMD128 == Scalar");
    for (let i = 0; i < cnt; i++) {
      if (i % 11 === 3) assert.equal(sOut.i8[i], 0);
    }

    const sXor = fecSimd.allocAligned(cnt), cXor = fecScalar.allocAligned(cnt);
    const sComb = fecSimd.allocAligned(cnt), cComb = fecScalar.allocAligned(cnt);
    for (let i = 0; i < cnt; i++) {
      const xv = ((i * 19 + 5) % 91) - 45;
      sXor.i8[i] = xv; cXor.i8[i] = xv;
    }
    fecSimd.combineXorQ4(cnt, sOut, sXor, sMsk, sComb);
    fecScalar.combineXorQ4(cnt, cOut, cXor, cMsk, cComb);
    assert.deepEqual(sComb.i8, cComb.i8, "combineXorQ4 SIMD128 == Scalar");

    for (const vs of [112, 128, 144, 224]) {
      const satBytes = packedBytes(vs);
      const sSat = fecSimd.allocAligned(satBytes), cSat = fecScalar.allocAligned(satBytes);
      const sQ4 = fecSimd.allocAligned(vs), cQ4 = fecScalar.allocAligned(vs);
      for (let i = 0; i < vs; i++) {
        if (i % 29 === 7) {
          sSat.u8[i >>> 3] |= 1 << (i & 7);
          cSat.u8[i >>> 3] |= 1 << (i & 7);
        }
      }
      fecSimd.glareFilterQuads224Q4(sRaw, null, vs, sQ4);
      fecScalar.glareFilterQuads224Q4(cRaw, null, vs, cQ4);
      assert.deepEqual(sQ4.i8, cQ4.i8, `glareFilterQuads224Q4(${vs}, null) SIMD128 == Scalar`);
      fecSimd.glareFilterQuads224Q4(sRaw, sSat, vs, sQ4);
      fecScalar.glareFilterQuads224Q4(cRaw, cSat, vs, cQ4);
      assert.deepEqual(sQ4.i8, cQ4.i8, `glareFilterQuads224Q4(${vs}, sat) SIMD128 == Scalar`);
      sSat.free(); cSat.free(); sQ4.free(); cQ4.free();
    }
    assert.equal(fecSimd.scratchBytes(512, 256, BobcatEffort.ULTRA_FAST, BobcatDecodeFlag.GREEDY_ONLY), 8192);
    sRaw.free(); cRaw.free(); sMsk.free(); cMsk.free(); sOut.free(); cOut.free();
    sXor.free(); cXor.free(); sComb.free(); cComb.free();
  }

  // Bit-FEC shapes (1..65,536 bits), efforts, LOW_RAM_32K, sip40 & JS verifyFn Chase escalation
  const macKey = new Uint8Array(16);
  const whitenKey = new Uint8Array(16);
  for (let i = 0; i < 16; i++) {
    macKey[i] = 0x21 + i;
    whitenKey[i] = 0xa1 + i;
  }

  const fecShapes = [
    { n: 64, k: 64, flags: 0, flips: [] },
    { n: 64, k: 1, flags: 0, flips: [3, 19, 41] },
    { n: 64, k: 48, flags: 0, flips: [5, 29] },
    { n: 128, k: 127, flags: 0, flips: [73] },
    { n: 256, k: 16, flags: 0, flips: [11, 77, 143, 211] },
    { n: 512, k: 256, flags: 0, flips: [7, 61, 139, 251, 389] },
    { n: 512, k: 256, flags: BobcatDecodeFlag.LOW_RAM_32K, flips: [9, 103, 277] },
    { n: 1024, k: 960, flags: 0, flips: [17, 521] },
    { n: 4096, k: 2048, flags: 0, flips: [31, 1033, 2557, 3911] },
    { n: 65536, k: 32768, flags: BobcatDecodeFlag.LOW_RAM_32K, flips: [101, 16389, 49157] },
  ];

  const sWsL2 = fecSimd.allocAligned(524288), cWsL2 = fecScalar.allocAligned(524288);
  const sWsL1 = fecSimd.allocAligned(32768), cWsL1 = fecScalar.allocAligned(32768);

  for (const sh of fecShapes) {
    const kBytes = packedBytes(sh.k);
    const nBytes = packedBytes(sh.n);
    const useSip = sh.k >= 48;
    const sMsg = fecSimd.allocAligned(kBytes), cMsg = fecScalar.allocAligned(kBytes);
    const sCw = fecSimd.allocAligned(nBytes), cCw = fecScalar.allocAligned(nBytes);
    const sLlr = fecSimd.allocAligned(sh.n), cLlr = fecScalar.allocAligned(sh.n);
    const sDec = fecSimd.allocAligned(kBytes), cDec = fecScalar.allocAligned(kBytes);

    if (useSip) {
      const pBytes = packedBytes(sh.k - 40);
      const sPay = fecSimd.allocAligned(pBytes), cPay = fecScalar.allocAligned(pBytes);
      for (let i = 0; i < pBytes; i++) {
        const v = (i * 53 + sh.n + sh.k) & 0xff;
        sPay.u8[i] = v; cPay.u8[i] = v;
      }
      const rem = (sh.k - 40) & 7;
      if (rem !== 0) {
        sPay.u8[pBytes - 1] &= (1 << rem) - 1;
        cPay.u8[pBytes - 1] &= (1 << rem) - 1;
      }
      fecSimd.sip40Seal(sh.n, sh.k, 0x12345678, macKey, whitenKey, sPay, sMsg);
      fecScalar.sip40Seal(sh.n, sh.k, 0x12345678, macKey, whitenKey, cPay, cMsg);
      assert.deepEqual(sMsg.u8, cMsg.u8, `sip40Seal (${sh.n},${sh.k}) parity`);

      const sOpenPay = fecSimd.allocAligned(pBytes);
      fecSimd.sip40Open(sh.n, sh.k, 0x12345678, macKey, whitenKey, sMsg, sOpenPay);
      assert.deepEqual(sOpenPay.u8, sPay.u8, `sip40Open (${sh.n},${sh.k}) payload round-trip`);
      sOpenPay.free(); sPay.free(); cPay.free();
    } else {
      for (let i = 0; i < kBytes; i++) {
        sMsg.u8[i] = (0xa5 + i * 17) & 0xff;
        cMsg.u8[i] = sMsg.u8[i];
      }
      const rem = sh.k & 7;
      if (rem !== 0) {
        sMsg.u8[kBytes - 1] &= (1 << rem) - 1;
        cMsg.u8[kBytes - 1] &= (1 << rem) - 1;
      }
    }

    fecSimd.encode(sh.n, sh.k, sMsg, sCw);
    fecScalar.encode(sh.n, sh.k, cMsg, cCw);
    assert.deepEqual(sCw.u8, cCw.u8, `FEC encode (${sh.n},${sh.k}) SIMD128 == Scalar`);

    for (let i = 0; i < sh.n; i++) {
      const bit = (sCw.u8[i >>> 3] >>> (i & 7)) & 1;
      const v = bit ? -24 : 24;
      sLlr.i8[i] = v; cLlr.i8[i] = v;
    }
    for (const f of sh.flips) {
      sLlr.i8[f] = (-sLlr.i8[f] / 3) | 0;
      cLlr.i8[f] = sLlr.i8[f];
    }

    const req = fecSimd.scratchBytes(sh.n, sh.k, BobcatEffort.DEEP, sh.flags);
    const sWs = req <= 32768 ? sWsL1 : sWsL2;
    const cWs = req <= 32768 ? cWsL1 : cWsL2;
    const opts = useSip
      ? { effort: BobcatEffort.DEEP, flags: sh.flags, sip40: { frameId: 0x12345678, macKey, whitenKey } }
      : { effort: BobcatEffort.DEEP, flags: sh.flags | (sh.k < sh.n ? BobcatDecodeFlag.ALLOW_UNVERIFIED : 0) };

    const dS = fecSimd.decodeSoft(sh.n, sh.k, sLlr, sWs, sDec, opts);
    const dC = fecScalar.decodeSoft(sh.n, sh.k, cLlr, cWs, cDec, opts);
    assert.deepEqual(sDec.u8, sMsg.u8, `FEC decodeSoft (${sh.n},${sh.k}) recovery`);
    assert.deepEqual(sDec.u8, cDec.u8, `FEC decodeSoft (${sh.n},${sh.k}) SIMD128 == Scalar`);
    assert.equal(dS.verifyCalls, dC.verifyCalls, `FEC decodeSoft (${sh.n},${sh.k}) verifyCalls parity`);
    assert.equal(dS.subblocks, dC.subblocks);
    assert.equal(dS.flagsOut, dC.flagsOut);

    // Hard noiseless round-trip parity
    sDec.u8.fill(0); cDec.u8.fill(0);
    const hS = fecSimd.decodeHard(sh.n, sh.k, sCw, sWs, sDec, opts);
    const hC = fecScalar.decodeHard(sh.n, sh.k, cCw, cWs, cDec, opts);
    assert.deepEqual(sDec.u8, sMsg.u8, `FEC decodeHard (${sh.n},${sh.k}) recovery`);
    assert.deepEqual(cDec.u8, cMsg.u8);
    assert.equal(hS.verifyCalls, hC.verifyCalls);

    sMsg.free(); cMsg.free(); sCw.free(); cCw.free(); sLlr.free(); cLlr.free(); sDec.free(); cDec.free();
  }

  // Multi-candidate JS verifyFn Chase search + fail-closed non-mutation + budget cap + knownMask pinning
  {
    const n = 64, k = 32;
    const sMsg = fecSimd.allocAligned(4), sCw = fecSimd.allocAligned(8);
    const sLlr = fecSimd.allocAligned(64), sOut = fecSimd.allocAligned(4);
    sMsg.u8.set([0xde, 0xad, 0xbe, 0xef]);
    fecSimd.encode(n, k, sMsg, sCw);

    // Fail-closed: missing verifyFn/sip40 without ALLOW_UNVERIFIED -> ERR_INVALID_ARG, 0 bytes mutated
    for (let i = 0; i < n; i++) {
      sLlr.i8[i] = ((sCw.u8[i >>> 3] >>> (i & 7)) & 1) ? -20 : 20;
    }
    sOut.u8.fill(0xaa);
    assert.throws(
      () => fecSimd.decodeSoft(n, k, sLlr, sWsL1, sOut, {}),
      (err) => err instanceof BobcatError && err.code === BobcatStatus.ERR_INVALID_ARG
    );
    assert.deepEqual(sOut.u8, new Uint8Array([0xaa, 0xaa, 0xaa, 0xaa]), "msgOut must remain untouched on ERR_INVALID_ARG");

    // Budget exhaustion: verifyFn always returns false with maxVerifyCalls=3 -> ERR_BUDGET_EXHAUSTED, verifyCalls === 3, 0 bytes mutated
    let jsCalls = 0;
    let budgetErr = null;
    try {
      fecSimd.decodeSoft(n, k, sLlr, sWsL1, sOut, {
        effort: BobcatEffort.DEEP,
        maxVerifyCalls: 3,
        verifyFn: () => { jsCalls++; return false; },
      });
    } catch (err) {
      budgetErr = err;
    }
    assert.ok(budgetErr instanceof BobcatError);
    assert.equal(budgetErr.code, BobcatStatus.ERR_BUDGET_EXHAUSTED);
    assert.equal(jsCalls, 3);
    assert.equal(budgetErr.fecDiag.verifyCalls, 3);
    assert.ok((budgetErr.fecDiag.flagsOut & BobcatDiagFlag.BUDGET_HIT) !== 0);
    assert.deepEqual(sOut.u8, new Uint8Array([0xaa, 0xaa, 0xaa, 0xaa]), "msgOut must remain untouched on ERR_BUDGET_EXHAUSTED");

    // Multi-candidate Chase recovery via JS verifyFn + knownMask pinning
    for (const pos of [2, 11, 27, 44, 59]) {
      sLlr.i8[pos] = (-sLlr.i8[pos] / 8) | 0;
    }
    const km = new Uint8Array([0xff, 0x00, 0x00, 0x00]);
    const kb = new Uint8Array([0xde, 0x00, 0x00, 0x00]);
    let seenPinned = 0;
    const diagWin = fecSimd.decodeSoft(n, k, sLlr, sWsL1, sOut, {
      effort: BobcatEffort.DEEP,
      knownMask: km,
      knownBits: kb,
      verifyFn: (candU8, kBitsArg) => {
        assert.equal(kBitsArg, k);
        assert.equal(candU8[0], 0xde, "knownMask byte 0 must be pinned on every candidate");
        seenPinned++;
        return candU8[0] === 0xde && candU8[1] === 0xad && candU8[2] === 0xbe && candU8[3] === 0xef;
      },
    });
    assert.ok(seenPinned >= 1);
    assert.equal(diagWin.verifyCalls, seenPinned);
    assert.ok((diagWin.flagsOut & BobcatDiagFlag.VERIFIED) !== 0);
    assert.deepEqual(sOut.u8, sMsg.u8);

    sMsg.free(); sCw.free(); sLlr.free(); sOut.free();
  }

  sWsL1.free(); cWsL1.free(); sWsL2.free(); cWsL2.free();
  fecSimd.dispose(); fecScalar.dispose();
  console.log("[Bobcat 2.0 FEC WASM] Primary 26-export Bit-FEC & Layer-2 Suite: ALL PASS!");
}

// ============================================================================
// 1. Companion BOBCAT_2.0 (67-symbol Classical Standards) Suite
// ============================================================================
assert.equal(softDecision.loadBobcatSoftDecisionWasm, loadBobcatSoftDecisionWasm);
const simdBytes = fs.readFileSync(simdPath);
const scalarBytes = fs.readFileSync(scalarPath);

const simdMod = new WebAssembly.Module(simdBytes);
const scalarMod = new WebAssembly.Module(scalarBytes);

// Zero imports & exact 67/67 BOBCAT_2.0 C99 ABI + malloc + free exports.
assert.deepEqual(WebAssembly.Module.imports(simdMod), [], "bobcat_soft_decision_simd128.wasm must have 0 imports");
assert.deepEqual(WebAssembly.Module.imports(scalarMod), [], "bobcat_soft_decision_scalar.wasm must have 0 imports");

const simdExports = WebAssembly.Module.exports(simdMod).map((e) => e.name).sort();
const scalarExports = WebAssembly.Module.exports(scalarMod).map((e) => e.name).sort();
assert.deepEqual(simdExports, scalarExports, "SIMD128 and Scalar export sets must match identically");
const manifestSyms = fs.readFileSync(path.join(repoRootDir, "abi/soft_decision_exports.txt"), "utf8")
  .split(/\r?\n/)
  .map((l) => l.trim())
  .filter((l) => l.length > 0)
  .sort();
const wasmBobcatSyms = simdExports.filter((n) => n.startsWith("bobcat_")).sort();
assert.equal(manifestSyms.length, 67, "abi/soft_decision_exports.txt must contain exact 67 BOBCAT_2.0 symbols");
assert.deepEqual(wasmBobcatSyms, manifestSyms, "WASM bobcat_* exports must match abi/soft_decision_exports.txt 1:1");
const bobcatFnCount = wasmBobcatSyms.length;
assert.ok(simdExports.includes("malloc") && simdExports.includes("free") && simdExports.includes("memory"));

// A shared version number does not make module entry points interchangeable.
const abiMismatch = err => err instanceof BobcatError && err.code === BobcatStatus.ERR_ABI_MISMATCH;
await assert.rejects(loadBobcatWasm(simdMod), abiMismatch);
await assert.rejects(loadBobcatSoftDecisionWasm(fs.readFileSync(fecScalarPath)), abiMismatch);

const simd = await loadBobcatSoftDecisionWasm(simdMod);
const scalar = await loadBobcatSoftDecisionWasm(scalarMod);

assert.equal(simd.abiVersion, BOBCAT_ABI_VERSION);
assert.equal(scalar.abiVersion, BOBCAT_ABI_VERSION);
assert.equal(simd.version, "2.0.0");
assert.equal(scalar.version, "2.0.0");
assert.equal(simd.workspaceAlignment, BOBCAT_WORKSPACE_ALIGN);
assert.equal(simd.detectedIsa, BobcatIsa.WASM_SIMD128, "SIMD128 build must detect BOBCAT_ISA_WASM_SIMD128 (8)");
assert.equal(scalar.detectedIsa, BobcatIsa.SCALAR, "Scalar build must detect BOBCAT_ISA_SCALAR (1)");
assert.equal(simd.isaName(simd.detectedIsa), "WASM_SIMD128");
assert.equal(scalar.isaName(scalar.detectedIsa), "Scalar");

console.log(
  `[Bobcat SD WASM] Loaded zero-import reactor modules: bobcat_soft_decision_simd128.wasm (${simdBytes.length.toLocaleString()} B, ISA=${simd.detectedIsa} ${simd.isaName(simd.detectedIsa)}) ` +
  `& bobcat_soft_decision_scalar.wasm (${scalarBytes.length.toLocaleString()} B, ISA=${scalar.detectedIsa} ${scalar.isaName(scalar.detectedIsa)}), exports=${bobcatFnCount}/67 BOBCAT_2.0`
);

function getBitMsb(u8, bitIdx) {
  return (u8[bitIdx >>> 3] >>> (7 - (bitIdx & 7))) & 1;
}

function setBitMsb(u8, bitIdx, val) {
  const mask = 1 << (7 - (bitIdx & 7));
  if (val) u8[bitIdx >>> 3] |= mask;
  else u8[bitIdx >>> 3] &= ~mask;
}

function assertTypedEqual(a, b, label) {
  assert.equal(a.length, b.length, `${label}: length mismatch (${a.length} vs ${b.length})`);
  for (let i = 0; i < a.length; i++) {
    if (a[i] !== b[i]) {
      assert.fail(`${label}: mismatch at [${i}]: simd=${a[i]} vs scalar=${b[i]}`);
    }
  }
}

function makeRefBuf(mod, count = 128, val = 2800) {
  const b = mod.allocAligned(count * 2);
  b.i16.fill(val, 0, count);
  return b;
}

// ============================================================================
// 2. KATs & Bit-Exact Parity Across All 8 Bobcat Subsystems
// ============================================================================

// --- Subsystem 1: Verify (Quantizer 65,536-value sweep + LLR Accumulate/Finalize + Posterior KATs) ---
{
  const katIn = new Int16Array([0, 256, 4096, -4096, 32767, -32768]);
  const expW8 = new Int8Array([0, 3, 46, -46, 127, -127]);
  const expW16 = new Int16Array([0, 92, 1477, -1477, 11818, -11819]);

  for (const [tag, mod] of [["simd128", simd], ["scalar", scalar]]) {
    const inBuf = mod.allocAligned(16);
    const out8 = mod.allocAligned(16);
    const out16 = mod.allocAligned(16);
    inBuf.i16.set(katIn);
    mod.quantize(524288, inBuf, 8, out8, 12, 6);
    mod.quantize(524288, inBuf, 16, out16, 12, 12);
    assertTypedEqual(out8.i8.subarray(0, 6), expW8, `quantize w8 KAT (${tag})`);
    assertTypedEqual(out16.i16.subarray(0, 6), expW16, `quantize w16 KAT (${tag})`);
    inBuf.free(); out8.free(); out16.free();
  }

  // Full 65,536 int16 sweep parity across dyadic & non-dyadic sigma2_q20
  const nChunk = 32768;
  const sIn = simd.allocAligned(nChunk * 2), cIn = scalar.allocAligned(nChunk * 2);
  const sO8 = simd.allocAligned(nChunk), cO8 = scalar.allocAligned(nChunk);
  const sO16 = simd.allocAligned(nChunk * 2), cO16 = scalar.allocAligned(nChunk * 2);
  for (const baseVal of [-32768, 0]) {
    for (let i = 0; i < nChunk; i++) {
      sIn.i16[i] = baseVal + i;
      cIn.i16[i] = baseVal + i;
    }
    for (const sigma2 of [524288, 349525]) {
      simd.quantize(sigma2, sIn, 8, sO8, nChunk * 2, nChunk);
      scalar.quantize(sigma2, cIn, 8, cO8, nChunk * 2, nChunk);
      assertTypedEqual(sO8.i8, cO8.i8, `quantize 65k w8 sigma2=${sigma2} base=${baseVal}`);

      simd.quantize(sigma2, sIn, 16, sO16, nChunk * 2, nChunk * 2);
      scalar.quantize(sigma2, cIn, 16, cO16, nChunk * 2, nChunk * 2);
      assertTypedEqual(sO16.i16, cO16.i16, `quantize 65k w16 sigma2=${sigma2} base=${baseVal}`);
    }
  }
  sIn.free(); cIn.free(); sO8.free(); cO8.free(); sO16.free(); cO16.free();

  // LLR accumulate + finalize parity across 1,037 samples (odd tail)
  const accLen = 1037;
  const sAcc = simd.allocAligned(accLen * 2), cAcc = scalar.allocAligned(accLen * 2);
  const sFrm = simd.allocAligned(accLen), cFrm = scalar.allocAligned(accLen);
  const sMsk = simd.allocAligned(accLen), cMsk = scalar.allocAligned(accLen);
  const sFin = simd.allocAligned(accLen), cFin = scalar.allocAligned(accLen);
  for (let i = 0; i < accLen; i++) {
    const v = ((i * 37 + 11) % 255) - 127;
    const m = (i % 7 === 3) ? 1 : 0;
    sFrm.i8[i] = v; cFrm.i8[i] = v;
    sMsk.u8[i] = m; cMsk.u8[i] = m;
  }
  for (const wt of [96, 310, 512]) {
    simd.llrAccumulate(sAcc, sFrm, sMsk, accLen, wt);
    scalar.llrAccumulate(cAcc, cFrm, cMsk, accLen, wt);
  }
  assertTypedEqual(sAcc.i16.subarray(0, accLen), cAcc.i16.subarray(0, accLen), "llrAccumulate parity");
  simd.llrFinalizeI8(sAcc, sFin, accLen);
  scalar.llrFinalizeI8(cAcc, cFin, accLen);
  assertTypedEqual(sFin.i8.subarray(0, accLen), cFin.i8.subarray(0, accLen), "llrFinalizeI8 parity");
  sAcc.free(); cAcc.free(); sFrm.free(); cFrm.free(); sMsk.free(); cMsk.free(); sFin.free(); cFin.free();

  // Standalone bobcat_verify boundary KATs + parity
  const sVws = simd.allocAligned(4352), cVws = scalar.allocAligned(4352);
  const cands = [
    { logMassLo: 0n, logMassHi: 0n, index: 0, checked: BobcatCheckFlag.REENCODE, failed: 0, residualRank: 0 },
    { logMassLo: -1310720n, logMassHi: -1310720n, index: 1, checked: BobcatCheckFlag.REENCODE, failed: 0, residualRank: 0 },
  ];
  const vrS = simd.verify({ oddsBits: 19, looks: 1 }, { flags: BobcatVerifyFlag.COMPLETE, omittedHi: BOBCAT_LOG_ZERO, referenceLo: 1310720n }, cands, sVws);
  const vrC = scalar.verify({ oddsBits: 19, looks: 1 }, { flags: BobcatVerifyFlag.COMPLETE, omittedHi: BOBCAT_LOG_ZERO, referenceLo: 1310720n }, cands, cVws);
  assert.deepEqual(vrS, vrC, "verify KAT parity");
  assert.equal(vrS.logPostRatio, 1245184n);
  assert.equal(vrS.accepted, 1);
  assert.equal(vrS.pfaBoundLog2, -20);
  assert.equal(vrS.flags, 63);
  sVws.free(); cVws.free();
}

// --- Subsystem 2: RS1B (CCSDS 255/223 Batch=64 Hard + 155/125 Soft GMD-Chase64) ---
{
  const ccsdsParams = { n: 255, k: 223, polynomial: 0x187, fcr: 112, prim: 11, basis: BobcatRsBasis.CCSDS_DUAL, softMode: 0 };
  const sPlan64 = simd.createPlan(BobcatCodec.RS1B, ccsdsParams, 64);
  const cPlan64 = scalar.createPlan(BobcatCodec.RS1B, ccsdsParams, 64);

  const sMsg = simd.allocAligned(64 * 223), cMsg = scalar.allocAligned(64 * 223);
  const sCw = simd.allocAligned(64 * 255), cCw = scalar.allocAligned(64 * 255);
  const sRx = simd.allocAligned(64 * 255), cRx = scalar.allocAligned(64 * 255);
  const sOut = simd.allocAligned(64 * 255), cOut = scalar.allocAligned(64 * 255);
  for (let i = 0; i < 64 * 223; i++) {
    const v = (i * 29 + 7) & 0xff;
    sMsg.u8[i] = v; cMsg.u8[i] = v;
  }
  sPlan64.encode(sMsg, sCw);
  cPlan64.encode(cMsg, cCw);
  assertTypedEqual(sCw.u8, cCw.u8, "RS1B CCSDS 255/223 B=64 encode");

  sRx.u8.set(sCw.u8);
  cRx.u8.set(cCw.u8);
  for (let w = 0; w < 64; w++) {
    for (let e = 0; e < 12; e++) {
      const pos = w * 255 + ((e * 19 + w) % 255);
      sRx.u8[pos] ^= 0x5a + e;
      cRx.u8[pos] ^= 0x5a + e;
    }
  }
  const repS = sPlan64.decode(sRx, sOut);
  const repC = cPlan64.decode(cRx, cOut);
  assert.deepEqual(repS, repC, "RS1B CCSDS 255/223 B=64 hard decode reports");
  assertTypedEqual(sOut.u8, sCw.u8, "RS1B CCSDS 255/223 B=64 hard recovery");
  assertTypedEqual(sOut.u8, cOut.u8, "RS1B CCSDS 255/223 B=64 parity");
  sMsg.free(); cMsg.free(); sCw.free(); cCw.free(); sRx.free(); cRx.free(); sOut.free(); cOut.free();
  sPlan64.dispose(); cPlan64.dispose();

  // Soft GMD+Chase64 on QR(26,19) + 160-bit Glare Bit-Erasures on RS(155,125) over 0x11D
  {
    const gmdParams = { n: 26, k: 19, polynomial: 0x11d, fcr: 0, prim: 1, basis: BobcatRsBasis.POLY, softMode: BobcatRsSoftMode.GMD_CHASE };
    const sPlG = simd.createPlan(BobcatCodec.RS1B, gmdParams, 1);
    const cPlG = scalar.createPlan(BobcatCodec.RS1B, gmdParams, 1);
    const smG = simd.allocAligned(19), cmG = scalar.allocAligned(19);
    const scG = simd.allocAligned(26), ccG = scalar.allocAligned(26);
    const sdG = simd.allocAligned(26), cdG = scalar.allocAligned(26);
    const slG = simd.allocAligned(26 * 8 * 2), clG = scalar.allocAligned(26 * 8 * 2);
    const sRef = makeRefBuf(simd, 64, 4096), cRef = makeRefBuf(scalar, 64, 4096);
    for (let i = 0; i < 19; i++) { smG.u8[i] = (i * 43 + 19) & 0xff; cmG.u8[i] = smG.u8[i]; }
    sPlG.encode(smG, scG, 19, 26);
    cPlG.encode(cmG, ccG, 19, 26);
    for (let b = 0; b < 26 * 8; b++) {
      const v = getBitMsb(scG.u8, b) ? -14000 : 14000;
      slG.i16[b] = v; clG.i16[b] = v;
    }
    for (const idx of [5, 37, 89, 141]) {
      slG.i16[idx] = (-slG.i16[idx] / 16) | 0;
      clG.i16[idx] = slG.i16[idx];
    }
    const rsSoftPol = { faBits: 20, oddsBits: 8, looks: 1 };
    const sSrG = sPlG.decodeSoft({ policy: rsSoftPol, dataBuf: slG, count: 26 * 8, width: 16, refBuf: sRef, refCount: 64 }, sdG, null, 26);
    const cSrG = cPlG.decodeSoft({ policy: rsSoftPol, dataBuf: clG, count: 26 * 8, width: 16, refBuf: cRef, refCount: 64 }, cdG, null, 26);
    assert.deepEqual(sSrG, cSrG, "RS1B 26/19 GMD-Chase64 report parity");
    assert.equal(sSrG[0].verify.accepted, 1);
    assertTypedEqual(sdG.u8.subarray(0, 26), scG.u8.subarray(0, 26), "RS1B 26/19 GMD-Chase64 recovery");
    smG.free(); cmG.free(); scG.free(); ccG.free(); sdG.free(); cdG.free(); slG.free(); clG.free(); sRef.free(); cRef.free();
    sPlG.dispose(); cPlG.dispose();
  }
  {
    const glareParams = { n: 155, k: 125, polynomial: 0x11d, fcr: 1, prim: 1, basis: BobcatRsBasis.POLY, softMode: BobcatRsSoftMode.BIT_ERASURES };
    const sPlanSoft = simd.createPlan(BobcatCodec.RS1B, glareParams, 1);
    const cPlanSoft = scalar.createPlan(BobcatCodec.RS1B, glareParams, 1);
    const sm1 = simd.allocAligned(125), cm1 = scalar.allocAligned(125);
    const sc1 = simd.allocAligned(155), cc1 = scalar.allocAligned(155);
    const sd1 = simd.allocAligned(155), cd1 = scalar.allocAligned(155);
    const sEr = simd.allocAligned(155), cEr = scalar.allocAligned(155);
    const sl1 = simd.allocAligned(155 * 8 * 2), cl1 = scalar.allocAligned(155 * 8 * 2);
    for (let i = 0; i < 125; i++) { sm1.u8[i] = (i * 43 + 19) & 0xff; cm1.u8[i] = sm1.u8[i]; }
    sPlanSoft.encode(sm1, sc1, 125, 155);
    cPlanSoft.encode(cm1, cc1, 125, 155);
    for (let b = 0; b < 155 * 8; b++) {
      const v = getBitMsb(sc1.u8, b) ? -5632 : 5632;
      sl1.i16[b] = v; cl1.i16[b] = v;
    }
    for (let u = 0; u < 160; u++) {
      const bitPos = (u * 5 + 11) % (155 * 8);
      setBitMsb(sEr.u8, bitPos, 1);
      setBitMsb(cEr.u8, bitPos, 1);
      sl1.i16[bitPos] = -sl1.i16[bitPos];
      cl1.i16[bitPos] = -cl1.i16[bitPos];
    }
    const rsSoftPol = { oddsBits: 10, looks: 1 };
    const sSr = sPlanSoft.decodeSoft({ policy: rsSoftPol, dataBuf: sl1, count: 155 * 8, width: 16 }, sd1, sEr, 155);
    const cSr = cPlanSoft.decodeSoft({ policy: rsSoftPol, dataBuf: cl1, count: 155 * 8, width: 16 }, cd1, cEr, 155);
    assert.deepEqual(sSr, cSr, "RS1B 155/125 Glare 160b report parity");
    assert.equal(sSr[0].verify.accepted, 1);
    assertTypedEqual(sd1.u8.subarray(0, 155), sc1.u8.subarray(0, 155), "RS1B 155/125 Glare 160b recovery");
    sm1.free(); cm1.free(); sc1.free(); cc1.free(); sd1.free(); cd1.free(); sEr.free(); cEr.free(); sl1.free(); cl1.free();
    sPlanSoft.dispose(); cPlanSoft.dispose();
  }
}

// --- Subsystem 3: Golay & Short Block Codes (M17 Turyn ML + Batch Scan + POCSAG32/TC63 Syndrome ACS) ---
{
  for (const [prof, dataBytes, wireBytes, obsBits, flipIdx] of [
    [BobcatShortProfile.M17, 2, 3, 24, [1, 9]],
    [BobcatShortProfile.POCSAG32, 3, 4, 32, [3, 17]],
    [BobcatShortProfile.TC63, 7, 8, 64, [5, 41]],
  ]) {
    const gp = { profile: prof, algorithm: BobcatShortAlg.ML };
    const sPl = simd.createPlan(BobcatCodec.GOLAY_SHORT, gp, 1);
    const cPl = scalar.createPlan(BobcatCodec.GOLAY_SHORT, gp, 1);
    const sIn = simd.allocAligned(dataBytes), cIn = scalar.allocAligned(dataBytes);
    const sCw = simd.allocAligned(wireBytes), cCw = scalar.allocAligned(wireBytes);
    const sOut = simd.allocAligned(dataBytes), cOut = scalar.allocAligned(dataBytes);
    const sLlr = simd.allocAligned(obsBits * 2), cLlr = scalar.allocAligned(obsBits * 2);
    const sRef = makeRefBuf(simd, 48, 2800), cRef = makeRefBuf(scalar, 48, 2800);

    if (prof === BobcatShortProfile.M17) {
      sIn.u8[0] = 0x25; sIn.u8[1] = 0x70;
    } else if (prof === BobcatShortProfile.POCSAG32) {
      sIn.u8[0] = 0x9c; sIn.u8[1] = 0x53; sIn.u8[2] = 0xa8;
    } else {
      for (let i = 0; i < 7; i++) sIn.u8[i] = (0x31 + i * 23) & 0xff;
    }
    cIn.u8.set(sIn.u8.subarray(0, dataBytes));

    sPl.encode(sIn, sCw, dataBytes, wireBytes);
    cPl.encode(cIn, cCw, dataBytes, wireBytes);
    assertTypedEqual(sCw.u8.subarray(0, wireBytes), cCw.u8.subarray(0, wireBytes), `Golay/Short prof=${prof} encode`);

    for (let b = 0; b < obsBits; b++) {
      let v = getBitMsb(sCw.u8, b) ? -2400 : 2400;
      if (flipIdx.includes(b)) v = (-v / 8) | 0;
      sLlr.i16[b] = v; cLlr.i16[b] = v;
    }
    const pol = { faBits: 20, oddsBits: 8, looks: 1 };
    const srS = sPl.decodeSoft({ policy: pol, dataBuf: sLlr, count: obsBits, width: 16, refBuf: sRef, refCount: 48 }, sOut, null, dataBytes);
    const srC = cPl.decodeSoft({ policy: pol, dataBuf: cLlr, count: obsBits, width: 16, refBuf: cRef, refCount: 48 }, cOut, null, dataBytes);
    assert.deepEqual(srS, srC, `Golay/Short prof=${prof} soft report parity`);
    assertTypedEqual(sOut.u8.subarray(0, dataBytes), sIn.u8.subarray(0, dataBytes), `Golay/Short prof=${prof} recovery`);

    // Also test shortDecodeBatch (64 looks, inverted polarity winning look #37) on M17
    if (prof === BobcatShortProfile.M17) {
      const looks = 64;
      const bp = { profile: BobcatShortProfile.M17, algorithm: BobcatShortAlg.ML, flags: BobcatShortFlag.POLARITY_INVARIANT | BobcatShortFlag.ANTIPODAL_HALF_SPACE, cosetMask: 0x00208104n };
      const sPlHalf = simd.createPlan(BobcatCodec.GOLAY_SHORT, bp, 1);
      const sCwHalf = simd.allocAligned(3);
      sPlHalf.encode(sIn, sCwHalf, 2, 3);
      const sBatchLlr = simd.allocAligned(looks * 24 * 2), cBatchLlr = scalar.allocAligned(looks * 24 * 2);
      const sBws = simd.allocAligned(524288), cBws = scalar.allocAligned(524288);
      const sBout = simd.allocAligned(2), cBout = scalar.allocAligned(2);
      let st = 0x13579bdf;
      for (let i = 0; i < looks * 24; i++) {
        st ^= st << 13; st ^= st >>> 17; st ^= st << 5;
        const noise = ((st & 0xff) - 128) * 3;
        sBatchLlr.i16[i] = noise; cBatchLlr.i16[i] = noise;
      }
      for (let b = 0; b < 24; b++) {
        // Inverted polarity (-LLR for 0, +LLR for 1) at look 37
        const inv = getBitMsb(sCwHalf.u8, b) ? 6400 : -6400;
        sBatchLlr.i16[37 * 24 + b] = inv;
        cBatchLlr.i16[37 * 24 + b] = inv;
      }
      const brS = simd.shortDecodeBatch(bp, { policy: { faBits: 20, oddsBits: 4, looks: 1 }, dataBuf: sBatchLlr, count: looks * 24, width: 16, refBuf: sRef, refCount: 48 }, looks, sBws, sBout, 2);
      const brC = scalar.shortDecodeBatch(bp, { policy: { faBits: 20, oddsBits: 4, looks: 1 }, dataBuf: cBatchLlr, count: looks * 24, width: 16, refBuf: cRef, refCount: 48 }, looks, cBws, cBout, 2);
      assert.deepEqual(brS, brC, "Golay M17 shortDecodeBatch 64-look parity");
      assert.equal(brS.hypothesisIndex, 37);
      assert.equal(brS.polarityFlipped, 1);
      assertTypedEqual(sBout.u8.subarray(0, 2), sIn.u8.subarray(0, 2), "Golay M17 shortDecodeBatch payload");
      sCwHalf.free(); sPlHalf.dispose(); sBatchLlr.free(); cBatchLlr.free(); sBws.free(); cBws.free(); sBout.free(); cBout.free();
    }

    sIn.free(); cIn.free(); sCw.free(); cCw.free(); sOut.free(); cOut.free(); sLlr.free(); cLlr.free(); sRef.free(); cRef.free();
    sPl.dispose(); cPl.dispose();
  }

  // P25_NID (64, 16) Nested_8K 16-pt SIMD Walsh: sum_abs <= 32767 (int16) & sum_abs > 32767 (int32) + TAIL_CELL & TAIL_ANALYTIC
  {
    const gp = { profile: BobcatShortProfile.P25_NID, algorithm: BobcatShortAlg.ML };
    const sPl = simd.createPlan(BobcatCodec.GOLAY_SHORT, gp, 1);
    const cPl = scalar.createPlan(BobcatCodec.GOLAY_SHORT, gp, 1);
    const sIn = simd.allocAligned(2), cIn = scalar.allocAligned(2);
    const sCw = simd.allocAligned(8), cCw = scalar.allocAligned(8);
    const sOut = simd.allocAligned(2), cOut = scalar.allocAligned(2);
    const sLlr = simd.allocAligned(64 * 2), cLlr = scalar.allocAligned(64 * 2);
    const sRef = makeRefBuf(simd, 48, 2600), cRef = makeRefBuf(scalar, 48, 2600);
    // NAC = 0x293, legal DUID = 0x5 -> 0x2935
    sIn.u8[0] = 0x29; sIn.u8[1] = 0x35;
    cIn.u8.set(sIn.u8.subarray(0, 2));
    sPl.encode(sIn, sCw, 2, 8);
    cPl.encode(cIn, cCw, 2, 8);
    assertTypedEqual(sCw.u8.subarray(0, 8), cCw.u8.subarray(0, 8), "P25_NID encode");

    for (const [baseMag, tailMode, calId, oddsBits] of [
      [420, 1, 0, 8],            // sum_abs <= 32767, BOBCAT_TAIL_ANALYTIC (1)
      [420, 2, 3251454749, 10],  // sum_abs <= 32767, BOBCAT_TAIL_CELL (2) SHORT_P25_NID_ML_B10_L1
      [2400, 1, 0, 10],          // sum_abs > 32767, BOBCAT_TAIL_ANALYTIC (1)
      [2400, 2, 3251454749, 10], // sum_abs > 32767, BOBCAT_TAIL_CELL (2)
    ]) {
      for (let b = 0; b < 64; b++) {
        let v = getBitMsb(sCw.u8, b) ? -baseMag : baseMag;
        if (b === 3 || b === 19 || b === 41 || b === 63) v = (-v / 3) | 0;
        sLlr.i16[b] = v; cLlr.i16[b] = v;
      }
      const pol = { tailMode, faBits: 20, oddsBits, looks: 1, calibrationId: calId, esN0Q20: tailMode === 2 ? 3166648 : 0 };
      const srS = sPl.decodeSoft({ policy: pol, dataBuf: sLlr, count: 64, width: 16, refBuf: sRef, refCount: 48 }, sOut, null, 2);
      const srC = cPl.decodeSoft({ policy: pol, dataBuf: cLlr, count: 64, width: 16, refBuf: cRef, refCount: 48 }, cOut, null, 2);
      assert.deepEqual(srS, srC, `P25_NID Nested_8K mag=${baseMag} tail=${tailMode} parity`);
      assert.equal(srS[0].verify.accepted, 1);
      assertTypedEqual(sOut.u8.subarray(0, 2), sIn.u8.subarray(0, 2), `P25_NID Nested_8K mag=${baseMag} tail=${tailMode} recovery`);
    }
    sIn.free(); cIn.free(); sCw.free(); cCw.free(); sOut.free(); cOut.free(); sLlr.free(); cLlr.free(); sRef.free(); cRef.free();
    sPl.dispose(); cPl.dispose();
  }

  // QR1H(208, 72) Order-2 with BOBCAT_OSD_FLAG_DMIN_TAIL (Cheap Byte Bound U + pure-pivot bytes + 8 zero-LLR erasures)
  {
    const op = { profile: BobcatOsdProfile.QR1H, order: 2, n: 208, k: 72, flags: 1 };
    const sPl = simd.createPlan(BobcatCodec.OSD, op, 1);
    const cPl = scalar.createPlan(BobcatCodec.OSD, op, 1);
    const sIn = simd.allocAligned(9), cIn = scalar.allocAligned(9);
    const sCw = simd.allocAligned(26), cCw = scalar.allocAligned(26);
    const sOut = simd.allocAligned(9), cOut = scalar.allocAligned(9);
    const sLlr = simd.allocAligned(208 * 2), cLlr = scalar.allocAligned(208 * 2);
    const sRef = makeRefBuf(simd, 32, 2400), cRef = makeRefBuf(scalar, 32, 2400);
    for (let i = 0; i < 9; i++) { sIn.u8[i] = (0xa5 ^ (i * 17)) & 0xff; cIn.u8[i] = sIn.u8[i]; }
    sPl.encode(sIn, sCw, 9, 26);
    cPl.encode(cIn, cCw, 9, 26);
    for (let j = 0; j < 208; j++) {
      const bit = getBitMsb(sCw.u8, j);
      const mag = (j >>> 3) < 8 ? 3800 : 1050;
      sLlr.i16[j] = bit ? -mag : mag;
    }
    for (let e = 0; e < 8; e++) sLlr.i16[72 + e * 13] = 0;
    cLlr.i16.set(sLlr.i16.subarray(0, 208));
    const pol = { faBits: 20, oddsBits: 12, looks: 1, requiredChecks: BobcatCheckFlag.SYNC };
    const srS = sPl.decodeSoft({ policy: pol, dataBuf: sLlr, count: 208, width: 16, refBuf: sRef, refCount: 32 }, sOut, null, 9);
    const srC = cPl.decodeSoft({ policy: pol, dataBuf: cLlr, count: 208, width: 16, refBuf: cRef, refCount: 32 }, cOut, null, 9);
    assert.deepEqual(srS, srC, "OSD QR1H CheapByte DMIN_TAIL report parity");
    assert.equal(srS[0].verify.accepted, 1);
    assertTypedEqual(sOut.u8.subarray(0, 9), sIn.u8.subarray(0, 9), "OSD QR1H CheapByte DMIN_TAIL recovery");
    sIn.free(); cIn.free(); sCw.free(); cCw.free(); sOut.free(); cOut.free(); sLlr.free(); cLlr.free(); sRef.free(); cRef.free();
    sPl.dispose(); cPl.dispose();
  }
}

// --- Subsystem 4: Viterbi / WAVA / CCSDS-RS & MLSE (FM0 / Miller) ---
{
  // 4a. K=9 4-pass tail-biting WAVA (64 data bits) + K=7 CCSDS-RS concatenated (223 B, list=32)
  for (const cfg of [
    {
      label: "K=9 Tail-Biting WAVA 64b",
      params: { constraint: 9, dataBits: 64, g0: 0x1af, g1: 0x11d, invert: 0, termination: BobcatTermination.TAIL_BITING, puncture: 1n, period: 1, list: 1, profile: BobcatTrellisProfile.RAW },
      flips: [19],
    },
    {
      label: "K=7 Concatenated CCSDS-RS 2040b list=32",
      params: { constraint: 7, dataBits: 2040, g0: 0x4f, g1: 0x6d, invert: 2, termination: BobcatTermination.ZERO_TAIL, puncture: 1n, period: 1, list: 32, profile: BobcatTrellisProfile.CCSDS_RS, interleave: 1 },
      flips: [100, 500, 900, 1300],
    },
  ]) {
    const sPl = simd.createPlan(BobcatCodec.VITERBI_WAVA, cfg.params, 1);
    const cPl = scalar.createPlan(BobcatCodec.VITERBI_WAVA, cfg.params, 1);
    const dBytes = sPl.geometry.dataBytes;
    const wBytes = sPl.geometry.wireBytes;
    const wBits = sPl.geometry.wireBits;

    const sIn = simd.allocAligned(dBytes), cIn = scalar.allocAligned(dBytes);
    const sCod = simd.allocAligned(wBytes), cCod = scalar.allocAligned(wBytes);
    const sOut = simd.allocAligned(dBytes), cOut = scalar.allocAligned(dBytes);
    const sLlr = simd.allocAligned(wBits * 2), cLlr = scalar.allocAligned(wBits * 2);
    const sRef = makeRefBuf(simd, 64, 2000), cRef = makeRefBuf(scalar, 64, 2000);

    for (let i = 0; i < dBytes; i++) { sIn.u8[i] = (0x5a + i * 37) & 0xff; cIn.u8[i] = sIn.u8[i]; }
    sPl.encode(sIn, sCod, dBytes, wBytes);
    cPl.encode(cIn, cCod, dBytes, wBytes);
    assertTypedEqual(sCod.u8.subarray(0, wBytes), cCod.u8.subarray(0, wBytes), `${cfg.label} encode`);

    const baseMag = cfg.params.profile === BobcatTrellisProfile.CCSDS_RS ? 900 : 3200;
    for (let b = 0; b < wBits; b++) {
      let v = getBitMsb(sCod.u8, b) ? -baseMag : baseMag;
      if (cfg.params.profile !== BobcatTrellisProfile.CCSDS_RS && cfg.flips.includes(b)) v = -v;
      sLlr.i16[b] = v; cLlr.i16[b] = v;
    }
    if (cfg.params.profile === BobcatTrellisProfile.CCSDS_RS) {
      for (let burst = 0; burst < 12; burst++) {
        const base = 60 + burst * 290;
        sLlr.i16[base + 0] = (-sLlr.i16[base + 0] / 4) | 0;
        sLlr.i16[base + 1] = 0;
        sLlr.i16[base + 2] = (-sLlr.i16[base + 2] / 2) | 0;
        sLlr.i16[base + 3] = 0;
        sLlr.i16[base + 4] = (-sLlr.i16[base + 4] / 4) | 0;
      }
      cLlr.i16.set(sLlr.i16.subarray(0, wBits));
    }
    const pol = { faBits: 20, oddsBits: 8, looks: 1 };
    const srS = sPl.decodeSoft({ policy: pol, dataBuf: sLlr, count: wBits, width: 16, refBuf: sRef, refCount: 64 }, sOut, null, dBytes);
    const srC = cPl.decodeSoft({ policy: pol, dataBuf: cLlr, count: wBits, width: 16, refBuf: cRef, refCount: 64 }, cOut, null, dBytes);
    assert.deepEqual(srS, srC, `${cfg.label} report parity`);
    assertTypedEqual(sOut.u8.subarray(0, dBytes), sIn.u8.subarray(0, dBytes), `${cfg.label} recovery`);

    sIn.free(); cIn.free(); sCod.free(); cCod.free(); sOut.free(); cOut.free(); sLlr.free(); cLlr.free(); sRef.free(); cRef.free();
    sPl.dispose(); cPl.dispose();
  }

  // 4b. MLSE Miller (m=4) 128-bit line-code decode
  {
    const mp = { lineCode: BobcatLineCode.MILLER, dataBits: 128, m: 4, list: 1, lastLevel: 1, lastBit: 1 };
    const sPl = simd.createPlan(BobcatCodec.MLSE, mp, 1);
    const cPl = scalar.createPlan(BobcatCodec.MLSE, mp, 1);
    const sLlr = simd.allocAligned(256 * 2), cLlr = scalar.allocAligned(256 * 2);
    const sOut = simd.allocAligned(16), cOut = scalar.allocAligned(16);
    const sRef = makeRefBuf(simd, 32, 1800), cRef = makeRefBuf(scalar, 32, 1800);
    const exp = new Uint8Array(16);
    let l = mp.lastLevel, pb = mp.lastBit;
    for (let t = 0; t < 128; t++) {
      const b = (t * 7 + 3) & 1;
      setBitMsb(exp, t, b);
      const a = l ^ ((1 - pb) & (1 - b));
      const d = a ^ b;
      l = d; pb = b;
      sLlr.i16[2 * t] = a === 0 ? 3800 : -3800;
      sLlr.i16[2 * t + 1] = d === 0 ? 3800 : -3800;
    }
    sLlr.i16[31] = (-sLlr.i16[31] / 6) | 0;
    cLlr.i16.set(sLlr.i16);

    const pol = { faBits: 20, oddsBits: 8, looks: 1 };
    const srS = sPl.decodeSoft({ policy: pol, dataBuf: sLlr, count: 256, width: 16, refBuf: sRef, refCount: 32 }, sOut, null, 16);
    const srC = cPl.decodeSoft({ policy: pol, dataBuf: cLlr, count: 256, width: 16, refBuf: cRef, refCount: 32 }, cOut, null, 16);
    assert.deepEqual(srS, srC, "MLSE Miller 128b report parity");
    assertTypedEqual(sOut.u8.subarray(0, 16), exp, "MLSE Miller 128b payload");
    sLlr.free(); cLlr.free(); sOut.free(); cOut.free(); sRef.free(); cRef.free();
    sPl.dispose(); cPl.dispose();
  }
}

// --- Subsystem 5: OSD (eBCH(128,64) Order-2 & QR1H(208,72) Order-2) ---
{
  for (const [prof, n, k, nErrs] of [
    [BobcatOsdProfile.EBCH128, 128, 64, 8],
    [BobcatOsdProfile.QR1H, 208, 72, 12],
  ]) {
    const op = { profile: prof, order: 2, n, k };
    const sPl = simd.createPlan(BobcatCodec.OSD, op, 1);
    const cPl = scalar.createPlan(BobcatCodec.OSD, op, 1);
    const dBytes = k >>> 3, wBytes = n >>> 3;
    const sIn = simd.allocAligned(dBytes), cIn = scalar.allocAligned(dBytes);
    const sCw = simd.allocAligned(wBytes), cCw = scalar.allocAligned(wBytes);
    const sOut = simd.allocAligned(dBytes), cOut = scalar.allocAligned(dBytes);
    const sLlr = simd.allocAligned(n * 2), cLlr = scalar.allocAligned(n * 2);
    const sRef = makeRefBuf(simd, 64, 2400), cRef = makeRefBuf(scalar, 64, 2400);

    for (let i = 0; i < dBytes; i++) { sIn.u8[i] = (0x3c ^ (i * 29)) & 0xff; cIn.u8[i] = sIn.u8[i]; }
    sPl.encode(sIn, sCw, dBytes, wBytes);
    cPl.encode(cIn, cCw, dBytes, wBytes);
    assertTypedEqual(sCw.u8.subarray(0, wBytes), cCw.u8.subarray(0, wBytes), `OSD prof=${prof} encode`);

    for (let j = 0; j < n; j++) {
      const bit = getBitMsb(sCw.u8, j);
      const mag = 2600 + ((j * 73) % 400);
      sLlr.i16[j] = bit ? -mag : mag;
    }
    for (let e = 0; e < nErrs; e++) {
      const pos = (e * 19 + 5) % n;
      sLlr.i16[pos] = sLlr.i16[pos] > 0 ? -120 : 120;
    }
    cLlr.i16.set(sLlr.i16.subarray(0, n));

    const pol = { faBits: 20, oddsBits: 6, looks: 1 };
    const srS = sPl.decodeSoft({ policy: pol, dataBuf: sLlr, count: n, width: 16, refBuf: sRef, refCount: 64 }, sOut, null, dBytes);
    const srC = cPl.decodeSoft({ policy: pol, dataBuf: cLlr, count: n, width: 16, refBuf: cRef, refCount: 64 }, cOut, null, dBytes);
    assert.deepEqual(srS, srC, `OSD prof=${prof} report parity`);
    assertTypedEqual(sOut.u8.subarray(0, dBytes), sIn.u8.subarray(0, dBytes), `OSD prof=${prof} recovery`);

    sIn.free(); cIn.free(); sCw.free(); cCw.free(); sOut.free(); cOut.free(); sLlr.free(); cLlr.free(); sRef.free(); cRef.free();
    sPl.dispose(); cPl.dispose();
  }
}

// --- Subsystem 6: LDPC_HF (TC512 Layered BP + DATAC0 Order-2 BP+OSD Rescue) ---
{
  for (const [graph, order, flips, looks] of [
    [BobcatLdpcGraph.TC512, 0, 4, 2],
    [BobcatLdpcGraph.DATAC0, 2, 18, 2],
  ]) {
    const lp = { graph, iterations: 25, order, foldCrc: 0 };
    const sPl = simd.createPlan(BobcatCodec.LDPC_HF, lp, 1);
    const cPl = scalar.createPlan(BobcatCodec.LDPC_HF, lp, 1);
    const dBits = sPl.geometry.dataBits, dBytes = sPl.geometry.dataBytes;
    const wBits = sPl.geometry.wireBits, wBytes = sPl.geometry.wireBytes;

    const sIn = simd.allocAligned(dBytes), cIn = scalar.allocAligned(dBytes);
    const sCw = simd.allocAligned(wBytes), cCw = scalar.allocAligned(wBytes);
    const sOut = simd.allocAligned(dBytes), cOut = scalar.allocAligned(dBytes);
    const sLlr = simd.allocAligned(wBits * 2), cLlr = scalar.allocAligned(wBits * 2);
    const sRef = makeRefBuf(simd, 64, 2000), cRef = makeRefBuf(scalar, 64, 2000);

    for (let i = 0; i < dBytes; i++) sIn.u8[i] = (i * 37 + 13) & 0xff;
    if ((dBits & 7) !== 0) sIn.u8[dBytes - 1] &= (0xff << (8 - (dBits & 7))) & 0xff;
    cIn.u8.set(sIn.u8.subarray(0, dBytes));

    sPl.encode(sIn, sCw, dBytes, wBytes);
    cPl.encode(cIn, cCw, dBytes, wBytes);
    assertTypedEqual(sCw.u8.subarray(0, wBytes), cCw.u8.subarray(0, wBytes), `LDPC graph=${graph} encode`);

    for (let i = 0; i < wBits; i++) {
      const b = getBitMsb(sCw.u8, i);
      const mag = (order > 0 ? 1800 : 2400) + ((i * 29 + 7) % 97);
      sLlr.i16[i] = b ? -mag : mag;
    }
    for (let f = 0; f < flips; f++) {
      const pos = (f * 11 + 3) % wBits;
      const b = getBitMsb(sCw.u8, pos);
      sLlr.i16[pos] = b ? 95 : -95;
    }
    cLlr.i16.set(sLlr.i16.subarray(0, wBits));

    const pol = { faBits: 20, oddsBits: 4, looks };
    const srS = sPl.decodeSoft({ policy: pol, dataBuf: sLlr, count: wBits, width: 16, refBuf: sRef, refCount: 64 }, sOut, null, dBytes);
    const srC = cPl.decodeSoft({ policy: pol, dataBuf: cLlr, count: wBits, width: 16, refBuf: cRef, refCount: 64 }, cOut, null, dBytes);
    assert.deepEqual(srS, srC, `LDPC graph=${graph} order=${order} report parity`);
    assertTypedEqual(sOut.u8.subarray(0, dBytes), sIn.u8.subarray(0, dBytes), `LDPC graph=${graph} recovery`);

    sIn.free(); cIn.free(); sCw.free(); cCw.free(); sOut.free(); cOut.free(); sLlr.free(); cLlr.free(); sRef.free(); cRef.free();
    sPl.dispose(); cPl.dispose();
  }
}

// --- Subsystem 7: VARA_HF (QRN Tone Scaling + K=9 WAVA Control + Multi-Round QC-LDPC IR HARQ) ---
{
  // 7a. QRN 16x32 tones, 9 pilots
  const qrnP = { symbols: 16, tones: 32, pilots: 9, floorQ24: 65536, nominalQ24: 16777216 };
  const sRes = simd.allocAligned(16 * 9 * 2), cRes = scalar.allocAligned(16 * 9 * 2);
  const sMat = simd.allocAligned(16 * 32 * 2), cMat = scalar.allocAligned(16 * 32 * 2);
  const sVar = simd.allocAligned(16 * 4), cVar = scalar.allocAligned(16 * 4);
  const sQl = simd.allocAligned(16 * 32 * 2), cQl = scalar.allocAligned(16 * 32 * 2);
  for (let i = 0; i < 144; i++) { const v = ((i * 173) % 900) - 450; sRes.i16[i] = v; cRes.i16[i] = v; }
  for (let i = 0; i < 512; i++) { const v = (i & 1) ? -3800 : 3800; sMat.i16[i] = v; cMat.i16[i] = v; }
  simd.varaHfQrn(qrnP, sRes, sMat, sVar, sQl);
  scalar.varaHfQrn(qrnP, cRes, cMat, cVar, cQl);
  assertTypedEqual(sVar.u32.subarray(0, 16), cVar.u32.subarray(0, 16), "VARA_HF QRN variance parity");
  assertTypedEqual(sQl.i16.subarray(0, 512), cQl.i16.subarray(0, 512), "VARA_HF QRN LLR parity");
  sRes.free(); cRes.free(); sMat.free(); cMat.free(); sVar.free(); cVar.free(); sQl.free(); cQl.free();

  // 7b. K=9 WAVA Control Frame + Multi-Round k=256 RATE_1_2 IR HARQ Session
  const vp = { k: 256, rate: BobcatVaraRate.RATE_1_2, control: BobcatVaraControl.WAVA, session: 0x2222, sequence: 0x3333 };
  const rnd0 = { kind: BobcatHfRoundKind.DATA, rv: 0, repeat: 0, session: vp.session, sequence: vp.sequence, k: 256, rate: BobcatVaraRate.RATE_1_2 };
  const rnd1 = { ...rnd0, rv: 1 };

  const sCws = simd.allocAligned(2097152), cCws = scalar.allocAligned(2097152);
  const sCcod = simd.allocAligned(16), cCcod = scalar.allocAligned(16);
  const sCllr = simd.allocAligned(128 * 2), cCllr = scalar.allocAligned(128 * 2);
  const sRef = makeRefBuf(simd, 128, 3800), cRef = makeRefBuf(scalar, 128, 3800);

  simd.varaHfControlEncode(vp, rnd0, sCws, sCcod, 16);
  scalar.varaHfControlEncode(vp, rnd0, cCws, cCcod, 16);
  assertTypedEqual(sCcod.u8.subarray(0, 16), cCcod.u8.subarray(0, 16), "VARA_HF WAVA control encode");

  for (let i = 0; i < 128; i++) {
    let v = getBitMsb(sCcod.u8, i) ? -2200 : 2200;
    if (i === 13 || i === 71) v = (-v / 2) | 0;
    sCllr.i16[i] = v; cCllr.i16[i] = v;
  }
  const cdS = simd.varaHfControlDecode(vp, { policy: { faBits: 24, oddsBits: 20, looks: 1 }, dataBuf: sCllr, count: 128, width: 16, refBuf: sRef, refCount: 128 }, sCws);
  const cdC = scalar.varaHfControlDecode(vp, { policy: { faBits: 24, oddsBits: 20, looks: 1 }, dataBuf: cCllr, count: 128, width: 16, refBuf: cRef, refCount: 128 }, cCws);
  assert.deepEqual(cdS, cdC, "VARA_HF WAVA control decode parity");
  assert.deepEqual(cdS.round, rnd0);

  // 2-RV IR HARQ session
  const harqPol = { faBits: 24, oddsBits: 20, looks: 16 };
  const sSess = simd.createVaraSession(vp, harqPol);
  const cSess = scalar.createVaraSession(vp, harqPol);
  const sPay = simd.allocAligned(22), cPay = scalar.allocAligned(22);
  const sTx0 = simd.allocAligned(64), cTx0 = scalar.allocAligned(64);
  const sTx1 = simd.allocAligned(40), cTx1 = scalar.allocAligned(40);
  const sL0 = simd.allocAligned(512 * 2), cL0 = scalar.allocAligned(512 * 2);
  const sL1 = simd.allocAligned(320 * 2), cL1 = scalar.allocAligned(320 * 2);
  const sDec = simd.allocAligned(22), cDec = scalar.allocAligned(22);
  const sAck = simd.allocAligned(16), cAck = scalar.allocAligned(16);

  for (let i = 0; i < 22; i++) { sPay.u8[i] = (i * 19 + 5) & 0xff; cPay.u8[i] = sPay.u8[i]; }
  sSess.encode(rnd0, sPay, sTx0, 22, 64);
  cSess.encode(rnd0, cPay, cTx0, 22, 64);
  sSess.encode(rnd1, sPay, sTx1, 22, 40);
  cSess.encode(rnd1, cPay, cTx1, 22, 40);
  assertTypedEqual(sTx0.u8.subarray(0, 64), cTx0.u8.subarray(0, 64), "VARA_HF RV0 encode");
  assertTypedEqual(sTx1.u8.subarray(0, 40), cTx1.u8.subarray(0, 40), "VARA_HF RV1 encode");

  for (let i = 0; i < 512; i++) {
    let v = getBitMsb(sTx0.u8, i) ? -3800 : 3800;
    if (i % 127 === 0) v = (-v / 4) | 0;
    sL0.i16[i] = v; cL0.i16[i] = v;
  }
  for (let i = 0; i < 320; i++) {
    const v = getBitMsb(sTx1.u8, i) ? -3800 : 3800;
    sL1.i16[i] = v; cL1.i16[i] = v;
  }
  sSess.combine(rnd0, { policy: harqPol, dataBuf: sL0, count: 512, width: 16, refBuf: sRef, refCount: 128 });
  cSess.combine(rnd0, { policy: harqPol, dataBuf: cL0, count: 512, width: 16, refBuf: cRef, refCount: 128 });
  sSess.combine(rnd1, { policy: harqPol, dataBuf: sL1, count: 320, width: 16, refBuf: sRef, refCount: 128 });
  cSess.combine(rnd1, { policy: harqPol, dataBuf: cL1, count: 320, width: 16, refBuf: cRef, refCount: 128 });

  const vrHarqS = sSess.decode(sDec, 22);
  const vrHarqC = cSess.decode(cDec, 22);
  assert.deepEqual(vrHarqS, vrHarqC, "VARA_HF 2-RV HARQ decode report parity");
  assertTypedEqual(sDec.u8.subarray(0, 22), sPay.u8.subarray(0, 22), "VARA_HF 2-RV HARQ recovery");

  sSess.ack(sDec, sAck, 22, 16);
  cSess.ack(cDec, cAck, 22, 16);
  assertTypedEqual(sAck.u8.subarray(0, 16), cAck.u8.subarray(0, 16), "VARA_HF ACK frame parity");

  sPay.free(); cPay.free(); sTx0.free(); cTx0.free(); sTx1.free(); cTx1.free();
  sL0.free(); cL0.free(); sL1.free(); cL1.free(); sDec.free(); cDec.free(); sAck.free(); cAck.free();
  sCws.free(); cCws.free(); sCcod.free(); cCcod.free(); sCllr.free(); cCllr.free(); sRef.free(); cRef.free();
  sSess.dispose(); cSess.dispose();
}

// --- Subsystem 8: Wireless (ADS-B Mode-S, BLE Coded PHY S=8 List=32, RFID EPC Gen2 Miller) ---
{
  // 8a. ADS-B Mode-S DF17 112-bit 2-error repair
  const adsbP = { flags: BOBCAT_EXPERIMENTAL_ADSB, knownAddress: 0xabcdef, trackConfirmed: 1, burstStart: BOBCAT_NO_INDEX, burstBits: 0 };
  const sAdPl = simd.createPlan(BobcatCodec.ADSB, adsbP, 1);
  const cAdPl = scalar.createPlan(BobcatCodec.ADSB, adsbP, 1);
  const sPay11 = simd.allocAligned(11), cPay11 = scalar.allocAligned(11);
  const sFrm14 = simd.allocAligned(14), cFrm14 = scalar.allocAligned(14);
  const sOut14 = simd.allocAligned(14), cOut14 = scalar.allocAligned(14);
  const sAdLlr = simd.allocAligned(112 * 2), cAdLlr = scalar.allocAligned(112 * 2);
  const sSums = simd.allocAligned(112 * 2), cSums = scalar.allocAligned(112 * 2);
  const sRef = makeRefBuf(simd, 32, 3200), cRef = makeRefBuf(scalar, 32, 3200);

  const raw11 = [0x8d, 0xab, 0xcd, 0xef, 0x58, 0xc3, 0x82, 0xd6, 0x90, 0xc8, 0xac];
  sPay11.u8.set(raw11); cPay11.u8.set(raw11);
  sAdPl.encode(sPay11, sFrm14, 11, 14);
  cAdPl.encode(cPay11, cFrm14, 11, 14);
  assertTypedEqual(sFrm14.u8.subarray(0, 14), cFrm14.u8.subarray(0, 14), "ADS-B encode");

  for (let i = 0; i < 112; i++) {
    let v = getBitMsb(sFrm14.u8, i) ? -3000 : 3000;
    if (i === 41 || i === 77) v = (-v / 16) | 0;
    sAdLlr.i16[i] = v; cAdLlr.i16[i] = v;
    sSums.i16[i] = 4096; cSums.i16[i] = 4096;
  }
  const adPol = { faBits: 24, oddsBits: 10, looks: 1 };
  const adS = sAdPl.decodeSoft({ policy: adPol, dataBuf: sAdLlr, count: 112, width: 16, refBuf: sRef, refCount: 16 }, sOut14, sSums, 14);
  const adC = cAdPl.decodeSoft({ policy: adPol, dataBuf: cAdLlr, count: 112, width: 16, refBuf: cRef, refCount: 16 }, cOut14, cSums, 14);
  assert.deepEqual(adS, adC, "ADS-B soft decode report parity");
  assert.equal(adS[0].corrected, 2);
  assertTypedEqual(sOut14.u8.subarray(0, 14), sFrm14.u8.subarray(0, 14), "ADS-B frame recovery");
  sPay11.free(); cPay11.free(); sFrm14.free(); cFrm14.free(); sOut14.free(); cOut14.free();
  sAdLlr.free(); cAdLlr.free(); sSums.free(); cSums.free();
  sAdPl.dispose(); cAdPl.dispose();

  // 8b. BLE Coded PHY S=8 (128-bit PDU, 1536 chips, list=32 staged expansion)
  const bleP = { spreading: 8, pduBits: 128, accessAddress: 0x8e89bed6, crcInit: 0x555555, channel: 38, list: 32 };
  const sBlePl = simd.createPlan(BobcatCodec.BLE, bleP, 1);
  const cBlePl = scalar.createPlan(BobcatCodec.BLE, bleP, 1);
  const nChips = sBlePl.geometry.wireBits; // 1536
  const chipBytes = sBlePl.geometry.wireBytes; // 192
  const sPdu = simd.allocAligned(16), cPdu = scalar.allocAligned(16);
  const sChips = simd.allocAligned(chipBytes), cChips = scalar.allocAligned(chipBytes);
  const sBleOut = simd.allocAligned(16), cBleOut = scalar.allocAligned(16);
  const sBleLlr = simd.allocAligned(nChips * 2), cBleLlr = scalar.allocAligned(nChips * 2);

  const pdu16 = [0x42, 14, 0xa6, 0xa5, 0xa4, 0xa3, 0xa2, 0xc1, 1, 2, 3, 4, 5, 6, 7, 8];
  sPdu.u8.set(pdu16); cPdu.u8.set(pdu16);
  sBlePl.encode(sPdu, sChips, 16, chipBytes);
  cBlePl.encode(cPdu, cChips, 16, chipBytes);
  assertTypedEqual(sChips.u8.subarray(0, chipBytes), cChips.u8.subarray(0, chipBytes), "BLE S=8 encode");

  for (let i = 0; i < nChips; i++) sBleLlr.i16[i] = getBitMsb(sChips.u8, i) ? -2600 : 2600;
  const kImp = [[1, 1], [1, 0], [1, 1], [1, 1]];
  const detOffsets = [10, 28, 46, 64, 82];
  for (const off of detOffsets) {
    let hit = 0;
    for (let dt = 0; dt < 4; dt++) {
      for (let j = 0; j < 2; j++) {
        if (!kImp[dt][j]) continue;
        const base = 296 + (off + dt) * 8 + j * 4;
        for (let c = 0; c < 4; c++) {
          sBleLlr.i16[base + c] = hit < 4 ? (-sBleLlr.i16[base + c] / 32) | 0 : 0;
        }
        hit++;
      }
    }
  }
  cBleLlr.i16.set(sBleLlr.i16.subarray(0, nChips));

  const stdPol = { faBits: 20, oddsBits: 10, looks: 1 };
  const blS = sBlePl.decodeSoft({ policy: stdPol, dataBuf: sBleLlr, count: nChips, width: 16, refBuf: sRef, refCount: 32 }, sBleOut, null, 16);
  const blC = cBlePl.decodeSoft({ policy: stdPol, dataBuf: cBleLlr, count: nChips, width: 16, refBuf: cRef, refCount: 32 }, cBleOut, null, 16);
  assert.deepEqual(blS, blC, "BLE S=8 list=32 report parity");
  assert.ok(blS[0].trials > 16, `Expected full BLE list=32 expansion, got trials=${blS[0].trials}`);
  assertTypedEqual(sBleOut.u8.subarray(0, 16), sPdu.u8.subarray(0, 16), "BLE S=8 list=32 recovery");
  sPdu.free(); cPdu.free(); sChips.free(); cChips.free(); sBleOut.free(); cBleOut.free(); sBleLlr.free(); cBleLlr.free();
  sBlePl.dispose(); cBlePl.dispose();

  // 8c. RFID EPC Gen2 128-bit Miller (m=4, list=16)
  const rfP = { profile: BobcatRfidProfile.EPC, line: { lineCode: BobcatLineCode.MILLER, dataBits: 128, m: 4, list: 16, lastLevel: 0, lastBit: 0 } };
  const sRfPl = simd.createPlan(BobcatCodec.RFID, rfP, 1);
  const cRfPl = scalar.createPlan(BobcatCodec.RFID, rfP, 1);
  const sEpcIn = simd.allocAligned(14), cEpcIn = scalar.allocAligned(14);
  const sHalf = simd.allocAligned(32), cHalf = scalar.allocAligned(32);
  const sRfOut = simd.allocAligned(14), cRfOut = scalar.allocAligned(14);
  const sRfLlr = simd.allocAligned(256 * 2), cRfLlr = scalar.allocAligned(256 * 2);

  const epc14 = [0x30, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b];
  sEpcIn.u8.set(epc14); cEpcIn.u8.set(epc14);
  sRfPl.encode(sEpcIn, sHalf, 14, 32);
  cRfPl.encode(cEpcIn, cHalf, 14, 32);
  assertTypedEqual(sHalf.u8.subarray(0, 32), cHalf.u8.subarray(0, 32), "RFID EPC Miller encode");

  for (let i = 0; i < 256; i++) {
    let v = getBitMsb(sHalf.u8, i) ? -3200 : 3200;
    if (i === 34 || i === 35) v = (-v / 16) | 0;
    sRfLlr.i16[i] = v; cRfLlr.i16[i] = v;
  }
  const rfS = sRfPl.decodeSoft({ policy: stdPol, dataBuf: sRfLlr, count: 256, width: 16, refBuf: sRef, refCount: 16 }, sRfOut, null, 14);
  const rfC = cRfPl.decodeSoft({ policy: stdPol, dataBuf: cRfLlr, count: 256, width: 16, refBuf: cRef, refCount: 16 }, cRfOut, null, 14);
  assert.deepEqual(rfS, rfC, "RFID EPC Miller report parity");
  assertTypedEqual(sRfOut.u8.subarray(0, 14), sEpcIn.u8.subarray(0, 14), "RFID EPC Miller recovery");

  sEpcIn.free(); cEpcIn.free(); sHalf.free(); cHalf.free(); sRfOut.free(); cRfOut.free(); sRfLlr.free(); cRfLlr.free();
  sRef.free(); cRef.free();
  sRfPl.dispose(); cRfPl.dispose();
}

console.log("[Bobcat WASM] 100% bit-exact parity verified across all 8 subsystems (Verify, RS1B, Golay/Short, Viterbi/MLSE, OSD, LDPC_HF, VARA_HF, Wireless).");

// ============================================================================
// 3. Measured Node V8 SIMD128 vs Scalar Latency & Speedup Benchmark Suite
// ============================================================================

function medianUs(warmup, rounds, itersPerRound, fn) {
  const wEnd = performance.now() + 30.0;
  for (let w = 0; w < warmup || performance.now() < wEnd; w++) fn();
  const samples = new Array(rounds);
  for (let r = 0; r < rounds; r++) {
    const t0 = performance.now();
    for (let i = 0; i < itersPerRound; i++) fn();
    const t1 = performance.now();
    samples[r] = ((t1 - t0) * 1000.0) / itersPerRound;
  }
  samples.sort((a, b) => a - b);
  return samples[rounds >>> 1];
}

const benchRows = [];

function runPairedBench(name, unitBytes, warmup, rounds, iters, buildFn) {
  const sCtx = buildFn(simd);
  const cCtx = buildFn(scalar);
  // Paired interleaved rounds to eliminate turbo drift
  const simdUs = medianUs(warmup, rounds, iters, sCtx.run);
  const scalarUs = medianUs(warmup, rounds, iters, cCtx.run);
  sCtx.cleanup();
  cCtx.cleanup();
  const speedup = scalarUs / simdUs;
  const simdMbs = unitBytes > 0 ? (unitBytes / (simdUs * 1.048576)) : null;
  const scalarMbs = unitBytes > 0 ? (unitBytes / (scalarUs * 1.048576)) : null;
  benchRows.push({ name, simdUs, scalarUs, speedup, simdMbs, scalarMbs });
}

// B1a. Verify: Quantize Q12 -> i8 (32,768 samples = 64 KiB, dyadic sigma2_q20)
runPairedBench("Verify Quantize Q12->i8 (32K samples)", 65536, 40, 9, 300, (mod) => {
  const sBuf = mod.allocAligned(65536);
  const lBuf = mod.allocAligned(32768);
  for (let i = 0; i < 32768; i++) sBuf.i16[i] = ((i * 73) & 0xffff) - 32768;
  const pPtr = mod._paramsPtr;
  mod._dv().setUint32(pPtr, 524288, true);
  const roS = mod._spanSlot(0, sBuf.ptr, 65536);
  const rwL = mod._spanSlot(1, lBuf.ptr, 32768);
  const ctx = mod._ctxDefaultPtr;
  const fn = mod.exports.bobcat_quantize;
  return {
    run: () => { fn(ctx, pPtr, roS, 8, rwL); },
    cleanup: () => { sBuf.free(); lBuf.free(); },
  };
});

// B1b. Verify: LLR Stacker Accumulate + Finalize (16,384 samples)
runPairedBench("Verify LLR Stack+Finalize (16K samples)", 16384, 40, 9, 300, (mod) => {
  const n = 16384;
  const acc = mod.allocAligned(n * 2);
  const frm = mod.allocAligned(n);
  const msk = mod.allocAligned(n);
  const out = mod.allocAligned(n);
  for (let i = 0; i < n; i++) {
    frm.i8[i] = ((i * 37 + 11) % 255) - 127;
    msk.u8[i] = (i & 15) === 7 ? 1 : 0;
  }
  const ctx = mod._ctxDefaultPtr;
  const fnAcc = mod.exports.bobcat_llr_accumulate;
  const fnFin = mod.exports.bobcat_llr_finalize_i8;
  return {
    run: () => {
      fnAcc(ctx, acc.ptr, frm.ptr, msk.ptr, n, 256);
      fnFin(ctx, acc.ptr, out.ptr, n);
    },
    cleanup: () => { acc.free(); frm.free(); msk.free(); out.free(); },
  };
});

// B2. RS1B: CCSDS RS(255,223) Batch=64 Encode (16,320 B wire)
runPairedBench("RS1B CCSDS (255,223) B=64 Encode", 64 * 255, 40, 9, 200, (mod) => {
  const pl = mod.createPlan(BobcatCodec.RS1B, { n: 255, k: 223, polynomial: 0x187, fcr: 112, prim: 11, basis: BobcatRsBasis.CCSDS_DUAL }, 64);
  const m = mod.allocAligned(64 * 223), c = mod.allocAligned(64 * 255);
  for (let i = 0; i < 64 * 223; i++) m.u8[i] = (i * 29 + 7) & 0xff;
  const roM = mod._spanSlot(0, m.ptr, 64 * 223);
  const rwW = mod._spanSlot(1, pl.workspace.ptr, pl.workspace.byteLength);
  const rwC = mod._spanSlot(2, c.ptr, 64 * 255);
  const fn = mod.exports.bobcat_plan_encode;
  return {
    run: () => { fn(pl.ptr, roM, rwW, rwC); },
    cleanup: () => { m.free(); c.free(); pl.dispose(); },
  };
});

// B3. RS1B: CCSDS RS(255,223) Batch=64 12-Error Hard Decode
runPairedBench("RS1B CCSDS (255,223) B=64 12-Err Decode", 64 * 255, 30, 9, 80, (mod) => {
  const pl = mod.createPlan(BobcatCodec.RS1B, { n: 255, k: 223, polynomial: 0x187, fcr: 112, prim: 11, basis: BobcatRsBasis.CCSDS_DUAL }, 64);
  const m = mod.allocAligned(64 * 223), rx = mod.allocAligned(64 * 255), out = mod.allocAligned(64 * 255);
  for (let i = 0; i < 64 * 223; i++) m.u8[i] = (i * 29 + 7) & 0xff;
  pl.encode(m, rx);
  for (let w = 0; w < 64; w++) for (let e = 0; e < 12; e++) rx.u8[w * 255 + ((e * 19 + w) % 255)] ^= 0x5a + e;
  const roR = mod._spanSlot(0, rx.ptr, 64 * 255);
  const roE = mod._spanSlot(1, 0, 0);
  const rwW = mod._spanSlot(2, pl.workspace.ptr, pl.workspace.byteLength);
  const rwO = mod._spanSlot(3, out.ptr, 64 * 255);
  const fn = mod.exports.bobcat_plan_decode;
  return {
    run: () => { fn(pl.ptr, roR, roE, rwW, rwO, pl._repBuf.ptr, 64); },
    cleanup: () => { m.free(); rx.free(); out.free(); pl.dispose(); },
  };
});

// B4. Golay: Extended Golay (24,12) 512-Look Polarity-Invariant Batch Scan
runPairedBench("Golay (24,12) 512-Look Turyn Batch Scan", 0, 20, 9, 60, (mod) => {
  const looks = 512;
  const gp = { profile: BobcatShortProfile.M17, algorithm: BobcatShortAlg.ML, flags: BobcatShortFlag.POLARITY_INVARIANT | BobcatShortFlag.ANTIPODAL_HALF_SPACE, cosetMask: 0x00208104n };
  const pl = mod.createPlan(BobcatCodec.GOLAY_SHORT, gp, 1);
  const din = mod.allocAligned(2), cw = mod.allocAligned(3), out = mod.allocAligned(2);
  din.u8[0] = 0x25; din.u8[1] = 0x70;
  pl.encode(din, cw, 2, 3);
  const llrs = mod.allocAligned(looks * 24 * 2);
  const ref = makeRefBuf(mod, 48, 2800);
  const ws = mod.allocAligned(524288);
  let st = 0x2468ace1;
  for (let i = 0; i < looks * 24; i++) {
    st ^= st << 13; st ^= st >>> 17; st ^= st << 5;
    llrs.i16[i] = ((st & 0xff) - 128) * 3;
  }
  for (let b = 0; b < 24; b++) llrs.i16[255 * 24 + b] = getBitMsb(cw.u8, b) ? 6400 : -6400;
  const pBuf = mod.allocAligned(64);
  mod._writeCodecParams(BobcatCodec.GOLAY_SHORT, gp, pBuf.ptr);
  const rxPtr = mod._writeRx({ policy: { faBits: 20, oddsBits: 1, looks: 1 }, dataBuf: llrs, count: looks * 24, width: 16, refBuf: ref, refCount: 48 });
  const rwW = mod._spanSlot(0, ws.ptr, ws.byteLength);
  const rwO = mod._spanSlot(1, out.ptr, 2);
  const fn = mod.exports.bobcat_short_decode_batch;
  const ctx = mod._ctxDefaultPtr;
  const rep = mod._batchRepPtr;
  return {
    run: () => { fn(ctx, pBuf.ptr, rxPtr, looks, rwW, rwO, rep, 0, 0); },
    cleanup: () => { din.free(); cw.free(); out.free(); llrs.free(); ref.free(); ws.free(); pBuf.free(); pl.dispose(); },
  };
});

// B5a. Viterbi: K=9 4-Pass Tail-Biting WAVA (256-state circular ACS)
runPairedBench("Viterbi K=9 4-Pass WAVA (256-state)", 0, 40, 9, 300, (mod) => {
  const vp = { constraint: 9, dataBits: 64, g0: 0x1af, g1: 0x11d, invert: 0, termination: BobcatTermination.TAIL_BITING, puncture: 1n, period: 1, list: 1, profile: BobcatTrellisProfile.RAW };
  const pl = mod.createPlan(BobcatCodec.VITERBI_WAVA, vp, 1);
  const din = mod.allocAligned(8), cod = mod.allocAligned(16), out = mod.allocAligned(8);
  const llrs = mod.allocAligned(128 * 2), ref = makeRefBuf(mod, 32, 2000);
  for (let i = 0; i < 8; i++) din.u8[i] = (0x5a + 37 * i) & 0xff;
  pl.encode(din, cod, 8, 16);
  for (let i = 0; i < 128; i++) llrs.i16[i] = getBitMsb(cod.u8, i) ? -3200 : 3200;
  llrs.i16[19] = -llrs.i16[19];
  const rxPtr = mod._writeRx({ policy: { faBits: 20, oddsBits: 8, looks: 1 }, dataBuf: llrs, count: 128, width: 16, refBuf: ref, refCount: 32 });
  const roA = mod._spanSlot(0, 0, 0);
  const rwW = mod._spanSlot(1, pl.workspace.ptr, pl.workspace.byteLength);
  const rwO = mod._spanSlot(2, out.ptr, 8);
  const fn = mod.exports.bobcat_plan_decode_soft;
  return {
    run: () => { fn(pl.ptr, rxPtr, roA, rwW, rwO, pl._repBuf.ptr, 1); },
    cleanup: () => { din.free(); cod.free(); out.free(); llrs.free(); ref.free(); pl.dispose(); },
  };
});

// B5b. Viterbi: K=7 1024-bit Soft Viterbi Decode
runPairedBench("Viterbi K=7 1024b Soft Decode", 0, 20, 9, 60, (mod) => {
  const vp = { constraint: 7, dataBits: 1024, g0: 0x4f, g1: 0x6d, invert: 2, termination: BobcatTermination.ZERO_TAIL, puncture: 1n, period: 1, list: 1, profile: BobcatTrellisProfile.RAW };
  const pl = mod.createPlan(BobcatCodec.VITERBI_WAVA, vp, 1);
  const din = mod.allocAligned(128), cod = mod.allocAligned(258), out = mod.allocAligned(128);
  const llrs = mod.allocAligned(2060 * 2), ref = makeRefBuf(mod, 32, 1600);
  for (let i = 0; i < 128; i++) din.u8[i] = (0x93 + 29 * i) & 0xff;
  pl.encode(din, cod, 128, 258);
  for (let i = 0; i < 2060; i++) llrs.i16[i] = getBitMsb(cod.u8, i) ? -3200 : 3200;
  llrs.i16[333] = -llrs.i16[333];
  const rxPtr = mod._writeRx({ policy: { faBits: 20, oddsBits: 8, looks: 1 }, dataBuf: llrs, count: 2060, width: 16, refBuf: ref, refCount: 32 });
  const roA = mod._spanSlot(0, 0, 0);
  const rwW = mod._spanSlot(1, pl.workspace.ptr, pl.workspace.byteLength);
  const rwO = mod._spanSlot(2, out.ptr, 128);
  const fn = mod.exports.bobcat_plan_decode_soft;
  return {
    run: () => { fn(pl.ptr, rxPtr, roA, rwW, rwO, pl._repBuf.ptr, 1); },
    cleanup: () => { din.free(); cod.free(); out.free(); llrs.free(); ref.free(); pl.dispose(); },
  };
});

// B6. OSD: eBCH(128,64) Order-2 Soft Decode
runPairedBench("OSD eBCH(128,64) Order-2 Soft Decode", 0, 25, 9, 80, (mod) => {
  const op = { profile: BobcatOsdProfile.EBCH128, order: 2, n: 128, k: 64 };
  const pl = mod.createPlan(BobcatCodec.OSD, op, 1);
  const din = mod.allocAligned(8), cw = mod.allocAligned(16), out = mod.allocAligned(8);
  const llrs = mod.allocAligned(128 * 2), ref = makeRefBuf(mod, 64, 2400);
  for (let i = 0; i < 8; i++) din.u8[i] = (0x3c ^ (i * 29)) & 0xff;
  pl.encode(din, cw, 8, 16);
  for (let j = 0; j < 128; j++) {
    const mag = 2600 + ((j * 73) % 400);
    llrs.i16[j] = getBitMsb(cw.u8, j) ? -mag : mag;
  }
  for (let e = 0; e < 8; e++) {
    const pos = (e * 19 + 5) % 128;
    llrs.i16[pos] = llrs.i16[pos] > 0 ? -120 : 120;
  }
  const rxPtr = mod._writeRx({ policy: { faBits: 20, oddsBits: 6, looks: 1 }, dataBuf: llrs, count: 128, width: 16, refBuf: ref, refCount: 64 });
  const roA = mod._spanSlot(0, 0, 0);
  const rwW = mod._spanSlot(1, pl.workspace.ptr, pl.workspace.byteLength);
  const rwO = mod._spanSlot(2, out.ptr, 8);
  const fn = mod.exports.bobcat_plan_decode_soft;
  return {
    run: () => { fn(pl.ptr, rxPtr, roA, rwW, rwO, pl._repBuf.ptr, 1); },
    cleanup: () => { din.free(); cw.free(); out.free(); llrs.free(); ref.free(); pl.dispose(); },
  };
});

// B7. LDPC_HF: FreeDV DATAC0 (256,128), 112 payload bits BP + Order-2 OSD Rescue
runPairedBench("LDPC_HF DATAC0 (256,128) 112b BP+OSD-2", 0, 15, 9, 30, (mod) => {
  const lp = { graph: BobcatLdpcGraph.DATAC0, iterations: 25, order: 2, foldCrc: 0 };
  const pl = mod.createPlan(BobcatCodec.LDPC_HF, lp, 1);
  const dBytes = pl.geometry.dataBytes, wBytes = pl.geometry.wireBytes, wBits = pl.geometry.wireBits, dBits = pl.geometry.dataBits;
  const din = mod.allocAligned(dBytes), cw = mod.allocAligned(wBytes), out = mod.allocAligned(dBytes);
  const llrs = mod.allocAligned(wBits * 2), ref = makeRefBuf(mod, 64, 2000);
  for (let i = 0; i < dBytes; i++) din.u8[i] = (i * 37 + 13) & 0xff;
  if ((dBits & 7) !== 0) din.u8[dBytes - 1] &= (0xff << (8 - (dBits & 7))) & 0xff;
  pl.encode(din, cw, dBytes, wBytes);
  for (let i = 0; i < wBits; i++) {
    const mag = 1800 + ((i * 29 + 7) % 97);
    llrs.i16[i] = getBitMsb(cw.u8, i) ? -mag : mag;
  }
  for (let f = 0; f < 18; f++) {
    const pos = (f * 11 + 3) % wBits;
    llrs.i16[pos] = getBitMsb(cw.u8, pos) ? 95 : -95;
  }
  const rxPtr = mod._writeRx({ policy: { faBits: 20, oddsBits: 4, looks: 2 }, dataBuf: llrs, count: wBits, width: 16, refBuf: ref, refCount: 64 });
  const roA = mod._spanSlot(0, 0, 0);
  const rwW = mod._spanSlot(1, pl.workspace.ptr, pl.workspace.byteLength);
  const rwO = mod._spanSlot(2, out.ptr, dBytes);
  const fn = mod.exports.bobcat_plan_decode_soft;
  return {
    run: () => { fn(pl.ptr, rxPtr, roA, rwW, rwO, pl._repBuf.ptr, 1); },
    cleanup: () => { din.free(); cw.free(); out.free(); llrs.free(); ref.free(); pl.dispose(); },
  };
});

// B8a. VARA_HF: QRN 16x32 Tone Variance + LLR Scaling
runPairedBench("VARA_HF QRN 16x32 Tone LLR Scaling", 1024, 50, 9, 600, (mod) => {
  const res = mod.allocAligned(16 * 9 * 2);
  const mat = mod.allocAligned(16 * 32 * 2);
  const vr = mod.allocAligned(16 * 4);
  const ql = mod.allocAligned(16 * 32 * 2);
  for (let i = 0; i < 144; i++) res.i16[i] = ((i * 173) % 900) - 450;
  for (let i = 0; i < 512; i++) mat.i16[i] = (i & 1) ? -3800 : 3800;
  const pBuf = mod.allocAligned(32);
  const dv = mod._dv();
  dv.setUint32(pBuf.ptr + 0, 16, true);
  dv.setUint32(pBuf.ptr + 4, 32, true);
  dv.setUint32(pBuf.ptr + 8, 9, true);
  dv.setUint32(pBuf.ptr + 12, 65536, true);
  dv.setUint32(pBuf.ptr + 16, 16777216, true);
  const roR = mod._spanSlot(0, res.ptr, 16 * 9 * 2);
  const roM = mod._spanSlot(1, mat.ptr, 16 * 32 * 2);
  const rwV = mod._spanSlot(2, vr.ptr, 16 * 4);
  const rwL = mod._spanSlot(3, ql.ptr, 16 * 32 * 2);
  const fn = mod.exports.bobcat_vara_hf_qrn;
  const ctx = mod._ctxDefaultPtr;
  return {
    run: () => { fn(ctx, pBuf.ptr, roR, roM, rwV, rwL); },
    cleanup: () => { res.free(); mat.free(); vr.free(); ql.free(); pBuf.free(); },
  };
});

// B8b. VARA_HF: k=256 Rate-1/2 2-RV QC-LDPC IR HARQ Decode
runPairedBench("VARA_HF k=256 2-RV QC-LDPC Decode", 0, 15, 9, 40, (mod) => {
  const vp = { k: 256, rate: BobcatVaraRate.RATE_1_2, control: BobcatVaraControl.WAVA, session: 0x2222, sequence: 0x3333 };
  const rnd0 = { kind: BobcatHfRoundKind.DATA, rv: 0, repeat: 0, session: vp.session, sequence: vp.sequence, k: 256, rate: BobcatVaraRate.RATE_1_2 };
  const rnd1 = { ...rnd0, rv: 1 };
  const harqPol = { faBits: 24, oddsBits: 20, looks: 16 };
  const sess = mod.createVaraSession(vp, harqPol);
  const pay = mod.allocAligned(22), tx0 = mod.allocAligned(64), tx1 = mod.allocAligned(40), dec = mod.allocAligned(22);
  const l0 = mod.allocAligned(512 * 2), l1 = mod.allocAligned(320 * 2), ref = makeRefBuf(mod, 128, 3800);
  for (let i = 0; i < 22; i++) pay.u8[i] = (i * 19 + 5) & 0xff;
  sess.encode(rnd0, pay, tx0, 22, 64);
  sess.encode(rnd1, pay, tx1, 22, 40);
  for (let i = 0; i < 512; i++) l0.i16[i] = (i % 127 === 0) ? (getBitMsb(tx0.u8, i) ? 950 : -950) : (getBitMsb(tx0.u8, i) ? -3800 : 3800);
  for (let i = 0; i < 320; i++) l1.i16[i] = getBitMsb(tx1.u8, i) ? -3800 : 3800;
  sess.combine(rnd0, { policy: harqPol, dataBuf: l0, count: 512, width: 16, refBuf: ref, refCount: 128 });
  sess.combine(rnd1, { policy: harqPol, dataBuf: l1, count: 320, width: 16, refBuf: ref, refCount: 128 });
  const rwW = mod._spanSlot(0, sess.workspace.ptr, sess.workspace.byteLength);
  const rwO = mod._spanSlot(1, dec.ptr, 22);
  const fn = mod.exports.bobcat_vara_hf_decode;
  const ctx = mod._ctxDefaultPtr;
  const rep = mod._softRepPtr;
  return {
    run: () => { fn(ctx, sess.statePtr, rwW, rwO, rep); },
    cleanup: () => { pay.free(); tx0.free(); tx1.free(); dec.free(); l0.free(); l1.free(); ref.free(); sess.dispose(); },
  };
});

// B9. Wireless: BLE Coded PHY S=8 128b List=32 Soft Decode
runPairedBench("Wireless BLE Coded S=8 128b List=32", 0, 20, 9, 60, (mod) => {
  const bleP = { spreading: 8, pduBits: 128, accessAddress: 0x8e89bed6, crcInit: 0x555555, channel: 38, list: 32 };
  const pl = mod.createPlan(BobcatCodec.BLE, bleP, 1);
  const nChips = pl.geometry.wireBits, chipBytes = pl.geometry.wireBytes;
  const pdu = mod.allocAligned(16), chips = mod.allocAligned(chipBytes), out = mod.allocAligned(16);
  const llrs = mod.allocAligned(nChips * 2), ref = makeRefBuf(mod, 32, 3200);
  pdu.u8.set([0x42, 14, 0xa6, 0xa5, 0xa4, 0xa3, 0xa2, 0xc1, 1, 2, 3, 4, 5, 6, 7, 8]);
  pl.encode(pdu, chips, 16, chipBytes);
  for (let i = 0; i < nChips; i++) llrs.i16[i] = getBitMsb(chips.u8, i) ? -2600 : 2600;
  const kImp = [[1, 1], [1, 0], [1, 1], [1, 1]];
  for (const off of [10, 28, 46, 64, 82]) {
    let hit = 0;
    for (let dt = 0; dt < 4; dt++) {
      for (let j = 0; j < 2; j++) {
        if (!kImp[dt][j]) continue;
        const base = 296 + (off + dt) * 8 + j * 4;
        for (let c = 0; c < 4; c++) llrs.i16[base + c] = hit < 4 ? (-llrs.i16[base + c] / 32) | 0 : 0;
        hit++;
      }
    }
  }
  const rxPtr = mod._writeRx({ policy: { faBits: 20, oddsBits: 10, looks: 1 }, dataBuf: llrs, count: nChips, width: 16, refBuf: ref, refCount: 32 });
  const roA = mod._spanSlot(0, 0, 0);
  const rwW = mod._spanSlot(1, pl.workspace.ptr, pl.workspace.byteLength);
  const rwO = mod._spanSlot(2, out.ptr, 16);
  const fn = mod.exports.bobcat_plan_decode_soft;
  return {
    run: () => { fn(pl.ptr, rxPtr, roA, rwW, rwO, pl._repBuf.ptr, 1); },
    cleanup: () => { pdu.free(); chips.free(); out.free(); llrs.free(); ref.free(); pl.dispose(); },
  };
});

console.log("\n=== Bobcat Node V8 WebAssembly SIMD128 vs Scalar Benchmark (" + process.version + ") ===");
console.log(
  "Workload".padEnd(42) +
  "SIMD128 (us)".padStart(14) +
  "Scalar (us)".padStart(14) +
  "Speedup".padStart(11) +
  "Throughput (SIMD vs Scalar)".padStart(30)
);
console.log("-".repeat(111));
for (const r of benchRows) {
  const tp = r.simdMbs !== null
    ? `${r.simdMbs.toFixed(1)} vs ${r.scalarMbs.toFixed(1)} MiB/s`
    : `${(1e6 / r.simdUs).toFixed(0)} vs ${(1e6 / r.scalarUs).toFixed(0)} frames/s`;
  console.log(
    r.name.padEnd(42) +
    r.simdUs.toFixed(2).padStart(14) +
    r.scalarUs.toFixed(2).padStart(14) +
    `${r.speedup.toFixed(2)}x`.padStart(11) +
    tp.padStart(30)
  );
}


// ============================================================================
// 4. BOBCAT_2.0 Subsystems 9 & 10 (TPC + QR-Model2 SIMD128 == Scalar Parity)
// ============================================================================
{
  // 9. TPC 128x128+CRC32C hard & soft 3x3 stopping-set recovery (SIMD128 vs Scalar bit-exact)
  const tp = { profile: BobcatTpcProfile.P128X128_CRC32C, halfIterations: 8, chaseBits: 4, flags: 0 };
  const wsBytes = simd.tpcWorkspaceBytes(tp);
  assert.equal(wsBytes, scalar.tpcWorkspaceBytes(tp));
  const sWs = simd.allocAligned(wsBytes), cWs = scalar.allocAligned(wsBytes);
  const sMsg = simd.allocAligned(1593), cMsg = scalar.allocAligned(1593);
  const sCw = simd.allocAligned(2048), cCw = scalar.allocAligned(2048);
  const sDec = simd.allocAligned(1593), cDec = scalar.allocAligned(1593);
  const sLlr = simd.allocAligned(16384 * 2), cLlr = scalar.allocAligned(16384 * 2);

  for (let i = 0; i < 1593; i++) {
    const v = (i * 73 + 19) & 0xff;
    sMsg.u8[i] = v;
    cMsg.u8[i] = v;
  }
  sMsg.u8[1592] &= 0x80;
  cMsg.u8[1592] &= 0x80;

  simd.tpcEncode(tp, sMsg, sWs, sCw);
  scalar.tpcEncode(tp, cMsg, cWs, cCw);
  assertTypedEqual(sCw.u8, cCw.u8, "TPC 128x128+CRC32C encode parity");

  for (let b = 0; b < 16384; b++) {
    const v = getBitMsb(sCw.u8, b) ? -1850 : 1850;
    sLlr.i16[b] = v;
    cLlr.i16[b] = v;
  }
  for (let dr = 0; dr < 3; dr++) {
    for (let dc = 0; dc < 3; dc++) {
      const idx = (12 + dr) * 128 + (18 + dc);
      sLlr.i16[idx] = (-sLlr.i16[idx] / 6) | 0;
      cLlr.i16[idx] = (-cLlr.i16[idx] / 6) | 0;
    }
  }
  const tpol = { faBits: 24, oddsBits: 8, looks: 1 };
  const sRep = simd.tpcDecodeSoft(tp, { policy: tpol, dataBuf: sLlr, count: 16384, width: 16 }, sWs, sDec);
  const cRep = scalar.tpcDecodeSoft(tp, { policy: tpol, dataBuf: cLlr, count: 16384, width: 16 }, cWs, cDec);
  assert.deepEqual(sRep, cRep, "TPC 128x128+CRC32C soft report parity");
  assert.equal(sRep.verify.accepted, 1);
  assertTypedEqual(sDec.u8, sMsg.u8, "TPC 128x128+CRC32C soft recovery");

  sWs.free(); cWs.free(); sMsg.free(); cMsg.free(); sCw.free(); cCw.free(); sDec.free(); cDec.free(); sLlr.free(); cLlr.free();

  // 10. QR-Model2 V5-Q GRID_LLRS 4x4 glare + 8 smudged modules recovery (SIMD128 vs Scalar bit-exact)
  const qp = { version: 5, ecLevel: BobcatQrEcLevel.Q, maskPattern: 3, inputKind: BobcatQrInputKind.GRID_LLRS };
  const qg = simd.qrModel2Geometry(qp);
  assert.deepEqual(qg, scalar.qrModel2Geometry(qp));
  assert.equal(qg.dimension, 37);
  assert.equal(qg.totalBlocks, 4);
  assert.equal(qg.dataBytes, 62);

  const sqWs = simd.allocAligned(qg.workspaceBytes), cqWs = scalar.allocAligned(qg.workspaceBytes);
  const sqMsg = simd.allocAligned(62), cqMsg = scalar.allocAligned(62);
  const sqGrid = simd.allocAligned(qg.expectedLlrCount), cqGrid = scalar.allocAligned(qg.expectedLlrCount);
  const sqDec = simd.allocAligned(62), cqDec = scalar.allocAligned(62);
  const sqLlr = simd.allocAligned(qg.expectedLlrCount * 2), cqLlr = scalar.allocAligned(qg.expectedLlrCount * 2);

  for (let i = 0; i < 62; i++) {
    const v = (i * 41 + 7) & 0xff;
    sqMsg.u8[i] = v;
    cqMsg.u8[i] = v;
  }
  simd.qrModel2Encode(qp, sqMsg, sqWs, sqGrid);
  scalar.qrModel2Encode(qp, cqMsg, cqWs, cqGrid);
  assertTypedEqual(sqGrid.u8, cqGrid.u8, "QR-Model2 V5-Q grid encode parity");

  for (let i = 0; i < qg.expectedLlrCount; i++) {
    const v = sqGrid.u8[i] ? -6400 : 6400;
    sqLlr.i16[i] = v;
    cqLlr.i16[i] = v;
  }
  for (let r = 14; r < 18; r++) {
    for (let c = 14; c < 18; c++) {
      const idx = r * 37 + c;
      sqLlr.i16[idx] = 0;
      cqLlr.i16[idx] = 0;
    }
  }
  const qpol = { faBits: 24, oddsBits: 8, looks: qg.totalBlocks };
  const sqRep = simd.qrModel2DecodeSoft(qp, { policy: qpol, dataBuf: sqLlr, count: qg.expectedLlrCount, width: 16 }, sqWs, sqDec);
  const cqRep = scalar.qrModel2DecodeSoft(qp, { policy: qpol, dataBuf: cqLlr, count: qg.expectedLlrCount, width: 16 }, cqWs, cqDec);
  assert.deepEqual(sqRep, cqRep, "QR-Model2 V5-Q soft report parity");
  assert.equal(sqRep.verify.accepted, 1);
  assertTypedEqual(sqDec.u8, sqMsg.u8, "QR-Model2 V5-Q soft recovery");

  sqWs.free(); cqWs.free(); sqMsg.free(); cqMsg.free(); sqGrid.free(); cqGrid.free(); sqDec.free(); cqDec.free(); sqLlr.free(); cqLlr.free();
}

// ============================================================================
// 5. Hostile WASM Contract & Regression Suite
// ============================================================================
async function runHostileWasmContractSuite() {
  // 5a. Header & .d.ts constant/declaration parity (testHeaderAndDtsParity)
  const commonHdrText = fs.readFileSync(path.join(repoRootDir, "include/bobcat/common.h"), "utf8");
  const fecHdrText = fs.readFileSync(path.join(repoRootDir, "include/bobcat/bobcat.h"), "utf8");
  const sdHdrText = fs.readFileSync(path.join(repoRootDir, "include/bobcat/soft_decision.h"), "utf8");
  const dtsText = fs.readFileSync(path.join(repoRootDir, "bindings/wasm/bobcat.d.ts"), "utf8");
  for (const fnName of ["decodeSoftQ8", "BobcatFecPlanInfo", "packVerifyResult", "packHardResult", "packSoftResult", "packShortBatchResult", "tpcDecodeSoft", "qrModel2DecodeSoft", "dispose"]) {
    assert.ok(dtsText.includes(fnName), `bobcat.d.ts missing declaration for ${fnName}`);
  }
  assert.match(commonHdrText, /#define\s+BOBCAT_ABI_VERSION\s+0x00020000u/);
  assert.match(fecHdrText, /BOBCAT_EFFORT_ULTRA_FAST\s*=\s*0/);
  assert.match(sdHdrText, /BOBCAT_CODEC_QR_MODEL2\s*=\s*12u/);
  assert.equal(BobcatEffort.ULTRA_FAST, 0);
  assert.equal(BobcatEffort.DEEP, 3);
  assert.equal(BobcatEffort.AUTO_ESCALATE, undefined);

  // 5b. Logical byteLength & post-free UAF rejection (B2-16, BOB-01: testHostileAllocAlignedAndPostFree)
  const b11 = simd.allocAligned(11);
  assert.equal(b11.byteLength, 11, "BobcatBuffer.byteLength must equal exact requested byteLength (B2-16)");
  assert.equal(b11.u8.length, 11);
  assert.equal(b11.ptr & 63, 0);
  b11.free();
  assert.equal(b11.byteLength, 0);
  assert.equal(b11.ptr, 0);
  b11.free(); // idempotent double-free safe
  assert.throws(() => b11.u8, /freed/);
  assert.throws(() => b11.view, /freed/);
  assert.throws(() => b11.i16, /freed/);

  for (const badAlloc of [-1, 1.5, NaN, Infinity, 0x7fffff01, 0x100000000]) {
    assert.throws(() => simd.allocAligned(badAlloc), RangeError, `allocAligned(${badAlloc}) must reject`);
  }

  // 5c. Buffer capacity & u16/u32 integer bounds checks (B2-17, B2-18, RB2-1: testBufferCapacityBounds)
  const smallAcc = simd.allocAligned(16); // holds 8 int16s
  const smallI8 = simd.allocAligned(8);
  assert.throws(() => simd.llrAccumulate(smallAcc, smallI8, null, 9, 100), RangeError);
  assert.throws(() => simd.llrAccumulate(smallAcc, smallI8, null, 8, 0x10000), RangeError); // B2-18 no & 0xffff wrap!
  assert.throws(() => simd.llrAccumulate(smallAcc, smallI8, null, 8, -1), RangeError);
  assert.throws(() => simd.llrFinalizeI8(smallAcc, smallI8, 9), RangeError);

  // shortDecodeBatch lookReportsBuf capacity check (looks * 24 B)
  const sWs = simd.allocAligned(4096), sOut = simd.allocAligned(4), tooSmallLooks = simd.allocAligned(47), sLlr = simd.allocAligned(48 * 2);
  assert.throws(
    () => simd.shortDecodeBatch({ profile: 1 }, { dataBuf: sLlr, count: 48, width: 16 }, 2, sWs, sOut, 2, tooSmallLooks),
    RangeError
  );
  sWs.free(); sOut.free(); tooSmallLooks.free(); sLlr.free();
  smallAcc.free(); smallI8.free();

  // 5d. ADS-B opt-in enforcement & knownAddress = BOBCAT_NO_INDEX default (B2-21, RB2-4)
  assert.throws(
    () => simd.createPlan(BobcatCodec.ADSB, {}),
    (err) => err instanceof BobcatError && err.code === BobcatStatus.ERR_EXPERIMENTAL_OPT_IN_REQUIRED
  );
  const adPl = simd.createPlan(BobcatCodec.ADSB, { flags: BOBCAT_EXPERIMENTAL_ADSB });
  adPl.dispose();

  // 5e. VARA_HF k=128 default looks & null-policy combine + OSD generatorBuf (B2-19, B2-20, RB2-3, RB2-7)
  const sess128 = simd.createVaraSession({ k: 128, rate: BobcatVaraRate.RATE_1_2 });
  const rnd0 = { kind: BobcatHfRoundKind.DATA, rv: 0, repeat: 0, session: 0, sequence: 0, k: 128, rate: BobcatVaraRate.RATE_1_2 };
  const pay6 = simd.allocAligned(6), tx32 = simd.allocAligned(32), l256 = simd.allocAligned(256 * 2), ref128 = makeRefBuf(simd, 128, 3200);
  sess128.encode(rnd0, pay6, tx32, 6, 32);
  for (let i = 0; i < 256; i++) l256.i16[i] = getBitMsb(tx32.u8, i) ? -3200 : 3200;
  // Combine WITHOUT rxSpec.policy -> passes NULL policy pointer cleanly!
  sess128.combine(rnd0, { dataBuf: l256, count: 256, width: 16, refBuf: ref128, refCount: 128 });
  const dec6 = simd.allocAligned(6);
  const vrep128 = sess128.decode(dec6, 6);
  assert.equal(vrep128.verify.accepted, 1);
  pay6.free(); tx32.free(); l256.free(); ref128.free(); dec6.free(); sess128.dispose();

  // OSD custom generatorBuf support (RB2-7)
  const genBuf = simd.allocAligned(8 * 2); // k=8 rows x 2 bytes (n=16)
  for (let r = 0; r < 8; r++) {
    genBuf.u8[r * 2 + 0] = 0x80 >>> r;
    genBuf.u8[r * 2 + 1] = (0x80 >>> r) ^ 0xff;
  }
  const customOsd = simd.createPlan(BobcatCodec.OSD, { profile: 0, order: 1, n: 16, k: 8, generatorBuf: genBuf });
  customOsd.dispose();
  genBuf.free();

  // 5f. Multi-word RS1B Plan.decodeSoft bounds check (testMultiWordPlanDecodeSoft)
  const rs2 = simd.createPlan(BobcatCodec.RS1B, { n: 15, k: 9, polynomial: 0x11d, softMode: 1 }, 2);
  const shortLlr = simd.allocAligned(15 * 8 * 2); // only 1 word instead of 2!
  const out2 = simd.allocAligned(30);
  assert.throws(
    () => rs2.decodeSoft({ policy: { looks: 2 }, dataBuf: shortLlr, count: 2 * 15 * 8, width: 16 }, out2),
    RangeError
  );
  shortLlr.free(); out2.free(); rs2.dispose();

  // 5g. Fresh BobcatSoftDecisionWasm & BobcatFecWasm post-dispose lifecycle rejection (BOB-01, BOB-02: testPostDisposeLifecycle)
  const tmpWasm = await loadBobcatSoftDecisionWasm(scalarMod);
  const tmpBuf = tmpWasm.allocAligned(32);
  tmpWasm.dispose();
  tmpWasm.dispose(); // idempotent
  assert.throws(() => tmpWasm.allocAligned(32), /disposed/);
  assert.throws(() => tmpWasm.statusString(0), /disposed/);
  assert.throws(() => tmpBuf.u8, /disposed|freed/);

  const tmpFecWasm = await loadBobcatWasm(new WebAssembly.Module(fs.readFileSync(fecScalarPath)));
  const tmpFecBuf = tmpFecWasm.allocAligned(32);
  tmpFecWasm.dispose();
  tmpFecWasm.dispose(); // idempotent
  assert.throws(() => tmpFecWasm.allocAligned(32), /disposed/);
  assert.throws(() => tmpFecWasm.statusString(0), /disposed/);
  assert.throws(() => tmpFecBuf.u8, /disposed|freed/);

  console.log("[Bobcat WASM] Hostile Contract & Regression Suite: ALL PASS!");
}

await runHostileWasmContractSuite();

async function runExtendedWasmRegressionSuite() {
  assert.equal(BOBCAT_MAX_SHORT_BATCH_LOOKS, 1048576);

  // 1. B-BUG-P2-15: verify() i64 BigInt range validation (no silent 2^64 wrap)
  const vWs = simd.allocAligned(4096);
  const baseCand = [{ logMassLo: -1000n, logMassHi: -1000n, index: 0, checked: BobcatCheckFlag.REENCODE, failed: 0 }];
  for (const badBig of [1n << 63n, -(1n << 63n) - 1n, 1n << 80n, -(1n << 80n)]) {
    assert.throws(() => simd.verify({ tailMode: 1 }, { omittedHi: badBig }, baseCand, vWs), RangeError);
    assert.throws(() => simd.verify({ tailMode: 1 }, { referenceLo: badBig }, baseCand, vWs), RangeError);
    assert.throws(
      () => simd.verify({ tailMode: 1 }, { omittedHi: -2000n }, [{ ...baseCand[0], logMassHi: badBig }], vWs),
      RangeError
    );
    assert.throws(
      () => simd.verify({ tailMode: 1 }, { omittedHi: -2000n }, [{ ...baseCand[0], logMassLo: badBig }], vWs),
      RangeError
    );
  }
  vWs.free();

  // 2. B-BUG-P2-41: shortDecodeBatch supports looks > 4096 (e.g. looks = 4097 on QR_FORMAT 15-bit profile = 61,455 obs)
  {
    const looks = 4097;
    const obsTotal = looks * 15;
    // QR Format (profile = 9): data5 = 0 -> 0x5412 masked 15-bit codeword (MSB-first bits 14..0 of 0x5412)
    const fmt15 = 0x5412;
    const llrBuf = simd.allocAligned(obsTotal * 2);
    for (let i = 0; i < obsTotal; i++) {
      llrBuf.i16[i] = (i & 1) ? -8000 : 8000; // alternating pattern far from all QR Format codewords
    }
    const winLook = 4096;
    for (let b = 0; b < 15; b++) {
      const bit = (fmt15 >>> (14 - b)) & 1;
      llrBuf.i16[winLook * 15 + b] = bit ? -16000 : 16000;
    }
    const sRef = makeRefBuf(simd, 64, 8000);
    const ws = simd.allocAligned(524288);
    const out = simd.allocAligned(4);
    const res = simd.shortDecodeBatch(
      { profile: 9, copies: 1 },
      { policy: { tailMode: 1, faBits: 20, oddsBits: 6, looks }, dataBuf: llrBuf, count: obsTotal, width: 16, refBuf: sRef, refCount: 64 },
      looks,
      ws,
      out,
      1
    );
    assert.equal(res.verify.accepted, 1);
    assert.equal(res.hypothesisIndex, winLook);
    assert.equal(res.effectiveLooks, looks);
    assert.equal(out.u8[0] >>> 3, 0);
    llrBuf.free(); sRef.free(); ws.free(); out.free();
  }

  // 3. B-BUG-P2-13: BobcatError carries .softDiag/.verify/.hardDiag + workspaceSoftDiag/workspaceHardDiag
  {
    const tpcParams = { profile: 2 }; // 128x128+CRC32C
    const wsBytes = simd.tpcWorkspaceBytes(tpcParams);
    const ws = simd.allocAligned(wsBytes);
    // Fresh zeroed workspace has no staged diagnostics -> returns null cleanly
    assert.equal(simd.workspaceSoftDiag(ws), null);
    assert.equal(simd.workspaceHardDiag(ws), null);

    const msg = simd.allocAligned(1593);
    for (let i = 0; i < 1592; i++) msg.u8[i] = (i * 31 + 7) & 0xff;
    msg.u8[1592] = 0x80;
    const cw = simd.allocAligned(2048);
    simd.tpcEncode(tpcParams, msg, ws, cw, 1593, 2048);

    const llrs = simd.allocAligned(16384 * 2);
    for (let i = 0; i < 16384; i++) llrs.i16[i] = getBitMsb(cw.u8, i) ? -2048 : 2048;
    const badRef = makeRefBuf(simd, 64, -1024);
    const dec = simd.allocAligned(1593);

    let caughtSoft = null;
    try {
      simd.tpcDecodeSoft(
        tpcParams,
        {
          policy: { tailMode: 1, faBits: 20, oddsBits: 6, looks: 1, requiredChecks: BobcatCheckFlag.SYNC },
          dataBuf: llrs,
          count: 16384,
          width: 16,
          refBuf: badRef,
          refCount: 64
        },
        ws,
        dec,
        1593
      );
    } catch (err) {
      caughtSoft = err;
    }
    assert.ok(caughtSoft instanceof BobcatError);
    assert.equal(caughtSoft.code, BobcatStatus.ERR_REJECTED_UNVERIFIED);
    assert.ok(caughtSoft.softDiag !== null && caughtSoft.verify !== null);
    assert.equal(caughtSoft.verify.accepted, 0);
    const wsSoft = simd.softDiag(ws);
    assert.ok(wsSoft !== null);
    assert.equal(wsSoft.bestMetric, caughtSoft.softDiag.bestMetric);

    // Hard multi-word RS1B failure attaches .hardDiag array
    const rsPl = simd.createPlan(BobcatCodec.RS1B, { n: 15, k: 11, polynomial: 0x11d, softMode: 1 }, 2);
    const rsIn = simd.allocAligned(30);
    const rsCw = simd.allocAligned(30);
    const rsOut = simd.allocAligned(30);
    rsPl.encode(rsIn, rsCw, 22, 30);
    // Word 0 has 1 error (recoverable), Word 1 has 5 errors (> t = 2 -> uncorrectable)
    rsCw.u8[0] ^= 0x55;
    for (let j = 0; j < 5; j++) rsCw.u8[15 + j] ^= 0x33 + j;
    let caughtHard = null;
    try {
      rsPl.decode(rsCw, rsOut, null, 30, 30);
    } catch (err) {
      caughtHard = err;
    }
    assert.ok(caughtHard instanceof BobcatError);
    assert.equal(caughtHard.code, BobcatStatus.ERR_UNCORRECTABLE);
    assert.ok(Array.isArray(caughtHard.hardDiag) && caughtHard.hardDiag.length === 2);
    assert.equal(caughtHard.hardDiag[0].status, BobcatStatus.OK);
    assert.equal(caughtHard.hardDiag[0].corrected, 1);
    assert.equal(caughtHard.hardDiag[1].status, BobcatStatus.ERR_UNCORRECTABLE);
    const wsHard = simd.hardDiag(rsPl.workspace);
    assert.deepEqual(wsHard, caughtHard.hardDiag);

    rsIn.free(); rsCw.free(); rsOut.free(); rsPl.dispose();
    msg.free(); cw.free(); llrs.free(); badRef.free(); dec.free(); ws.free();
  }

  // 4. B-BUG-P1-25 + R4-BOB-P1-01 & Rank #19: High-SNR (>126 Q5) TPC 3x3 stopping set & exhaustive 65,536 quantize parity!
  {
    const tpcParams = { profile: 2 };
    const wsS = simd.allocAligned(simd.tpcWorkspaceBytes(tpcParams));
    const wsC = scalar.allocAligned(scalar.tpcWorkspaceBytes(tpcParams));
    const msgS = simd.allocAligned(1593), cwS = simd.allocAligned(2048);
    for (let i = 0; i < 1592; i++) msgS.u8[i] = (i * 73 + 19) & 0xff;
    msgS.u8[1592] = 0x80;
    simd.tpcEncode(tpcParams, msgS, wsS, cwS, 1593, 2048);

    const llrS = simd.allocAligned(16384 * 2), llrC = scalar.allocAligned(16384 * 2);
    for (let i = 0; i < 16384; i++) {
      const v = getBitMsb(cwS.u8, i) ? -3600 : 3600;
      llrS.i16[i] = v;
      llrC.i16[i] = v;
    }
    for (const r of [21, 57, 103]) {
      for (const c of [34, 78, 110]) {
        const idx = r * 128 + c;
        const inv = getBitMsb(cwS.u8, idx) ? 1080 : -1080;
        llrS.i16[idx] = inv;
        llrC.i16[idx] = inv;
      }
    }
    const outS = simd.allocAligned(1593), outC = scalar.allocAligned(1593);
    const pol = { tailMode: 1, faBits: 20, oddsBits: 8, looks: 1 };
    const repS = simd.tpcDecodeSoft(tpcParams, { policy: pol, dataBuf: llrS, count: 16384, width: 16 }, wsS, outS, 1593);
    const repC = scalar.tpcDecodeSoft(tpcParams, { policy: pol, dataBuf: llrC, count: 16384, width: 16 }, wsC, outC, 1593);
    assert.deepEqual(outS.u8, msgS.u8);
    assert.deepEqual(outC.u8, msgS.u8);
    assert.equal(repS.verify.logPostRatio, repC.verify.logPostRatio);
    assert.equal(repS.bestMetric, repC.bestMetric);
    wsS.free(); wsC.free(); msgS.free(); cwS.free(); llrS.free(); llrC.free(); outS.free(); outC.free();

    // Exhaustive 65,536 int16_t non-pow2 Barrett quantize parity (WASM_SIMD128 vs SCALAR)
    const sampS = simd.allocAligned(65536 * 2), sampC = scalar.allocAligned(65536 * 2);
    for (let v = -32768; v <= 32767; v++) {
      sampS.i16[v + 32768] = v;
      sampC.i16[v + 32768] = v;
    }
    const q16S = simd.allocAligned(65536 * 2), q16C = scalar.allocAligned(65536 * 2);
    const q8S = simd.allocAligned(65536), q8C = scalar.allocAligned(65536);
    for (const sig of [3, 333333, 524287, 1048573, 1549082005]) {
      simd.quantize(sig, sampS, 16, q16S);
      scalar.quantize(sig, sampC, 16, q16C);
      assert.deepEqual(q16S.u8, q16C.u8, `quantize width=16 mismatch at sigma2=${sig}`);

      simd.quantize(sig, sampS, 8, q8S);
      scalar.quantize(sig, sampC, 8, q8C);
      assert.deepEqual(q8S.u8, q8C.u8, `quantize width=8 mismatch at sigma2=${sig}`);
    }
    sampS.free(); sampC.free(); q16S.free(); q16C.free(); q8S.free(); q8C.free();

    // Round-6: omitted RS1B softMode, M17_LSF preset without raw fields, self-describing QR Model 2, decodedBytes, _busy guard
    {
      const rsDef = simd.createPlan(BobcatCodec.RS1B, { n: 26, k: 19, polynomial: 0x11d });
      assert.equal(decodedBytes(rsDef.geometry), 26);
      const mBuf = simd.allocAligned(19), cBuf = simd.allocAligned(26), dBuf = simd.allocAligned(26);
      const lBuf = simd.allocAligned(26 * 8 * 2), rBuf = makeRefBuf(simd, 32, 1600);
      for (let i = 0; i < 19; i++) mBuf.u8[i] = (i * 13 + 7) & 0xff;
      rsDef.encode(mBuf, cBuf);
      for (let b = 0; b < 26 * 8; b++) {
        lBuf.i16[b] = ((cBuf.u8[b >> 3] >> (7 - (b & 7))) & 1) ? -3200 : 3200;
      }
      const [sRep] = rsDef.decodeSoft({ count: 26 * 8, width: 16, dataBuf: lBuf, refBuf: rBuf, refCount: 32 }, dBuf);
      assert.equal(sRep.verify.accepted, 1);
      assert.deepEqual(dBuf.u8.subarray(0, 19), mBuf.u8);

      // Reentrancy / dispose-while-busy guard
      rsDef._busy = true;
      assert.throws(() => rsDef.encode(mBuf, cBuf), /reentrant call prohibited/);
      assert.throws(() => rsDef.dispose(), /while an operation is in progress/);
      rsDef._busy = false;
      rsDef.dispose();
      mBuf.free(); cBuf.free(); dBuf.free(); lBuf.free(); rBuf.free();

      // Trellis M17_LSF preset without raw constraint/g0/g1/termination fields
      const m17Pl = simd.createPlan(BobcatCodec.VITERBI_WAVA, { profile: BobcatTrellisProfile.M17_LSF });
      assert.equal(decodedBytes(m17Pl.geometry), 28);
      m17Pl.dispose();

      // Self-describing QR Model 2 (version=0 + BobcatQrFlag.AUTO_FORMAT)
      const qpEnc = { version: 7, ecLevel: BobcatQrEcLevel.M, maskPattern: 5, inputKind: BobcatQrInputKind.GRID_LLRS };
      const qg = simd.qrModel2Geometry(qpEnc);
      const qWs = simd.allocAligned(BOBCAT_QR_MAX_WORKSPACE_BYTES);
      const qMsg = simd.allocAligned(qg.dataBytes);
      for (let i = 0; i < qg.dataBytes; i++) qMsg.u8[i] = (i * 29 + 11) & 0xff;
      const gridN = qg.dimension * qg.dimension;
      const qGrid = simd.allocAligned(gridN);
      simd.qrModel2Encode(qpEnc, qMsg, qWs, qGrid);
      const qLlr = simd.allocAligned(gridN * 2);
      for (let i = 0; i < gridN; i++) qLlr.i16[i] = qGrid.u8[i] ? -3200 : 3200;
      const qOut = simd.allocAligned(BOBCAT_QR_MAX_DATA_BYTES);
      const qAutoRep = simd.qrModel2DecodeSoft(
        { version: 0, inputKind: BobcatQrInputKind.GRID_LLRS, flags: BobcatQrFlag.AUTO_FORMAT },
        { dataBuf: qLlr, count: gridN, width: 16 },
        qWs,
        qOut
      );
      assert.equal(qAutoRep.verify.accepted, 1);
      assert.deepEqual(qOut.u8.subarray(0, qg.dataBytes), qMsg.u8);

      // Raw dataPtr / refPtr / generatorPtr OOB and scratch-overlap guards
      assert.throws(
        () => simd.qrModel2DecodeSoft(
          qpEnc,
          { dataPtr: simd.memory.buffer.byteLength - 4, count: gridN, width: 16 },
          qWs,
          qOut
        ),
        /exceeds WASM linear memory/
      );
      assert.throws(
        () => simd.qrModel2DecodeSoft(
          qpEnc,
          { dataPtr: simd._scratch.ptr + 16, count: gridN, width: 16 },
          qWs,
          qOut
        ),
        /overlaps internal BobcatSoftDecisionWasm scratch/
      );
      assert.throws(
        () => simd.createPlan(BobcatCodec.OSD, {
          profile: BobcatOsdProfile.CUSTOM,
          order: 1,
          n: 16,
          k: 4,
          generatorPtr: simd._scratch.ptr,
          generatorBytes: 8,
        }),
        /overlaps internal BobcatSoftDecisionWasm scratch/
      );
      qWs.free(); qMsg.free(); qGrid.free(); qLlr.free(); qOut.free();
    }
  }

  console.log("[Bobcat WASM] Extended Regression Suite: ALL PASS!");
}

await runExtendedWasmRegressionSuite();

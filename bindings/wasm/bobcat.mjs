/**
 * Zero-copy WebAssembly ESM bindings for Bobcat (BOBCAT_2.0 C99 ABI).
 *
 * Compatible with Browser, Web Worker, Cloudflare Worker, Deno, Bun, and Node V8.
 * Zero host imports, zero SharedArrayBuffer requirement, zero hot-path allocations.
 */

export const BOBCAT_ABI_VERSION = 0x00020000;
export const BOBCAT_WORKSPACE_ALIGN = 64;
export const BOBCAT_MAX_WORDS = 4096;
export const BOBCAT_MAX_CANDIDATES = 64;
export const BOBCAT_MAX_OBSERVATIONS = 65536;
export const BOBCAT_NO_INDEX = 0xffffffff;
export const BOBCAT_EXPERIMENTAL_ADSB = 0x00000001;
export const BOBCAT_LOG_ZERO = -9223372036854775808n;

export const BobcatStatus = Object.freeze({
  OK: 0,
  ERR_REJECTED_UNVERIFIED: -1,
  ERR_UNCORRECTABLE: -2,
  ERR_INVALID_ARG: -3,
  ERR_BUFFER_TOO_SMALL: -4,
  ERR_WORKSPACE_TOO_SMALL: -5,
  ERR_UNALIGNED_WORKSPACE: -6,
  ERR_UNSUPPORTED_ISA: -7,
  ERR_EXPERIMENTAL_OPT_IN_REQUIRED: -8,
  ERR_UNSUPPORTED_PROFILE: -9,
  ERR_OVERLAP: -10,
  ERR_OVERFLOW: -11,
  ERR_BAD_STATE: -12,
  ERR_DUPLICATE: -13,
  ERR_NEED_MORE: -14,
  ERR_CALIBRATION: -15,
  ERR_INTERNAL: -16,
  ERR_ABI_MISMATCH: -17,
});

export const BobcatIsa = Object.freeze({
  AUTO: 0,
  SCALAR: 1,
  SSSE3: 2,
  AVX2: 3,
  AVX2_GFNI: 4,
  AVX512: 5,
  AVX512_GFNI: 6,
  NEON: 7,
  WASM_SIMD128: 8,
});

export const BobcatCodec = Object.freeze({
  RS1B: 1,
  GOLAY_SHORT: 2,
  VITERBI_WAVA: 3,
  MLSE: 4,
  OSD: 5,
  LDPC_HF: 6,
  VARA_HF: 7,
  ADSB: 8,
  BLE: 9,
  RFID: 10,
});

export const BobcatRsBasis = Object.freeze({
  POLY: 0,
  CCSDS_DUAL: 1,
});

export const BobcatRsSoftMode = Object.freeze({
  GMD_CHASE: 1,
  BIT_ERASURES: 2,
  GRAY_CHASE2: 3,
});

export const BobcatShortProfile = Object.freeze({
  M17: 1,
  POCSAG31: 2,
  POCSAG32: 3,
  BT15: 4,
  BT_HEC: 5,
  TC63: 6,
  P25_NID: 7,
  DMR_QR16: 8,
  QR_FORMAT: 9,
  QR_VERSION: 10,
});

export const BobcatShortAlg = Object.freeze({
  ML: 1,
  CHASE: 2,
});

export const BobcatShortFlag = Object.freeze({
  POLARITY_INVARIANT: 1,
  ANTIPODAL_HALF_SPACE: 2,
  TC63_IGNORE_FILLER: 4,
});

export const BobcatTermination = Object.freeze({
  ZERO_TAIL: 1,
  TRUNCATED: 2,
  TAIL_BITING: 3,
});

export const BobcatTrellisProfile = Object.freeze({
  RAW: 0,
  M17_LSF: 1,
  CCSDS_RS: 2,
});

export const BobcatLineCode = Object.freeze({
  FM0: 1,
  MILLER: 2,
});

export const BobcatOsdProfile = Object.freeze({
  CUSTOM: 0,
  QR1H: 1,
  QR2H: 2,
  EBCH128: 3,
  IL2P15: 4,
});

export const BobcatOsdFlag = Object.freeze({
  DMIN_TAIL: 1,
});

export const BobcatLdpcGraph = Object.freeze({
  FT8: 1,
  MSK80: 2,
  MSK90: 3,
  FST101: 4,
  FST74: 5,
  TC128: 6,
  TC256: 7,
  TC512: 8,
  HRA56: 9,
  HRA112: 10,
  C2_128_256: 11,
  C2_256_512: 12,
  HRAB396: 13,
  H2064_516: 14,
  C2_1024_2048: 15,
  C2_4096_8192: 16,
  DATAC0: 17,
  DATAC1: 18,
  DATAC3: 19,
  DATAC4: 20,
  DATAC13: 21,
  C2_2020: 22,
});

export const BobcatVaraControl = Object.freeze({
  WAVA: 1,
  EBCH: 2,
});

export const BobcatVaraRate = Object.freeze({
  RATE_7_8: 0,
  RATE_3_4: 1,
  RATE_1_2: 2,
  RATE_1_3: 3,
  RATE_1_4: 4,
});

export const BobcatHfRoundKind = Object.freeze({
  DATA: 0,
  NAK: 1,
  ACK: 2,
});

export const BobcatRfidProfile = Object.freeze({
  EPC: 1,
  QUERY: 2,
});

export const BobcatCheckFlag = Object.freeze({
  SYNDROME: 1,
  CRC: 2,
  PARITY: 4,
  SYNC: 8,
  SYNTAX: 16,
  TRACK: 32,
  SESSION: 64,
  REENCODE: 128,
});

export const BobcatVerifyFlag = Object.freeze({
  H0: 1,
  NP_PASS: 2,
  FORNEY_PASS: 4,
  CHECKS_PASS: 8,
  TAIL_BOUND: 16,
  COMPLETE: 32,
  CALIBRATED: 64,
  TIE: 128,
  CLAMPED: 256,
  FOLDED: 512,
  EXPERIMENTAL: 1024,
  ERASURE: 2048,
  POLARITY_FLIPPED: 4096,
});

function readCString(memBuf, ptr) {
  if (!ptr) return "";
  const u8 = new Uint8Array(memBuf);
  let end = ptr;
  while (end < u8.length && u8[end] !== 0) end++;
  let s = "";
  for (let i = ptr; i < end; i++) s += String.fromCharCode(u8[i]);
  return s;
}

export class BobcatError extends Error {
  constructor(code, message, op) {
    super(`Bobcat ${op} failed (${code}): ${message}`);
    this.name = "BobcatError";
    this.code = code;
  }
}

/**
 * 64-byte aligned zero-copy slice inside WebAssembly linear memory.
 */
export class BobcatBuffer {
  constructor(bobcat, rawPtr, alignedPtr, byteLength) {
    this._bobcat = bobcat;
    this._rawPtr = rawPtr >>> 0;
    this.ptr = alignedPtr >>> 0;
    this.byteLength = byteLength >>> 0;
    this._buf = null;
    this._u8 = null;
    this._i8 = null;
    this._i16 = null;
    this._u16 = null;
    this._i32 = null;
    this._u32 = null;
  }

  _ensureAlive() {
    if (this._rawPtr === 0) {
      throw new Error("BobcatBuffer has been freed");
    }
  }

  _sync() {
    this._ensureAlive();
    const buf = this._bobcat.memory.buffer;
    if (this._buf !== buf) {
      this._buf = buf;
      this._u8 = new Uint8Array(buf, this.ptr, this.byteLength);
      this._i8 = new Int8Array(buf, this.ptr, this.byteLength);
      this._i16 = (this.ptr & 1) === 0 ? new Int16Array(buf, this.ptr, this.byteLength >>> 1) : null;
      this._u16 = (this.ptr & 1) === 0 ? new Uint16Array(buf, this.ptr, this.byteLength >>> 1) : null;
      this._i32 = (this.ptr & 3) === 0 ? new Int32Array(buf, this.ptr, this.byteLength >>> 2) : null;
      this._u32 = (this.ptr & 3) === 0 ? new Uint32Array(buf, this.ptr, this.byteLength >>> 2) : null;
    }
  }

  get view() { this._sync(); return this._u8; }
  get u8() { this._sync(); return this._u8; }
  get i8() { this._sync(); return this._i8; }
  get i16() { this._sync(); return this._i16; }
  get u16() { this._sync(); return this._u16; }
  get i32() { this._sync(); return this._i32; }
  get u32() { this._sync(); return this._u32; }

  free() {
    if (this._rawPtr !== 0) {
      this._bobcat.exports.free(this._rawPtr);
      this._rawPtr = 0;
      this.ptr = 0;
      this._buf = null;
      this._u8 = null;
      this._i8 = null;
      this._i16 = null;
      this._u16 = null;
      this._i32 = null;
      this._u32 = null;
    }
  }
}

export function packVerifyResult(dv, off) {
  return {
    logPostRatio: dv.getBigInt64(off + 0, true),
    accepted: dv.getUint32(off + 8, true),
    candidateCount: dv.getUint32(off + 12, true),
    pfaBoundLog2: dv.getInt32(off + 16, true),
    flags: dv.getUint32(off + 20, true),
    winner: dv.getUint32(off + 24, true),
    residualRank: dv.getUint32(off + 28, true),
  };
}

export function packHardResult(dv, off) {
  return {
    status: dv.getInt32(off + 0, true),
    kind: dv.getUint32(off + 4, true),
    corrected: dv.getUint32(off + 8, true),
    erasedUsed: dv.getUint32(off + 12, true),
    failingWordIndex: dv.getUint32(off + 16, true),
  };
}

export function packSoftResult(dv, off) {
  return {
    verify: packVerifyResult(dv, off + 0),
    bestMetric: dv.getBigInt64(off + 32, true),
    secondMetric: dv.getBigInt64(off + 40, true),
    kind: dv.getUint32(off + 48, true),
    corrected: dv.getUint32(off + 52, true),
    iterations: dv.getUint32(off + 56, true),
    trials: dv.getUint32(off + 60, true),
  };
}

export function packShortBatchResult(dv, off) {
  return {
    verify: packVerifyResult(dv, off + 0),
    bestMetric: dv.getBigInt64(off + 32, true),
    secondMetric: dv.getBigInt64(off + 40, true),
    llrMargin: dv.getBigInt64(off + 48, true),
    hypothesisIndex: dv.getUint32(off + 56, true),
    kind: dv.getUint32(off + 60, true),
    corrected: dv.getUint32(off + 64, true),
    effectiveLooks: dv.getUint32(off + 68, true),
    polarityFlipped: dv.getUint8(off + 72),
  };
}

function zeroBytes(u8, off, len) {
  u8.fill(0, off, off + len);
}

/**
 * Compiled immutable Bobcat codec plan with pre-allocated 64-byte-aligned workspace.
 */
export class BobcatPlan {
  constructor(bobcat, planStorage, planPtr, geometry, batch) {
    this._bobcat = bobcat;
    this._storage = planStorage;
    this.ptr = planPtr >>> 0;
    this.geometry = geometry;
    this.batch = batch >>> 0;
    this.workspace = null;
    this._repBuf = null;
    this._rxBuf = null;
    try {
      this.workspace = bobcat.allocAligned(Math.max(64, geometry.workspaceBytes));
      this._repBuf = bobcat.allocAligned(Math.max(64, this.batch * 64));
      this._rxBuf = bobcat.allocAligned(Math.max(64, this.batch * (28 + 40)));
    } catch (err) {
      if (this._rxBuf) this._rxBuf.free();
      if (this._repBuf) this._repBuf.free();
      if (this.workspace) this.workspace.free();
      throw err;
    }
  }

  _ensureAlive() {
    if (this.ptr === 0) {
      throw new Error("BobcatPlan has been disposed");
    }
  }

  encode(dataBuf, codedBuf, dataBytes = dataBuf.byteLength, codedBytes = codedBuf.byteLength) {
    this._ensureAlive();
    if (dataBuf && typeof dataBuf._ensureAlive === "function") dataBuf._ensureAlive();
    if (codedBuf && typeof codedBuf._ensureAlive === "function") codedBuf._ensureAlive();
    const b = this._bobcat;
    const roData = b._spanSlot(0, dataBuf.ptr, dataBytes);
    const rwWs = b._spanSlot(1, this.workspace.ptr, this.workspace.byteLength);
    const rwCoded = b._spanSlot(2, codedBuf.ptr, codedBytes);
    b._check(b.exports.bobcat_plan_encode(this.ptr, roData, rwWs, rwCoded), "bobcat_plan_encode");
  }

  decode(receivedBuf, decodedBuf, erasedBuf = null, receivedBytes = receivedBuf.byteLength, decodedBytes = decodedBuf.byteLength) {
    this._ensureAlive();
    if (receivedBuf && typeof receivedBuf._ensureAlive === "function") receivedBuf._ensureAlive();
    if (decodedBuf && typeof decodedBuf._ensureAlive === "function") decodedBuf._ensureAlive();
    if (erasedBuf && typeof erasedBuf._ensureAlive === "function") erasedBuf._ensureAlive();
    const b = this._bobcat;
    const roRx = b._spanSlot(0, receivedBuf.ptr, receivedBytes);
    const roEr = erasedBuf ? b._spanSlot(1, erasedBuf.ptr, erasedBuf.byteLength) : b._spanSlot(1, 0, 0);
    const rwWs = b._spanSlot(2, this.workspace.ptr, this.workspace.byteLength);
    const rwDec = b._spanSlot(3, decodedBuf.ptr, decodedBytes);
    const st = b.exports.bobcat_plan_decode(this.ptr, roRx, roEr, rwWs, rwDec, this._repBuf.ptr, this.batch);
    b._check(st, "bobcat_plan_decode");
    const dv = b._dv();
    const out = new Array(this.batch);
    for (let i = 0; i < this.batch; i++) out[i] = packHardResult(dv, this._repBuf.ptr + i * 20);
    return out;
  }

  decodeSoft(rxSpec, decodedBuf, auxBuf = null, decodedBytes = decodedBuf.byteLength) {
    this._ensureAlive();
    if (decodedBuf && typeof decodedBuf._ensureAlive === "function") decodedBuf._ensureAlive();
    if (auxBuf && typeof auxBuf._ensureAlive === "function") auxBuf._ensureAlive();
    const b = this._bobcat;
    const rxBase = this._rxBuf.ptr;
    const polBase = (rxBase + this.batch * 28 + 7) & ~7;
    if (Array.isArray(rxSpec)) {
      if (rxSpec.length !== this.batch) {
        throw new RangeError(`BobcatPlan.decodeSoft expected ${this.batch} rxSpec items, got ${rxSpec.length}`);
      }
      for (let i = 0; i < this.batch; i++) {
        b._writeRxWithPol(rxSpec[i], rxBase + i * 28, polBase + i * 40);
      }
    } else if (this.batch > 1) {
      if (!rxSpec || typeof rxSpec !== "object") {
        throw new TypeError("BobcatPlan.decodeSoft requires an rxSpec object or array");
      }
      const totalCount = rxSpec.count >>> 0;
      if (totalCount % this.batch !== 0) {
        throw new RangeError(`Aggregate rxSpec.count (${totalCount}) is not divisible by batch (${this.batch})`);
      }
      const perWordCount = (totalCount / this.batch) >>> 0;
      const elemBytes = ((rxSpec.width ?? 16) >>> 0) === 8 ? 1 : 2;
      if (rxSpec.dataBuf && typeof rxSpec.dataBuf._ensureAlive === "function") rxSpec.dataBuf._ensureAlive();
      const baseDataPtr = rxSpec.dataBuf ? rxSpec.dataBuf.ptr : (rxSpec.dataPtr >>> 0);
      for (let i = 0; i < this.batch; i++) {
        b._writeRxWithPol(
          {
            ...rxSpec,
            dataBuf: null,
            dataPtr: (baseDataPtr + i * perWordCount * elemBytes) >>> 0,
            count: perWordCount,
          },
          rxBase + i * 28,
          polBase + i * 40
        );
      }
    } else {
      b._writeRxWithPol(rxSpec, rxBase, polBase);
    }
    const roAux = auxBuf ? b._spanSlot(0, auxBuf.ptr, auxBuf.byteLength) : b._spanSlot(0, 0, 0);
    const rwWs = b._spanSlot(1, this.workspace.ptr, this.workspace.byteLength);
    const rwDec = b._spanSlot(2, decodedBuf.ptr, decodedBytes);
    const st = b.exports.bobcat_plan_decode_soft(this.ptr, rxBase, roAux, rwWs, rwDec, this._repBuf.ptr, this.batch);
    b._check(st, "bobcat_plan_decode_soft");
    const dv = b._dv();
    const out = new Array(this.batch);
    for (let i = 0; i < this.batch; i++) out[i] = packSoftResult(dv, this._repBuf.ptr + i * 64);
    return out;
  }

  dispose() {
    if (this._rxBuf) { this._rxBuf.free(); this._rxBuf = null; }
    if (this._repBuf) { this._repBuf.free(); this._repBuf = null; }
    if (this.workspace) { this.workspace.free(); this.workspace = null; }
    if (this._storage) { this._storage.free(); this._storage = null; }
    this.ptr = 0;
  }
}

/**
 * Stateful VARA_HF incremental-redundancy HARQ session.
 */
export class BobcatVaraSession {
  constructor(bobcat, ctxPtr, paramsBuf, stateStorage, statePtr, workspace) {
    this._bobcat = bobcat;
    this._ctxPtr = ctxPtr >>> 0;
    this._paramsBuf = paramsBuf;
    this._stateStorage = stateStorage;
    this.statePtr = statePtr >>> 0;
    this.workspace = workspace;
  }

  _ensureAlive() {
    if (this.statePtr === 0) {
      throw new Error("BobcatVaraSession has been disposed");
    }
  }

  encode(roundObj, dataBuf, txBuf, dataBytes = dataBuf.byteLength, txBytes = txBuf.byteLength) {
    this._ensureAlive();
    if (dataBuf && typeof dataBuf._ensureAlive === "function") dataBuf._ensureAlive();
    if (txBuf && typeof txBuf._ensureAlive === "function") txBuf._ensureAlive();
    const b = this._bobcat;
    const rndPtr = b._writeRound(roundObj);
    const roData = b._spanSlot(0, dataBuf.ptr, dataBytes);
    const rwWs = b._spanSlot(1, this.workspace.ptr, this.workspace.byteLength);
    const rwTx = b._spanSlot(2, txBuf.ptr, txBytes);
    b._check(
      b.exports.bobcat_vara_hf_encode(this._ctxPtr, this._paramsBuf.ptr, rndPtr, roData, rwWs, rwTx),
      "bobcat_vara_hf_encode"
    );
  }

  combine(roundObj, rxSpec) {
    this._ensureAlive();
    const b = this._bobcat;
    const rndPtr = b._writeRound(roundObj);
    const rxPtr = b._writeRx(rxSpec);
    const rwWs = b._spanSlot(0, this.workspace.ptr, this.workspace.byteLength);
    b._check(
      b.exports.bobcat_vara_hf_combine(this._ctxPtr, this.statePtr, rndPtr, rxPtr, rwWs),
      "bobcat_vara_hf_combine"
    );
  }

  decode(outBuf, outBytes = outBuf.byteLength) {
    this._ensureAlive();
    if (outBuf && typeof outBuf._ensureAlive === "function") outBuf._ensureAlive();
    const b = this._bobcat;
    const rwWs = b._spanSlot(0, this.workspace.ptr, this.workspace.byteLength);
    const rwOut = b._spanSlot(1, outBuf.ptr, outBytes);
    const repPtr = b._softRepPtr;
    b._check(
      b.exports.bobcat_vara_hf_decode(this._ctxPtr, this.statePtr, rwWs, rwOut, repPtr),
      "bobcat_vara_hf_decode"
    );
    return packSoftResult(b._dv(), repPtr);
  }

  ack(trustedPayloadBuf, codedBuf, payloadBytes = trustedPayloadBuf.byteLength, codedBytes = codedBuf.byteLength) {
    this._ensureAlive();
    if (trustedPayloadBuf && typeof trustedPayloadBuf._ensureAlive === "function") trustedPayloadBuf._ensureAlive();
    if (codedBuf && typeof codedBuf._ensureAlive === "function") codedBuf._ensureAlive();
    const b = this._bobcat;
    const roPay = b._spanSlot(0, trustedPayloadBuf.ptr, payloadBytes);
    const rwWs = b._spanSlot(1, this.workspace.ptr, this.workspace.byteLength);
    const rwCod = b._spanSlot(2, codedBuf.ptr, codedBytes);
    b._check(
      b.exports.bobcat_vara_hf_ack(this._ctxPtr, this.statePtr, roPay, rwWs, rwCod),
      "bobcat_vara_hf_ack"
    );
  }

  dispose() {
    if (this.workspace) { this.workspace.free(); this.workspace = null; }
    if (this._stateStorage) { this._stateStorage.free(); this._stateStorage = null; }
    if (this._paramsBuf) { this._paramsBuf.free(); this._paramsBuf = null; }
    this.statePtr = 0;
  }
}

export class BobcatWasm {
  constructor(mod, instance) {
    this.module = mod;
    this.instance = instance;
    this.exports = instance.exports;
    this.memory = instance.exports.memory;
    if (typeof this.exports._initialize === "function") {
      this.exports._initialize();
    }

    this._cachedBuf = null;
    this._cachedDv = null;
    this._cachedU8 = null;

    // Permanent 4 KiB 64-byte-aligned scratch region for zero-alloc C struct passing
    this._scratch = this.allocAligned(4096);
    const base = this._scratch.ptr;
    this._ctxDefaultPtr = base + 0;      // 16 B
    this._ctxAdsbPtr = base + 64;        // 16 B (with BOBCAT_EXPERIMENTAL_ADSB)
    this._polPtr = base + 128;           // 40 B
    this._rxPtr = base + 192;            // 28 B
    this._paramsPtr = base + 256;        // up to 128 B
    this._roundPtr = base + 384;         // 28 B
    this._specPtr = base + 448;          // 16 B
    this._geomPtr = base + 512;          // 40 B
    this._sizeOutPtr = base + 576;       // 8 B
    this._hardRepPtr = base + 640;       // 64 B
    this._softRepPtr = base + 704;       // 64 B
    this._batchRepPtr = base + 768;      // 80 B
    this._evPtr = base + 896;            // 24 B
    this._verRepPtr = base + 960;        // 32 B
    this._spanBase = base + 1024;        // 16 x 8 B = 128 B
    this._candBase = base + 1280;        // 64 x 32 B = 2048 B

    this.abiVersion = this.exports.bobcat_abi_version() >>> 0;
    this.version = readCString(this.memory.buffer, this.exports.bobcat_version_string());
    this.detectedIsa = this.exports.bobcat_detected_isa() >>> 0;
    this.workspaceAlignment = this.exports.bobcat_workspace_alignment() >>> 0;

    this._check(
      this.exports.bobcat_context_init_abi(this._ctxDefaultPtr, BobcatIsa.AUTO, 0, BOBCAT_ABI_VERSION),
      "bobcat_context_init_abi(default)"
    );
    this._check(
      this.exports.bobcat_context_init_abi(this._ctxAdsbPtr, BobcatIsa.AUTO, BOBCAT_EXPERIMENTAL_ADSB, BOBCAT_ABI_VERSION),
      "bobcat_context_init_abi(adsb)"
    );
  }

  _dv() {
    const buf = this.memory.buffer;
    if (this._cachedBuf !== buf) {
      this._cachedBuf = buf;
      this._cachedDv = new DataView(buf);
      this._cachedU8 = new Uint8Array(buf);
    }
    return this._cachedDv;
  }

  _u8() {
    this._dv();
    return this._cachedU8;
  }

  statusString(code) {
    return readCString(this.memory.buffer, this.exports.bobcat_status_string(code | 0));
  }

  isaName(isa) {
    return readCString(this.memory.buffer, this.exports.bobcat_isa_name(isa >>> 0));
  }

  _check(code, op) {
    const c = code | 0;
    if (c !== BobcatStatus.OK) {
      throw new BobcatError(c, this.statusString(c), op);
    }
  }

  allocAligned(byteLength) {
    if (typeof byteLength !== "number" || !Number.isInteger(byteLength) || byteLength < 0 || byteLength > 0x7FFFFF00) {
      throw new RangeError(`Bobcat.allocAligned invalid byteLength: ${byteLength}`);
    }
    const len = Math.max(64, byteLength);
    const raw = this.exports.malloc((len + 64) >>> 0) >>> 0;
    if (raw === 0 || raw > 0xFFFFFFFF - 63) {
      if (raw !== 0) this.exports.free(raw);
      throw new Error(`Bobcat WASM malloc(${len + 64}) returned NULL or overflowed`);
    }
    const aligned = ((raw + 63) & ~63) >>> 0;
    this._u8().fill(0, aligned, aligned + len);
    return new BobcatBuffer(this, raw, aligned, len);
  }

  _spanSlot(slotIdx, ptr, byteLength) {
    const off = this._spanBase + (slotIdx << 3);
    const dv = this._dv();
    dv.setUint32(off + 0, ptr >>> 0, true);
    dv.setUint32(off + 4, byteLength >>> 0, true);
    return off;
  }

  _writePolicy(policy = {}, dstPtr = this._polPtr) {
    this._check(this.exports.bobcat_verify_policy_init(dstPtr), "bobcat_verify_policy_init");
    const dv = this._dv();
    if (policy.model !== undefined) dv.setUint32(dstPtr + 0, policy.model >>> 0, true);
    if (policy.tailMode !== undefined) dv.setUint32(dstPtr + 4, policy.tailMode >>> 0, true);
    if (policy.llrScaleQ16 !== undefined) dv.setUint32(dstPtr + 8, policy.llrScaleQ16 >>> 0, true);
    if (policy.esN0Q20 !== undefined) dv.setUint32(dstPtr + 12, policy.esN0Q20 >>> 0, true);
    if (policy.faBits !== undefined) dv.setUint32(dstPtr + 16, policy.faBits >>> 0, true);
    if (policy.oddsBits !== undefined) dv.setUint32(dstPtr + 20, policy.oddsBits >>> 0, true);
    if (policy.looks !== undefined) dv.setUint32(dstPtr + 24, policy.looks >>> 0, true);
    if (policy.requiredChecks !== undefined) dv.setUint32(dstPtr + 28, policy.requiredChecks >>> 0, true);
    if (policy.calibrationId !== undefined) dv.setUint32(dstPtr + 32, policy.calibrationId >>> 0, true);
    if (policy.logH0H1Q16 !== undefined) dv.setInt32(dstPtr + 36, policy.logH0H1Q16 | 0, true);
    return dstPtr;
  }

  _writeRx(rxSpec, dstPtr = this._rxPtr) {
    return this._writeRxWithPol(rxSpec, dstPtr, this._polPtr);
  }

  _writeRxWithPol(rxSpec, dstPtr, polScratchPtr) {
    if (!rxSpec || typeof rxSpec !== "object") {
      throw new TypeError("rxSpec must be an object");
    }
    if (rxSpec.dataBuf && typeof rxSpec.dataBuf._ensureAlive === "function") rxSpec.dataBuf._ensureAlive();
    if (rxSpec.refBuf && typeof rxSpec.refBuf._ensureAlive === "function") rxSpec.refBuf._ensureAlive();
    const polPtr = this._writePolicy(rxSpec.policy ?? {}, polScratchPtr);
    const dv = this._dv();
    const dataPtr = rxSpec.dataBuf ? rxSpec.dataBuf.ptr : (rxSpec.dataPtr >>> 0);
    const dataCount = rxSpec.count >>> 0;
    const dataWidth = (rxSpec.width ?? 16) >>> 0;
    const refPtr = rxSpec.refBuf ? rxSpec.refBuf.ptr : ((rxSpec.refPtr ?? 0) >>> 0);
    const refCount = (rxSpec.refCount ?? 0) >>> 0;
    const refWidth = refCount > 0 ? ((rxSpec.refWidth ?? 16) >>> 0) : 0;

    dv.setUint32(dstPtr + 0, polPtr, true);
    dv.setUint32(dstPtr + 4, dataPtr, true);
    dv.setUint32(dstPtr + 8, dataCount, true);
    dv.setUint32(dstPtr + 12, dataWidth, true);
    dv.setUint32(dstPtr + 16, refPtr, true);
    dv.setUint32(dstPtr + 20, refCount, true);
    dv.setUint32(dstPtr + 24, refWidth, true);
    return dstPtr;
  }

  _writeCodecParams(codec, p, dstPtr = this._paramsPtr) {
    zeroBytes(this._u8(), dstPtr, 64);
    const dv = this._dv();
    switch (codec) {
      case BobcatCodec.RS1B:
        dv.setUint32(dstPtr + 0, p.n >>> 0, true);
        dv.setUint32(dstPtr + 4, p.k >>> 0, true);
        dv.setUint32(dstPtr + 8, p.polynomial >>> 0, true);
        dv.setUint32(dstPtr + 12, (p.fcr ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 16, (p.prim ?? 1) >>> 0, true);
        dv.setUint32(dstPtr + 20, (p.basis ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 24, (p.softMode ?? 0) >>> 0, true);
        break;
      case BobcatCodec.GOLAY_SHORT:
        dv.setUint32(dstPtr + 0, p.profile >>> 0, true);
        dv.setUint32(dstPtr + 4, (p.algorithm ?? BobcatShortAlg.ML) >>> 0, true);
        dv.setUint32(dstPtr + 8, (p.uap ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 12, (p.flags ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 16, (p.copies ?? 0) >>> 0, true);
        dv.setBigUint64(dstPtr + 24, BigInt(p.cosetMask ?? 0n), true);
        break;
      case BobcatCodec.VITERBI_WAVA:
        dv.setUint32(dstPtr + 0, p.constraint >>> 0, true);
        dv.setUint32(dstPtr + 4, p.dataBits >>> 0, true);
        dv.setUint32(dstPtr + 8, p.g0 >>> 0, true);
        dv.setUint32(dstPtr + 12, p.g1 >>> 0, true);
        dv.setUint32(dstPtr + 16, (p.invert ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 20, p.termination >>> 0, true);
        dv.setBigUint64(dstPtr + 24, BigInt(p.puncture ?? 1n), true);
        dv.setUint32(dstPtr + 32, (p.period ?? 1) >>> 0, true);
        dv.setUint32(dstPtr + 36, (p.list ?? 1) >>> 0, true);
        dv.setUint32(dstPtr + 40, (p.profile ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 44, (p.interleave ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 48, (p.startState ?? 0) >>> 0, true);
        break;
      case BobcatCodec.MLSE:
        dv.setUint32(dstPtr + 0, p.lineCode >>> 0, true);
        dv.setUint32(dstPtr + 4, p.dataBits >>> 0, true);
        dv.setUint32(dstPtr + 8, p.m >>> 0, true);
        dv.setUint32(dstPtr + 12, (p.list ?? 1) >>> 0, true);
        dv.setUint32(dstPtr + 16, (p.lastLevel ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 20, (p.lastBit ?? 0) >>> 0, true);
        break;
      case BobcatCodec.OSD:
        dv.setUint32(dstPtr + 0, p.profile >>> 0, true);
        dv.setUint32(dstPtr + 4, p.order >>> 0, true);
        dv.setUint32(dstPtr + 8, (p.n ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 12, (p.k ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 16, (p.flags ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 20, (p.generatorPtr ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 24, (p.generatorBytes ?? 0) >>> 0, true);
        break;
      case BobcatCodec.LDPC_HF:
        dv.setUint32(dstPtr + 0, p.graph >>> 0, true);
        dv.setUint32(dstPtr + 4, (p.iterations ?? 25) >>> 0, true);
        dv.setUint32(dstPtr + 8, (p.order ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 12, (p.foldCrc ?? 0) >>> 0, true);
        break;
      case BobcatCodec.VARA_HF:
        dv.setUint32(dstPtr + 0, p.k >>> 0, true);
        dv.setUint32(dstPtr + 4, p.rate >>> 0, true);
        dv.setUint32(dstPtr + 8, (p.control ?? BobcatVaraControl.WAVA) >>> 0, true);
        dv.setUint32(dstPtr + 12, (p.session ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 16, (p.sequence ?? 0) >>> 0, true);
        break;
      case BobcatCodec.ADSB:
        dv.setUint32(dstPtr + 0, (p.flags ?? BOBCAT_EXPERIMENTAL_ADSB) >>> 0, true);
        dv.setUint32(dstPtr + 4, (p.knownAddress ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 8, (p.trackConfirmed ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 12, (p.burstStart ?? BOBCAT_NO_INDEX) >>> 0, true);
        dv.setUint32(dstPtr + 16, (p.burstBits ?? 0) >>> 0, true);
        break;
      case BobcatCodec.BLE:
        dv.setUint32(dstPtr + 0, p.spreading >>> 0, true);
        dv.setUint32(dstPtr + 4, p.pduBits >>> 0, true);
        dv.setUint32(dstPtr + 8, p.accessAddress >>> 0, true);
        dv.setUint32(dstPtr + 12, p.crcInit >>> 0, true);
        dv.setUint32(dstPtr + 16, p.channel >>> 0, true);
        dv.setUint32(dstPtr + 20, (p.list ?? 1) >>> 0, true);
        break;
      case BobcatCodec.RFID: {
        dv.setUint32(dstPtr + 0, p.profile >>> 0, true);
        const ln = p.line ?? {};
        dv.setUint32(dstPtr + 4, (ln.lineCode ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 8, (ln.dataBits ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 12, (ln.m ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 16, (ln.list ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 20, (ln.lastLevel ?? 0) >>> 0, true);
        dv.setUint32(dstPtr + 24, (ln.lastBit ?? 0) >>> 0, true);
        break;
      }
      default:
        throw new RangeError(`Unsupported Bobcat codec id: ${codec}`);
    }
    return dstPtr;
  }

  _writeRound(rnd, dstPtr = this._roundPtr) {
    const dv = this._dv();
    dv.setUint32(dstPtr + 0, (rnd.kind ?? 0) >>> 0, true);
    dv.setUint32(dstPtr + 4, (rnd.rv ?? 0) >>> 0, true);
    dv.setUint32(dstPtr + 8, (rnd.repeat ?? 0) >>> 0, true);
    dv.setUint32(dstPtr + 12, (rnd.session ?? 0) >>> 0, true);
    dv.setUint32(dstPtr + 16, (rnd.sequence ?? 0) >>> 0, true);
    dv.setUint32(dstPtr + 20, (rnd.k ?? 0) >>> 0, true);
    dv.setUint32(dstPtr + 24, (rnd.rate ?? 0) >>> 0, true);
    return dstPtr;
  }

  quantize(sigma2Q20, samplesQ12Buf, width, outLlrsBuf, sampleBytes = samplesQ12Buf.byteLength, outBytes = outLlrsBuf.byteLength) {
    const dv = this._dv();
    dv.setUint32(this._paramsPtr, sigma2Q20 >>> 0, true);
    const roS = this._spanSlot(0, samplesQ12Buf.ptr, sampleBytes);
    const rwL = this._spanSlot(1, outLlrsBuf.ptr, outBytes);
    this._check(
      this.exports.bobcat_quantize(this._ctxDefaultPtr, this._paramsPtr, roS, width >>> 0, rwL),
      "bobcat_quantize"
    );
  }

  llrAccumulate(accumI16Buf, frameI8Buf, glareMaskU8Buf, len, confidenceWeight) {
    this._check(
      this.exports.bobcat_llr_accumulate(
        this._ctxDefaultPtr,
        accumI16Buf.ptr,
        frameI8Buf.ptr,
        glareMaskU8Buf ? glareMaskU8Buf.ptr : 0,
        len >>> 0,
        confidenceWeight & 0xffff
      ),
      "bobcat_llr_accumulate"
    );
  }

  llrFinalizeI8(accumI16Buf, outI8Buf, len) {
    this._check(
      this.exports.bobcat_llr_finalize_i8(this._ctxDefaultPtr, accumI16Buf.ptr, outI8Buf.ptr, len >>> 0),
      "bobcat_llr_finalize_i8"
    );
  }

  verify(policyObj, evidenceObj, candidates, workspaceBuf) {
    if (candidates.length > BOBCAT_MAX_CANDIDATES) {
      throw new RangeError(`Too many candidates: ${candidates.length}`);
    }
    const polPtr = this._writePolicy(policyObj, this._polPtr);
    const dv = this._dv();
    zeroBytes(this._u8(), this._evPtr, 24);
    dv.setUint32(this._evPtr + 0, (evidenceObj.flags ?? 0) >>> 0, true);
    dv.setBigInt64(this._evPtr + 8, BigInt(evidenceObj.omittedHi ?? BOBCAT_LOG_ZERO), true);
    dv.setBigInt64(this._evPtr + 16, BigInt(evidenceObj.referenceLo ?? 0n), true);

    for (let i = 0; i < candidates.length; i++) {
      const c = candidates[i];
      const off = this._candBase + i * 32;
      dv.setBigInt64(off + 0, BigInt(c.logMassLo), true);
      dv.setBigInt64(off + 8, BigInt(c.logMassHi), true);
      dv.setUint32(off + 16, (c.index ?? i) >>> 0, true);
      dv.setUint32(off + 20, (c.checked ?? 0) >>> 0, true);
      dv.setUint32(off + 24, (c.failed ?? 0) >>> 0, true);
      dv.setUint32(off + 28, (c.residualRank ?? 0) >>> 0, true);
    }

    const rwWs = this._spanSlot(0, workspaceBuf.ptr, workspaceBuf.byteLength);
    this._check(
      this.exports.bobcat_verify(
        this._ctxDefaultPtr,
        polPtr,
        this._evPtr,
        this._candBase,
        candidates.length,
        rwWs,
        this._verRepPtr
      ),
      "bobcat_verify"
    );
    return packVerifyResult(this._dv(), this._verRepPtr);
  }

  createPlan(codec, params, batch = 1, flags = 0) {
    const pPtr = this._writeCodecParams(codec, params, this._paramsPtr);
    const dv = this._dv();
    dv.setUint32(this._specPtr + 0, codec >>> 0, true);
    dv.setUint32(this._specPtr + 4, flags >>> 0, true);
    dv.setUint32(this._specPtr + 8, batch >>> 0, true);
    dv.setUint32(this._specPtr + 12, pPtr, true);

    this._check(this.exports.bobcat_plan_storage_bytes(this._specPtr, this._sizeOutPtr), "bobcat_plan_storage_bytes");
    const planBytes = this._dv().getUint32(this._sizeOutPtr, true);
    const planStorage = this.allocAligned(Math.max(64, planBytes));
    const rwPlan = this._spanSlot(0, planStorage.ptr, planStorage.byteLength);
    const ctxPtr = codec === BobcatCodec.ADSB ? this._ctxAdsbPtr : this._ctxDefaultPtr;

    try {
      this._check(
        this.exports.bobcat_plan_init(ctxPtr, this._specPtr, rwPlan, this._sizeOutPtr),
        "bobcat_plan_init"
      );
      const planPtr = this._dv().getUint32(this._sizeOutPtr, true);
      this._check(this.exports.bobcat_plan_geometry(planPtr, this._geomPtr), "bobcat_plan_geometry");
      const gdv = this._dv();
      const gOff = this._geomPtr;
      const geometry = {
        codec: gdv.getUint32(gOff + 0, true),
        minLooks: gdv.getUint32(gOff + 4, true),
        mandatoryChecks: gdv.getUint32(gOff + 8, true),
        maxBatch: gdv.getUint32(gOff + 12, true),
        dataBits: gdv.getUint32(gOff + 16, true),
        wireBits: gdv.getUint32(gOff + 20, true),
        dataBytes: gdv.getUint32(gOff + 24, true),
        wireBytes: gdv.getUint32(gOff + 28, true),
        workspaceBytes: gdv.getUint32(gOff + 32, true),
        planBytes: gdv.getUint32(gOff + 36, true),
      };
      return new BobcatPlan(this, planStorage, planPtr, geometry, batch);
    } catch (err) {
      planStorage.free();
      throw err;
    }
  }

  shortDecodeBatch(params, rxSpec, looks, workspaceBuf, outDataBuf, outDataBytes = outDataBuf.byteLength, lookReportsBuf = null) {
    const pPtr = this._writeCodecParams(BobcatCodec.GOLAY_SHORT, params, this._paramsPtr);
    const rxPtr = this._writeRx(rxSpec, this._rxPtr);
    const rwWs = this._spanSlot(0, workspaceBuf.ptr, workspaceBuf.byteLength);
    const rwOut = this._spanSlot(1, outDataBuf.ptr, outDataBytes);
    const lookPtr = lookReportsBuf ? lookReportsBuf.ptr : 0;
    const lookCnt = lookReportsBuf ? (looks >>> 0) : 0;
    this._check(
      this.exports.bobcat_short_decode_batch(
        this._ctxDefaultPtr,
        pPtr,
        rxPtr,
        looks >>> 0,
        rwWs,
        rwOut,
        this._batchRepPtr,
        lookPtr,
        lookCnt
      ),
      "bobcat_short_decode_batch"
    );
    return packShortBatchResult(this._dv(), this._batchRepPtr);
  }

  varaHfQrn(qrnParams, residualsQ12Buf, matchedQ12Buf, varianceQ24Buf, llrsQ8Buf) {
    const dv = this._dv();
    const pPtr = this._paramsPtr;
    dv.setUint32(pPtr + 0, qrnParams.symbols >>> 0, true);
    dv.setUint32(pPtr + 4, qrnParams.tones >>> 0, true);
    dv.setUint32(pPtr + 8, qrnParams.pilots >>> 0, true);
    dv.setUint32(pPtr + 12, qrnParams.floorQ24 >>> 0, true);
    dv.setUint32(pPtr + 16, qrnParams.nominalQ24 >>> 0, true);

    const roRes = this._spanSlot(0, residualsQ12Buf.ptr, residualsQ12Buf.byteLength);
    const roMat = this._spanSlot(1, matchedQ12Buf.ptr, matchedQ12Buf.byteLength);
    const rwVar = this._spanSlot(2, varianceQ24Buf.ptr, varianceQ24Buf.byteLength);
    const rwLlr = this._spanSlot(3, llrsQ8Buf.ptr, llrsQ8Buf.byteLength);
    this._check(
      this.exports.bobcat_vara_hf_qrn(this._ctxDefaultPtr, pPtr, roRes, roMat, rwVar, rwLlr),
      "bobcat_vara_hf_qrn"
    );
  }

  varaHfControlEncode(varaParams, roundObj, workspaceBuf, codedBuf, codedBytes = codedBuf.byteLength) {
    const pPtr = this._writeCodecParams(BobcatCodec.VARA_HF, varaParams, this._paramsPtr);
    const rndPtr = this._writeRound(roundObj, this._roundPtr);
    const rwWs = this._spanSlot(0, workspaceBuf.ptr, workspaceBuf.byteLength);
    const rwCod = this._spanSlot(1, codedBuf.ptr, codedBytes);
    this._check(
      this.exports.bobcat_vara_hf_control_encode(this._ctxDefaultPtr, pPtr, rndPtr, rwWs, rwCod),
      "bobcat_vara_hf_control_encode"
    );
  }

  varaHfControlDecode(varaParams, rxSpec, workspaceBuf) {
    const pPtr = this._writeCodecParams(BobcatCodec.VARA_HF, varaParams, this._paramsPtr);
    const rxPtr = this._writeRx(rxSpec, this._rxPtr);
    const rwWs = this._spanSlot(0, workspaceBuf.ptr, workspaceBuf.byteLength);
    zeroBytes(this._u8(), this._roundPtr, 28);
    this._check(
      this.exports.bobcat_vara_hf_control_decode(this._ctxDefaultPtr, pPtr, rxPtr, rwWs, this._roundPtr, this._softRepPtr),
      "bobcat_vara_hf_control_decode"
    );
    const dv = this._dv();
    const rOff = this._roundPtr;
    return {
      round: {
        kind: dv.getUint32(rOff + 0, true),
        rv: dv.getUint32(rOff + 4, true),
        repeat: dv.getUint32(rOff + 8, true),
        session: dv.getUint32(rOff + 12, true),
        sequence: dv.getUint32(rOff + 16, true),
        k: dv.getUint32(rOff + 20, true),
        rate: dv.getUint32(rOff + 24, true),
      },
      report: packSoftResult(dv, this._softRepPtr),
    };
  }

  createVaraSession(varaParams, policyObj = { faBits: 24, oddsBits: 20, looks: 12 }) {
    let paramsBuf = null;
    let stateStorage = null;
    let workspace = null;
    try {
      paramsBuf = this.allocAligned(64);
      this._writeCodecParams(BobcatCodec.VARA_HF, varaParams, paramsBuf.ptr);

      this._check(this.exports.bobcat_vara_hf_workspace_bytes(paramsBuf.ptr, this._sizeOutPtr), "bobcat_vara_hf_workspace_bytes");
      const wsBytes = this._dv().getUint32(this._sizeOutPtr, true);
      this._check(this.exports.bobcat_vara_hf_state_bytes(paramsBuf.ptr, this._sizeOutPtr), "bobcat_vara_hf_state_bytes");
      const stBytes = this._dv().getUint32(this._sizeOutPtr, true);

      stateStorage = this.allocAligned(Math.max(64, stBytes));
      workspace = this.allocAligned(Math.max(64, wsBytes));
      const polPtr = this._writePolicy(policyObj, this._polPtr);
      const rwSt = this._spanSlot(0, stateStorage.ptr, stateStorage.byteLength);

      this._check(
        this.exports.bobcat_vara_hf_init(this._ctxDefaultPtr, paramsBuf.ptr, polPtr, rwSt, this._sizeOutPtr),
        "bobcat_vara_hf_init"
      );
      const statePtr = this._dv().getUint32(this._sizeOutPtr, true);
      return new BobcatVaraSession(this, this._ctxDefaultPtr, paramsBuf, stateStorage, statePtr, workspace);
    } catch (err) {
      if (workspace) workspace.free();
      if (stateStorage) stateStorage.free();
      if (paramsBuf) paramsBuf.free();
      throw err;
    }
  }
}

export async function loadBobcatWasm(source) {
  let mod;
  if (source instanceof WebAssembly.Module) {
    mod = source;
  } else if (source instanceof ArrayBuffer || ArrayBuffer.isView(source)) {
    mod = await WebAssembly.compile(source);
  } else if (typeof Response !== "undefined" && source instanceof Response) {
    if (!source.ok) {
      throw new Error(`loadBobcatWasm HTTP ${source.status} ${source.statusText}`);
    }
    mod = await WebAssembly.compileStreaming(source);
  } else {
    throw new TypeError("loadBobcatWasm expects a WebAssembly.Module, BufferSource, or Response");
  }
  const instance = await WebAssembly.instantiate(mod, {});
  return new BobcatWasm(mod, instance);
}

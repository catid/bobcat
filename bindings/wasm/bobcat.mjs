/**
 * Zero-copy WebAssembly ESM bindings for Bobcat 2.0.0:
 *   - Primary `loadBobcatWasm` (`BobcatFecWasm`): `BOBCAT_2.0` 26-symbol arbitrary-(n, k) Bit-FEC & Layer-2 API.
 *   - Companion `loadBobcatSoftDecisionWasm` (`BobcatSoftDecisionWasm` / `softDecision`):
 *     `BOBCAT_2.0` 67-symbol classical standards codec suite.
 *
 * Compatible with Browser, Web Worker, Cloudflare Worker, Deno, Bun, and Node V8.
 * Zero host imports in `.wasm` binaries, zero SharedArrayBuffer requirement, zero native C++ hot-path allocations.
 */

export const BOBCAT_ABI_VERSION = 0x00020000;
export const BOBCAT_WORKSPACE_ALIGN = 64;
export const BOBCAT_MAX_N_BITS = 65536;
export const BOBCAT_DEFAULT_VERIFY_CALLS = 64;
export const BOBCAT_SIP40_TAG_BITS = 40;
export const BOBCAT_SIP40_KEY_BYTES = 16;
export const BOBCAT_MAX_WORDS = 4096;
export const BOBCAT_MAX_SHORT_BATCH_LOOKS = 1048576;
export const BOBCAT_MAX_CANDIDATES = 64;
export const BOBCAT_MAX_OBSERVATIONS = 65536;
export const BOBCAT_NO_INDEX = 0xffffffff;
export const BOBCAT_EXPERIMENTAL_ADSB = 0x00000001;
export const BOBCAT_LOG_ZERO = -9223372036854775808n;
export const BOBCAT_QR_MAX_DATA_BYTES = 2956;
export const BOBCAT_QR_MAX_WORKSPACE_BYTES = 720896;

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
  ERR_BUDGET_EXHAUSTED: -18,
});

export const BobcatEffort = Object.freeze({
  ULTRA_FAST: 0,
  FAST: 1,
  BALANCED: 2,
  DEEP: 3,
});

export const BobcatDecodeFlag = Object.freeze({
  LOW_RAM_32K: 1,
  ALLOW_UNVERIFIED: 2,
  GREEDY_ONLY: 4,
});

export const BobcatDiagFlag = Object.freeze({
  VERIFIED: 1,
  UNVERIFIED_BEST: 2,
  LOW_RAM_32K: 4,
  BUDGET_HIT: 8,
});

export function packedBytes(bits) {
  const b = assertSafeU32(bits, "bits", 0, 0x3fffffff);
  return ((b + 7) >>> 3) >>> 0;
}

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
  TPC: 11,
  QR_MODEL2: 12,
});

export const BobcatVerifyModel = Object.freeze({
  SIGN: 1,
  REFERENCE: 2,
});

export const BobcatTailMode = Object.freeze({
  ANALYTIC: 1,
  CELL: 2,
});

export const BobcatResultKind = Object.freeze({
  ORIGINAL_VALID: 1,
  ALGEBRAIC_CORRECTED: 2,
  SOFT_ML_CONFIRMED: 3,
  SOFT_LIST_CONFIRMED: 4,
  ERASURE_RECOVERED: 5,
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

export const BobcatTpcProfile = Object.freeze({
  P128X128: 1,
  P128X128_CRC32C: 2,
  P256X256: 3,
  P256X256_CRC32C: 4,
});

export const BobcatQrEcLevel = Object.freeze({
  L: 0,
  M: 1,
  Q: 2,
  H: 3,
});

export const BobcatQrInputKind = Object.freeze({
  CODEWORD_LLRS: 0,
  GRID_LLRS: 1,
});

export const BobcatQrFlag = Object.freeze({
  AUTO_FORMAT: 1,
});

export function decodedBytes(geom) {
  if (!geom || typeof geom !== "object") {
    throw new TypeError("geom must be a BobcatGeometry object");
  }
  return (geom.codec === BobcatCodec.RS1B || geom.codec === BobcatCodec.ADSB)
    ? geom.wireBytes
    : geom.dataBytes;
}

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

function assertSafeInt(val, label, min, max) {
  if (typeof val !== "number" || !Number.isSafeInteger(val) || val < min || val > max) {
    throw new RangeError(`Bobcat invalid ${label}: ${val} (expected integer in [${min}, ${max}])`);
  }
  return val;
}

function assertSafeU32(val, label, min = 0, max = 0xffffffff) {
  return assertSafeInt(val, label, min, max);
}

function assertSafeU16(val, label) {
  return assertSafeInt(val, label, 0, 0xffff);
}

function assertSafeI32(val, label) {
  return assertSafeInt(val, label, -0x80000000, 0x7fffffff);
}

function assertSafeU64BigInt(val, label) {
  let b;
  if (typeof val === "bigint") {
    b = val;
  } else if (typeof val === "number") {
    if (!Number.isSafeInteger(val) || val < 0) {
      throw new RangeError(`Bobcat invalid ${label}: ${val}`);
    }
    b = BigInt(val);
  } else {
    throw new TypeError(`Bobcat invalid ${label}: expected number or bigint`);
  }
  if (b < 0n || b > 0xffffffffffffffffn) {
    throw new RangeError(`Bobcat ${label} out of u64 range: ${b}`);
  }
  return b;
}

function assertSafeI64BigInt(val, label) {
  let b;
  if (typeof val === "bigint") {
    b = val;
  } else if (typeof val === "number") {
    if (!Number.isSafeInteger(val)) {
      throw new RangeError(`Bobcat invalid ${label}: ${val}`);
    }
    b = BigInt(val);
  } else {
    throw new TypeError(`Bobcat invalid ${label}: expected number or bigint`);
  }
  if (b < -0x8000000000000000n || b > 0x7fffffffffffffffn) {
    throw new RangeError(`Bobcat ${label} out of i64 range: ${b}`);
  }
  return b;
}

export class BobcatError extends Error {
  constructor(code, message, op, diag = null) {
    super(`Bobcat ${op} failed (${code}): ${message}`);
    this.name = "BobcatError";
    this.code = code;
    this.op = op;
    this.fecDiag = diag && !Array.isArray(diag) && typeof diag.verifyCalls === "number" ? diag : null;
    this.softDiag = diag && !Array.isArray(diag) && !this.fecDiag ? diag : null;
    this.hardDiag = Array.isArray(diag) ? diag : null;
    this.diag = diag;
    this.verify = this.softDiag ? this.softDiag.verify : null;
  }
}

/**
 * 64-byte aligned zero-copy slice inside WebAssembly linear memory.
 * Preserves exact requested logical `byteLength` while allocating >= 64 B internally.
 */
export class BobcatBuffer {
  constructor(bobcat, rawPtr, alignedPtr, logicalByteLength, allocByteLength) {
    this._bobcat = bobcat;
    this._rawPtr = rawPtr >>> 0;
    this.ptr = alignedPtr >>> 0;
    this.byteLength = logicalByteLength >>> 0;
    this._allocByteLength = allocByteLength >>> 0;
    this._buf = null;
    this._u8 = null;
    this._i8 = null;
    this._i16 = null;
    this._u16 = null;
    this._i32 = null;
    this._u32 = null;
  }

  _ensureAlive() {
    if (this._rawPtr === 0 || !this._bobcat || this._bobcat._disposed) {
      throw new Error("BobcatBuffer has been freed or parent Bobcat instance disposed");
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
    if (this._bobcat?._activeVerifyFn && this._bobcat._busy) {
      throw new Error("cannot free a buffer during verification");
    }
    if (this._rawPtr !== 0) {
      if (this._bobcat && !this._bobcat._disposed) {
        this._bobcat.exports.free(this._rawPtr);
      }
      this._rawPtr = 0;
      this.ptr = 0;
      this.byteLength = 0;
      this._allocByteLength = 0;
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

export function packFecDiag(dv, off) {
  return {
    verifyCalls: dv.getUint32(off + 0, true),
    subblocks: dv.getUint32(off + 4, true),
    subblocksVerified: dv.getUint32(off + 8, true),
    effortUsed: dv.getUint32(off + 12, true),
    isaUsed: dv.getUint32(off + 16, true),
    flagsOut: dv.getUint32(off + 20, true),
  };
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
    this._busy = false;
    try {
      this.workspace = bobcat.allocAligned(geometry.workspaceBytes);
      this._repBuf = bobcat.allocAligned(this.batch * 64);
      this._rxBuf = bobcat.allocAligned(this.batch * (28 + 40));
    } catch (err) {
      if (this._rxBuf) this._rxBuf.free();
      if (this._repBuf) this._repBuf.free();
      if (this.workspace) this.workspace.free();
      throw err;
    }
  }

  _ensureAlive() {
    if (this.ptr === 0 || !this._bobcat || this._bobcat._disposed) {
      throw new Error("BobcatPlan has been disposed");
    }
    if (this._busy) {
      throw new Error("BobcatPlan workspace is already in active use (reentrant call prohibited)");
    }
  }

  encode(dataBuf, codedBuf, dataBytes = dataBuf?.byteLength, codedBytes = codedBuf?.byteLength) {
    this._ensureAlive();
    this._busy = true;
    try {
      const b = this._bobcat;
      b._requireBuf(dataBuf, dataBytes, "BobcatPlan.encode dataBuf");
      b._requireBuf(codedBuf, codedBytes, "BobcatPlan.encode codedBuf");
      const roData = b._spanSlot(0, dataBuf.ptr, dataBytes);
      const rwWs = b._spanSlot(1, this.workspace.ptr, this.workspace._allocByteLength);
      const rwCod = b._spanSlot(2, codedBuf.ptr, codedBytes);
      b._check(b.exports.bobcat_plan_encode(this.ptr, roData, rwWs, rwCod), "bobcat_plan_encode");
    } finally {
      this._busy = false;
    }
  }

  decode(
    receivedBuf,
    decodedBuf,
    erasedBuf = null,
    receivedBytes = receivedBuf?.byteLength,
    decodedBytes = decodedBuf?.byteLength
  ) {
    this._ensureAlive();
    this._busy = true;
    try {
      const b = this._bobcat;
      b._requireBuf(receivedBuf, receivedBytes, "BobcatPlan.decode receivedBuf");
      b._requireBuf(decodedBuf, decodedBytes, "BobcatPlan.decode decodedBuf");
      let roEr;
      if (erasedBuf !== null && erasedBuf !== undefined) {
        b._requireBuf(erasedBuf, erasedBuf.byteLength, "BobcatPlan.decode erasedBuf");
        roEr = b._spanSlot(1, erasedBuf.ptr, erasedBuf.byteLength);
      } else {
        roEr = b._spanSlot(1, 0, 0);
      }
      const roRx = b._spanSlot(0, receivedBuf.ptr, receivedBytes);
      const rwWs = b._spanSlot(2, this.workspace.ptr, this.workspace._allocByteLength);
      const rwDec = b._spanSlot(3, decodedBuf.ptr, decodedBytes);
      const st = b.exports.bobcat_plan_decode(this.ptr, roRx, roEr, rwWs, rwDec, this._repBuf.ptr, this.batch);
      b._check(st, "bobcat_plan_decode", this.workspace);
      const dv = b._dv();
      const out = new Array(this.batch);
      for (let i = 0; i < this.batch; i++) out[i] = packHardResult(dv, this._repBuf.ptr + i * 20);
      return out;
    } finally {
      this._busy = false;
    }
  }

  decodeSoft(rxSpec, decodedBuf, auxBuf = null, decodedBytes = decodedBuf?.byteLength) {
    this._ensureAlive();
    this._busy = true;
    try {
      const b = this._bobcat;
    b._requireBuf(decodedBuf, decodedBytes, "BobcatPlan.decodeSoft decodedBuf");
    let roAux;
    if (auxBuf !== null && auxBuf !== undefined) {
      b._requireBuf(auxBuf, auxBuf.byteLength, "BobcatPlan.decodeSoft auxBuf");
      roAux = b._spanSlot(0, auxBuf.ptr, auxBuf.byteLength);
    } else {
      roAux = b._spanSlot(0, 0, 0);
    }

    const rxBase = this._rxBuf.ptr;
    const polBase = rxBase + this.batch * 28;
    if (Array.isArray(rxSpec)) {
      if (rxSpec.length !== this.batch) {
        throw new RangeError(`BobcatPlan.decodeSoft expected ${this.batch} rxSpec items, got ${rxSpec.length}`);
      }
      for (let i = 0; i < this.batch; i++) {
        b._writeRxWithPol(rxSpec[i], rxBase + i * 28, polBase + i * 40, false);
      }
    } else if (this.batch > 1) {
      if (!rxSpec || typeof rxSpec !== "object") {
        throw new TypeError("BobcatPlan.decodeSoft requires an rxSpec object or array");
      }
      const totalCount = assertSafeU32(rxSpec.count, "rxSpec.count", 0, 0x3fffffff);
      if (totalCount % this.batch !== 0) {
        throw new RangeError(`Aggregate rxSpec.count (${totalCount}) is not divisible by batch (${this.batch})`);
      }
      const width = assertSafeU32(rxSpec.width ?? 16, "rxSpec.width");
      if (width !== 8 && width !== 16) {
        throw new RangeError(`Invalid rxSpec.width: ${width}`);
      }
      const elemBytes = width === 8 ? 1 : 2;
      const totalBytes = totalCount * elemBytes;
      let baseDataPtr;
      if (rxSpec.dataBuf !== null && rxSpec.dataBuf !== undefined) {
        b._requireBuf(rxSpec.dataBuf, totalBytes, "BobcatPlan.decodeSoft rxSpec.dataBuf");
        baseDataPtr = rxSpec.dataBuf.ptr;
      } else {
        baseDataPtr = b._validateRawSpan(rxSpec.dataPtr, totalBytes, "rxSpec.dataPtr");
      }
      const perWordCount = (totalCount / this.batch) >>> 0;
      for (let i = 0; i < this.batch; i++) {
        b._writeRxWithPol(
          {
            ...rxSpec,
            dataBuf: null,
            dataPtr: baseDataPtr + i * perWordCount * elemBytes,
            count: perWordCount,
            width,
          },
          rxBase + i * 28,
          polBase + i * 40,
          false
        );
      }
    } else {
      b._writeRxWithPol(rxSpec, rxBase, polBase, false);
    }

    const rwWs = b._spanSlot(1, this.workspace.ptr, this.workspace._allocByteLength);
    const rwDec = b._spanSlot(2, decodedBuf.ptr, decodedBytes);
    const st = b.exports.bobcat_plan_decode_soft(this.ptr, rxBase, roAux, rwWs, rwDec, this._repBuf.ptr, this.batch);
    b._check(st, "bobcat_plan_decode_soft", this.workspace);
    const dv = b._dv();
    const out = new Array(this.batch);
    for (let i = 0; i < this.batch; i++) out[i] = packSoftResult(dv, this._repBuf.ptr + i * 64);
    return out;
    } finally {
      this._busy = false;
    }
  }

  dispose() {
    if (this._busy) {
      throw new Error("Cannot dispose BobcatPlan while an operation is in progress");
    }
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
    this._busy = false;
  }

  _ensureAlive() {
    if (this.statePtr === 0 || !this._bobcat || this._bobcat._disposed) {
      throw new Error("BobcatVaraSession has been disposed");
    }
    if (this._busy) {
      throw new Error("BobcatVaraSession workspace is already in active use (reentrant call prohibited)");
    }
  }

  encode(roundObj, dataBuf, txBuf, dataBytes = dataBuf?.byteLength, txBytes = txBuf?.byteLength) {
    this._ensureAlive();
    this._busy = true;
    try {
      const b = this._bobcat;
      b._requireBuf(dataBuf, dataBytes, "BobcatVaraSession.encode dataBuf");
      b._requireBuf(txBuf, txBytes, "BobcatVaraSession.encode txBuf");
      const rndPtr = b._writeRound(roundObj);
      const roData = b._spanSlot(0, dataBuf.ptr, dataBytes);
      const rwWs = b._spanSlot(1, this.workspace.ptr, this.workspace._allocByteLength);
      const rwTx = b._spanSlot(2, txBuf.ptr, txBytes);
      b._check(
        b.exports.bobcat_vara_hf_encode(this._ctxPtr, this._paramsBuf.ptr, rndPtr, roData, rwWs, rwTx),
        "bobcat_vara_hf_encode"
      );
    } finally {
      this._busy = false;
    }
  }

  combine(roundObj, rxSpec) {
    this._ensureAlive();
    this._busy = true;
    try {
      const b = this._bobcat;
      const rndPtr = b._writeRound(roundObj);
      const rxPtr = b._writeRxWithPol(rxSpec, b._rxPtr, b._polPtr, true);
      const rwWs = b._spanSlot(0, this.workspace.ptr, this.workspace._allocByteLength);
      b._check(
        b.exports.bobcat_vara_hf_combine(this._ctxPtr, this.statePtr, rndPtr, rxPtr, rwWs),
        "bobcat_vara_hf_combine"
      );
    } finally {
      this._busy = false;
    }
  }

  decode(outBuf, outBytes = outBuf?.byteLength) {
    this._ensureAlive();
    this._busy = true;
    try {
      const b = this._bobcat;
      b._requireBuf(outBuf, outBytes, "BobcatVaraSession.decode outBuf");
      const rwWs = b._spanSlot(0, this.workspace.ptr, this.workspace._allocByteLength);
      const rwOut = b._spanSlot(1, outBuf.ptr, outBytes);
      const repPtr = b._softRepPtr;
      b._check(
        b.exports.bobcat_vara_hf_decode(this._ctxPtr, this.statePtr, rwWs, rwOut, repPtr),
        "bobcat_vara_hf_decode",
        this.workspace
      );
      return packSoftResult(b._dv(), repPtr);
    } finally {
      this._busy = false;
    }
  }

  ack(trustedPayloadBuf, codedBuf, payloadBytes = trustedPayloadBuf?.byteLength, codedBytes = codedBuf?.byteLength) {
    this._ensureAlive();
    this._busy = true;
    try {
      const b = this._bobcat;
      b._requireBuf(trustedPayloadBuf, payloadBytes, "BobcatVaraSession.ack trustedPayloadBuf");
      b._requireBuf(codedBuf, codedBytes, "BobcatVaraSession.ack codedBuf");
      const roPay = b._spanSlot(0, trustedPayloadBuf.ptr, payloadBytes);
      const rwWs = b._spanSlot(1, this.workspace.ptr, this.workspace._allocByteLength);
      const rwCod = b._spanSlot(2, codedBuf.ptr, codedBytes);
      b._check(
        b.exports.bobcat_vara_hf_ack(this._ctxPtr, this.statePtr, roPay, rwWs, rwCod),
        "bobcat_vara_hf_ack"
      );
    } finally {
      this._busy = false;
    }
  }

  dispose() {
    if (this._busy) {
      throw new Error("Cannot dispose BobcatVaraSession while an operation is in progress");
    }
    if (this.workspace) { this.workspace.free(); this.workspace = null; }
    if (this._stateStorage) { this._stateStorage.free(); this._stateStorage = null; }
    if (this._paramsBuf) { this._paramsBuf.free(); this._paramsBuf = null; }
    this.statePtr = 0;
  }
}

export class BobcatSoftDecisionWasm {
  constructor(mod, instance) {
    this.module = mod;
    this.instance = instance;
    this.exports = instance.exports;
    this.memory = instance.exports.memory;
    this._disposed = false;
    if (typeof this.exports._initialize === "function") {
      this.exports._initialize();
    }

    this._cachedBuf = null;
    this._cachedDv = null;
    this._cachedU8 = null;

    // Permanent 4 KiB 64-byte-aligned scratch region for C struct passing
    this._scratch = this.allocAligned(4096);
    const base = this._scratch.ptr;
    this._ctxDefaultPtr = base + 0;      // 16 B ( through +63 )
    this._ctxAdsbPtr = base + 64;        // 16 B (with BOBCAT_EXPERIMENTAL_ADSB)
    this._polPtr = base + 128;           // 40 B
    this._rxPtr = base + 192;            // 28 B
    this._paramsPtr = base + 256;        // up to 128 B
    this._roundPtr = base + 384;         // 28 B
    this._specPtr = base + 448;          // 16 B
    this._geomPtr = base + 512;          // up to 64 B (bobcat_geometry_t 40 B / qr_model2_geometry_t 56 B)
    this._sizeOutPtr = base + 576;       // 8 B
    this._hardRepPtr = base + 640;       // 64 B
    this._softRepPtr = base + 704;       // 64 B
    this._batchRepPtr = base + 768;      // 80 B
    this._evPtr = base + 896;            // 24 B
    this._verRepPtr = base + 960;        // 32 B
    this._spanBase = base + 1024;        // 16 x 8 B = 128 B
    this._candBase = base + 1280;        // 64 x 32 B = 2048 B

    const fnAbi = this.exports.bobcat_sd_abi_version;
    const fnVer = this.exports.bobcat_sd_version_string;
    const fnDet = this.exports.bobcat_sd_detected_isa;
    const fnAlign = this.exports.bobcat_sd_workspace_alignment;
    this._fnStatusStr = this.exports.bobcat_sd_status_string;
    this._fnIsaName = this.exports.bobcat_sd_isa_name;

    this.abiVersion = fnAbi() >>> 0;
    if (this.abiVersion !== BOBCAT_ABI_VERSION) {
      this.dispose();
      throw new BobcatError(BobcatStatus.ERR_ABI_MISMATCH, "Standards ABI mismatch", "bobcat_sd_abi_version");
    }
    this.version = readCString(this.memory.buffer, fnVer());
    this.detectedIsa = fnDet() >>> 0;
    this.workspaceAlignment = fnAlign() >>> 0;

    try {
      this._check(
        this.exports.bobcat_context_init_abi(this._ctxDefaultPtr, BobcatIsa.AUTO, 0, BOBCAT_ABI_VERSION),
        "bobcat_context_init_abi(default)"
      );
      this._check(
        this.exports.bobcat_context_init_abi(this._ctxAdsbPtr, BobcatIsa.AUTO, BOBCAT_EXPERIMENTAL_ADSB, BOBCAT_ABI_VERSION),
        "bobcat_context_init_abi(adsb)"
      );
    } catch (err) {
      this.dispose();
      throw err;
    }
  }

  _ensureAlive() {
    if (this._disposed) {
      throw new Error("BobcatSoftDecisionWasm instance has been disposed");
    }
  }

  dispose() {
    if (!this._disposed) {
      if (this._scratch) {
        this._scratch.free();
        this._scratch = null;
      }
      this._disposed = true;
      this._cachedBuf = null;
      this._cachedDv = null;
      this._cachedU8 = null;
    }
  }

  _dv() {
    this._ensureAlive();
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

  _requireBuf(buf, minBytes, label) {
    this._ensureAlive();
    if (!(buf instanceof BobcatBuffer) || buf._bobcat !== this) {
      throw new TypeError(`${label}: expected a live BobcatBuffer owned by this BobcatSoftDecisionWasm instance`);
    }
    buf._ensureAlive();
    const req = assertSafeU32(minBytes, `${label} byteCount`, 0, 0x7fffff00);
    if (req > buf.byteLength) {
      throw new RangeError(`${label}: requested ${req} bytes exceeds buffer byteLength (${buf.byteLength})`);
    }
    return req;
  }

  _validateRawSpan(ptr, byteLen, label) {
    this._ensureAlive();
    const p = assertSafeU32(ptr, label);
    const len = assertSafeU32(byteLen, `${label} byteLength`, 0, 0x7fffff00);
    if (len === 0) {
      return p;
    }
    if (p === 0) {
      throw new RangeError(`${label}: null pointer (0) with non-zero length (${len})`);
    }
    const memLen = this.memory.buffer.byteLength;
    const end = p + len;
    if (end > memLen) {
      throw new RangeError(`${label}: span [${p}, ${end}) exceeds WASM linear memory (${memLen})`);
    }
    if (this._scratch) {
      const sLo = this._scratch.ptr;
      const sHi = sLo + this._scratch._allocByteLength;
      if (p < sHi && end > sLo) {
        throw new RangeError(`${label}: raw span [${p}, ${end}) overlaps internal BobcatSoftDecisionWasm scratch [${sLo}, ${sHi})`);
      }
    }
    return p;
  }

  statusString(code) {
    this._ensureAlive();
    const c = assertSafeI32(code, "statusCode");
    return readCString(this.memory.buffer, this._fnStatusStr(c));
  }

  isaName(isa) {
    this._ensureAlive();
    const u = assertSafeU32(isa, "isa");
    return readCString(this.memory.buffer, this._fnIsaName(u));
  }

  workspaceSoftDiag(workspaceBuf) {
    this._ensureAlive();
    this._requireBuf(workspaceBuf, 0, "workspaceSoftDiag workspaceBuf");
    const roWs = this._spanSlot(15, workspaceBuf.ptr, workspaceBuf._allocByteLength);
    const st = this.exports.bobcat_workspace_soft_diag(roWs, this._softRepPtr) | 0;
    if (st === BobcatStatus.ERR_BAD_STATE) {
      return null;
    }
    this._check(st, "bobcat_workspace_soft_diag");
    return packSoftResult(this._dv(), this._softRepPtr);
  }

  softDiag(workspaceBuf) {
    return this.workspaceSoftDiag(workspaceBuf);
  }

  workspaceHardDiag(workspaceBuf) {
    this._ensureAlive();
    this._requireBuf(workspaceBuf, 0, "workspaceHardDiag workspaceBuf");
    const roWs = this._spanSlot(15, workspaceBuf.ptr, workspaceBuf._allocByteLength);
    const qSt = this.exports.bobcat_workspace_hard_diag(roWs, 0, 0, this._sizeOutPtr) | 0;
    if (qSt === BobcatStatus.ERR_BAD_STATE) {
      return null;
    }
    this._check(qSt, "bobcat_workspace_hard_diag");
    const cnt = this._dv().getUint32(this._sizeOutPtr, true);
    if (cnt === 0) {
      return [];
    }
    let tmpBuf = null;
    try {
      const outPtr = cnt <= 3 ? this._hardRepPtr : (tmpBuf = this.allocAligned(cnt * 20)).ptr;
      const rWs = this._spanSlot(15, workspaceBuf.ptr, workspaceBuf._allocByteLength);
      this._check(
        this.exports.bobcat_workspace_hard_diag(rWs, outPtr, cnt, this._sizeOutPtr),
        "bobcat_workspace_hard_diag"
      );
      const dv = this._dv();
      const out = new Array(cnt);
      for (let i = 0; i < cnt; i++) {
        out[i] = packHardResult(dv, outPtr + i * 20);
      }
      return out;
    } finally {
      if (tmpBuf) tmpBuf.free();
    }
  }

  hardDiag(workspaceBuf) {
    return this.workspaceHardDiag(workspaceBuf);
  }

  _check(code, op, diagWorkspaceBuf = null) {
    const c = code | 0;
    if (c !== BobcatStatus.OK) {
      let diag = null;
      if (
        diagWorkspaceBuf instanceof BobcatBuffer &&
        !this._disposed &&
        diagWorkspaceBuf._rawPtr !== 0 &&
        (c === BobcatStatus.ERR_REJECTED_UNVERIFIED || c === BobcatStatus.ERR_UNCORRECTABLE)
      ) {
        try {
          diag = this.workspaceSoftDiag(diagWorkspaceBuf);
          if (diag === null) {
            diag = this.workspaceHardDiag(diagWorkspaceBuf);
          }
        } catch (_ignored) {
          diag = null;
        }
      }
      throw new BobcatError(c, readCString(this.memory.buffer, this._fnStatusStr(c)), op, diag);
    }
  }

  allocAligned(byteLength) {
    this._ensureAlive();
    assertSafeU32(byteLength, "allocAligned byteLength", 0, 0x7fffff00);
    const allocLen = Math.max(64, byteLength);
    const raw = this.exports.malloc((allocLen + 64) >>> 0) >>> 0;
    if (raw === 0 || raw > 0xffffffff - (allocLen + 63)) {
      if (raw !== 0) this.exports.free(raw);
      throw new Error(`Bobcat WASM malloc(${allocLen + 64}) returned NULL or overflowed`);
    }
    const aligned = ((raw + 63) & ~63) >>> 0;
    this._u8().fill(0, aligned, aligned + allocLen);
    return new BobcatBuffer(this, raw, aligned, byteLength, allocLen);
  }

  _spanSlot(slotIdx, ptr, byteLength) {
    const off = this._spanBase + (slotIdx << 3);
    const dv = this._dv();
    dv.setUint32(off + 0, ptr >>> 0, true);
    dv.setUint32(off + 4, byteLength >>> 0, true);
    return off;
  }

  _writePolicy(policy = {}, dstPtr = this._polPtr) {
    if (policy === null || typeof policy !== "object") {
      throw new TypeError("policy must be an object");
    }
    this._check(this.exports.bobcat_verify_policy_init(dstPtr), "bobcat_verify_policy_init");
    const dv = this._dv();
    if (policy.model !== undefined) dv.setUint32(dstPtr + 0, assertSafeU32(policy.model, "policy.model"), true);
    if (policy.tailMode !== undefined) dv.setUint32(dstPtr + 4, assertSafeU32(policy.tailMode, "policy.tailMode"), true);
    if (policy.llrScaleQ16 !== undefined) dv.setUint32(dstPtr + 8, assertSafeU32(policy.llrScaleQ16, "policy.llrScaleQ16"), true);
    if (policy.esN0Q20 !== undefined) dv.setUint32(dstPtr + 12, assertSafeU32(policy.esN0Q20, "policy.esN0Q20"), true);
    if (policy.faBits !== undefined) dv.setUint32(dstPtr + 16, assertSafeU32(policy.faBits, "policy.faBits"), true);
    if (policy.oddsBits !== undefined) dv.setUint32(dstPtr + 20, assertSafeU32(policy.oddsBits, "policy.oddsBits"), true);
    if (policy.looks !== undefined) dv.setUint32(dstPtr + 24, assertSafeU32(policy.looks, "policy.looks"), true);
    if (policy.requiredChecks !== undefined) dv.setUint32(dstPtr + 28, assertSafeU32(policy.requiredChecks, "policy.requiredChecks"), true);
    if (policy.calibrationId !== undefined) dv.setUint32(dstPtr + 32, assertSafeU32(policy.calibrationId, "policy.calibrationId"), true);
    if (policy.logH0H1Q16 !== undefined) dv.setInt32(dstPtr + 36, assertSafeI32(policy.logH0H1Q16, "policy.logH0H1Q16"), true);
    return dstPtr;
  }

  _writeRx(rxSpec, dstPtr = this._rxPtr) {
    return this._writeRxWithPol(rxSpec, dstPtr, this._polPtr, false);
  }

  _writeRxWithPol(rxSpec, dstPtr, polScratchPtr, allowNullPolicy = false) {
    this._ensureAlive();
    if (!rxSpec || typeof rxSpec !== "object") {
      throw new TypeError("rxSpec must be an object");
    }
    let polPtr;
    if (allowNullPolicy && (rxSpec.policy === undefined || rxSpec.policy === null)) {
      polPtr = 0;
    } else {
      polPtr = this._writePolicy(rxSpec.policy ?? {}, polScratchPtr);
    }

    const dataCount = assertSafeU32(rxSpec.count, "rxSpec.count", 0, 0x3fffffff);
    const dataWidth = assertSafeU32(rxSpec.width ?? 16, "rxSpec.width");
    if (dataWidth !== 8 && dataWidth !== 16) {
      throw new RangeError(`Invalid rxSpec.width: ${dataWidth}`);
    }
    const dataElemBytes = dataWidth === 8 ? 1 : 2;
    let dataPtr;
    if (rxSpec.dataBuf !== null && rxSpec.dataBuf !== undefined) {
      this._requireBuf(rxSpec.dataBuf, dataCount * dataElemBytes, "rxSpec.dataBuf");
      dataPtr = rxSpec.dataBuf.ptr;
    } else {
      dataPtr = this._validateRawSpan(rxSpec.dataPtr ?? 0, dataCount * dataElemBytes, "rxSpec.dataPtr");
    }

    const refCount = assertSafeU32(rxSpec.refCount ?? 0, "rxSpec.refCount", 0, 0x3fffffff);
    let refWidth = 0;
    let refPtr = 0;
    if (refCount > 0) {
      refWidth = assertSafeU32(rxSpec.refWidth ?? 16, "rxSpec.refWidth");
      if (refWidth !== 8 && refWidth !== 16) {
        throw new RangeError(`Invalid rxSpec.refWidth: ${refWidth}`);
      }
      const refElemBytes = refWidth === 8 ? 1 : 2;
      if (rxSpec.refBuf !== null && rxSpec.refBuf !== undefined) {
        this._requireBuf(rxSpec.refBuf, refCount * refElemBytes, "rxSpec.refBuf");
        refPtr = rxSpec.refBuf.ptr;
      } else {
        refPtr = this._validateRawSpan(rxSpec.refPtr ?? 0, refCount * refElemBytes, "rxSpec.refPtr");
      }
    } else if (rxSpec.refBuf !== null && rxSpec.refBuf !== undefined) {
      this._requireBuf(rxSpec.refBuf, 0, "rxSpec.refBuf");
    }

    const dv = this._dv();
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
    this._ensureAlive();
    assertSafeU32(codec, "codec");
    if (!p || typeof p !== "object") {
      throw new TypeError("codec params must be an object");
    }
    zeroBytes(this._u8(), dstPtr, 64);
    const dv = this._dv();
    switch (codec) {
      case BobcatCodec.RS1B:
        dv.setUint32(dstPtr + 0, assertSafeU32(p.n, "rs1b.n"), true);
        dv.setUint32(dstPtr + 4, assertSafeU32(p.k, "rs1b.k"), true);
        dv.setUint32(dstPtr + 8, assertSafeU32(p.polynomial, "rs1b.polynomial"), true);
        dv.setUint32(dstPtr + 12, assertSafeU32(p.fcr ?? 0, "rs1b.fcr"), true);
        dv.setUint32(dstPtr + 16, assertSafeU32(p.prim ?? 1, "rs1b.prim"), true);
        dv.setUint32(dstPtr + 20, assertSafeU32(p.basis ?? 0, "rs1b.basis"), true);
        dv.setUint32(dstPtr + 24, assertSafeU32(p.softMode ?? BobcatRsSoftMode.GMD_CHASE, "rs1b.softMode"), true);
        break;
      case BobcatCodec.GOLAY_SHORT:
        dv.setUint32(dstPtr + 0, assertSafeU32(p.profile, "short.profile"), true);
        dv.setUint32(dstPtr + 4, assertSafeU32(p.algorithm ?? BobcatShortAlg.ML, "short.algorithm"), true);
        dv.setUint32(dstPtr + 8, assertSafeU32(p.uap ?? 0, "short.uap"), true);
        dv.setUint32(dstPtr + 12, assertSafeU32(p.flags ?? 0, "short.flags"), true);
        dv.setUint32(dstPtr + 16, assertSafeU32(p.copies ?? 0, "short.copies"), true);
        dv.setBigUint64(dstPtr + 24, assertSafeU64BigInt(p.cosetMask ?? 0n, "short.cosetMask"), true);
        break;
      case BobcatCodec.VITERBI_WAVA: {
        const prof = assertSafeU32(p.profile ?? 0, "viterbi.profile");
        const isM17 = prof === BobcatTrellisProfile.M17_LSF;
        const isCcsds = prof === BobcatTrellisProfile.CCSDS_RS;
        const ilv = assertSafeU32(p.interleave ?? (isCcsds ? 1 : 0), "viterbi.interleave");
        dv.setUint32(dstPtr + 0, assertSafeU32(p.constraint ?? (isM17 ? 5 : (isCcsds ? 7 : undefined)), "viterbi.constraint"), true);
        dv.setUint32(dstPtr + 4, assertSafeU32(p.dataBits ?? (isM17 ? 240 : (isCcsds ? 2040 * ilv : undefined)), "viterbi.dataBits"), true);
        dv.setUint32(dstPtr + 8, assertSafeU32(p.g0 ?? (isM17 ? 0x19 : (isCcsds ? 0x4f : undefined)), "viterbi.g0"), true);
        dv.setUint32(dstPtr + 12, assertSafeU32(p.g1 ?? (isM17 ? 0x17 : (isCcsds ? 0x6d : undefined)), "viterbi.g1"), true);
        dv.setUint32(dstPtr + 16, assertSafeU32(p.invert ?? (isCcsds ? 2 : 0), "viterbi.invert"), true);
        dv.setUint32(dstPtr + 20, assertSafeU32(p.termination ?? ((isM17 || isCcsds) ? BobcatTermination.ZERO_TAIL : undefined), "viterbi.termination"), true);
        dv.setBigUint64(dstPtr + 24, assertSafeU64BigInt(p.puncture ?? (isM17 ? 0x1bbbbbbbbbbbbbbbn : 1n), "viterbi.puncture"), true);
        dv.setUint32(dstPtr + 32, assertSafeU32(p.period ?? (isM17 ? 61 : 1), "viterbi.period"), true);
        dv.setUint32(dstPtr + 36, assertSafeU32(p.list ?? 0, "viterbi.list"), true);
        dv.setUint32(dstPtr + 40, prof, true);
        dv.setUint32(dstPtr + 44, ilv, true);
        dv.setUint32(dstPtr + 48, assertSafeU32(p.startState ?? 0, "viterbi.startState"), true);
        break;
      }
      case BobcatCodec.MLSE:
        dv.setUint32(dstPtr + 0, assertSafeU32(p.lineCode, "mlse.lineCode"), true);
        dv.setUint32(dstPtr + 4, assertSafeU32(p.dataBits, "mlse.dataBits"), true);
        dv.setUint32(dstPtr + 8, assertSafeU32(p.m, "mlse.m"), true);
        dv.setUint32(dstPtr + 12, assertSafeU32(p.list ?? 1, "mlse.list"), true);
        dv.setUint32(dstPtr + 16, assertSafeU32(p.lastLevel ?? 0, "mlse.lastLevel"), true);
        dv.setUint32(dstPtr + 20, assertSafeU32(p.lastBit ?? 0, "mlse.lastBit"), true);
        break;
      case BobcatCodec.OSD: {
        dv.setUint32(dstPtr + 0, assertSafeU32(p.profile, "osd.profile"), true);
        dv.setUint32(dstPtr + 4, assertSafeU32(p.order, "osd.order"), true);
        dv.setUint32(dstPtr + 8, assertSafeU32(p.n ?? 0, "osd.n"), true);
        dv.setUint32(dstPtr + 12, assertSafeU32(p.k ?? 0, "osd.k"), true);
        dv.setUint32(dstPtr + 16, assertSafeU32(p.flags ?? 0, "osd.flags"), true);
        let genPtr = 0;
        let genBytes = 0;
        if (p.generatorBuf !== null && p.generatorBuf !== undefined) {
          genBytes = p.generatorBytes !== undefined
            ? assertSafeU32(p.generatorBytes, "osd.generatorBytes")
            : p.generatorBuf.byteLength;
          this._requireBuf(p.generatorBuf, genBytes, "osd.generatorBuf");
          genPtr = p.generatorBuf.ptr;
        } else {
          genBytes = assertSafeU32(p.generatorBytes ?? 0, "osd.generatorBytes");
          genPtr = this._validateRawSpan(p.generatorPtr ?? 0, genBytes, "osd.generatorPtr");
        }
        dv.setUint32(dstPtr + 20, genPtr, true);
        dv.setUint32(dstPtr + 24, genBytes, true);
        break;
      }
      case BobcatCodec.LDPC_HF:
        dv.setUint32(dstPtr + 0, assertSafeU32(p.graph, "ldpc.graph"), true);
        dv.setUint32(dstPtr + 4, assertSafeU32(p.iterations ?? 25, "ldpc.iterations"), true);
        dv.setUint32(dstPtr + 8, assertSafeU32(p.order ?? 0, "ldpc.order"), true);
        dv.setUint32(dstPtr + 12, assertSafeU32(p.foldCrc ?? 0, "ldpc.foldCrc"), true);
        break;
      case BobcatCodec.VARA_HF:
        dv.setUint32(dstPtr + 0, assertSafeU32(p.k, "vara.k"), true);
        dv.setUint32(dstPtr + 4, assertSafeU32(p.rate, "vara.rate"), true);
        dv.setUint32(dstPtr + 8, assertSafeU32(p.control ?? BobcatVaraControl.WAVA, "vara.control"), true);
        dv.setUint32(dstPtr + 12, assertSafeU32(p.session ?? 0, "vara.session"), true);
        dv.setUint32(dstPtr + 16, assertSafeU32(p.sequence ?? 0, "vara.sequence"), true);
        break;
      case BobcatCodec.ADSB:
        // B2-21 / RB2-4: require explicit BOBCAT_EXPERIMENTAL_ADSB opt-in and default knownAddress = BOBCAT_NO_INDEX!
        dv.setUint32(dstPtr + 0, assertSafeU32(p.flags ?? 0, "adsb.flags"), true);
        dv.setUint32(dstPtr + 4, assertSafeU32(p.knownAddress ?? BOBCAT_NO_INDEX, "adsb.knownAddress"), true);
        dv.setUint32(dstPtr + 8, assertSafeU32(p.trackConfirmed ?? 0, "adsb.trackConfirmed"), true);
        dv.setUint32(dstPtr + 12, assertSafeU32(p.burstStart ?? BOBCAT_NO_INDEX, "adsb.burstStart"), true);
        dv.setUint32(dstPtr + 16, assertSafeU32(p.burstBits ?? 0, "adsb.burstBits"), true);
        break;
      case BobcatCodec.BLE:
        dv.setUint32(dstPtr + 0, assertSafeU32(p.spreading, "ble.spreading"), true);
        dv.setUint32(dstPtr + 4, assertSafeU32(p.pduBits, "ble.pduBits"), true);
        dv.setUint32(dstPtr + 8, assertSafeU32(p.accessAddress, "ble.accessAddress"), true);
        dv.setUint32(dstPtr + 12, assertSafeU32(p.crcInit, "ble.crcInit"), true);
        dv.setUint32(dstPtr + 16, assertSafeU32(p.channel, "ble.channel"), true);
        dv.setUint32(dstPtr + 20, assertSafeU32(p.list ?? 1, "ble.list"), true);
        break;
      case BobcatCodec.RFID: {
        dv.setUint32(dstPtr + 0, assertSafeU32(p.profile, "rfid.profile"), true);
        const ln = p.line ?? {};
        dv.setUint32(dstPtr + 4, assertSafeU32(ln.lineCode ?? 0, "rfid.line.lineCode"), true);
        dv.setUint32(dstPtr + 8, assertSafeU32(ln.dataBits ?? 0, "rfid.line.dataBits"), true);
        dv.setUint32(dstPtr + 12, assertSafeU32(ln.m ?? 0, "rfid.line.m"), true);
        dv.setUint32(dstPtr + 16, assertSafeU32(ln.list ?? 0, "rfid.line.list"), true);
        dv.setUint32(dstPtr + 20, assertSafeU32(ln.lastLevel ?? 0, "rfid.line.lastLevel"), true);
        dv.setUint32(dstPtr + 24, assertSafeU32(ln.lastBit ?? 0, "rfid.line.lastBit"), true);
        break;
      }
      case BobcatCodec.TPC:
        dv.setUint32(dstPtr + 0, assertSafeU32(p.profile, "tpc.profile"), true);
        dv.setUint32(dstPtr + 4, assertSafeU32(p.halfIterations ?? 0, "tpc.halfIterations"), true);
        dv.setUint32(dstPtr + 8, assertSafeU32(p.chaseBits ?? 0, "tpc.chaseBits"), true);
        dv.setUint32(dstPtr + 12, assertSafeU32(p.flags ?? 0, "tpc.flags"), true);
        break;
      case BobcatCodec.QR_MODEL2: {
        const qFlags = assertSafeU32(p.flags ?? 0, "qrModel2.flags");
        const autoFmt = (qFlags & BobcatQrFlag.AUTO_FORMAT) !== 0;
        dv.setUint32(dstPtr + 0, assertSafeU32(p.version ?? 0, "qrModel2.version"), true);
        dv.setUint32(dstPtr + 4, assertSafeU32(autoFmt ? (p.ecLevel ?? 0) : p.ecLevel, "qrModel2.ecLevel"), true);
        dv.setUint32(dstPtr + 8, assertSafeU32(p.maskPattern ?? 0, "qrModel2.maskPattern"), true);
        dv.setUint32(dstPtr + 12, assertSafeU32(p.inputKind ?? 0, "qrModel2.inputKind"), true);
        dv.setUint32(dstPtr + 16, assertSafeU32(p.softMode ?? 0, "qrModel2.softMode"), true);
        dv.setUint32(dstPtr + 20, qFlags, true);
        break;
      }
      default:
        throw new RangeError(`Unsupported Bobcat codec id: ${codec}`);
    }
    return dstPtr;
  }

  _writeRound(rnd, dstPtr = this._roundPtr) {
    if (!rnd || typeof rnd !== "object") {
      throw new TypeError("roundObj must be an object");
    }
    const dv = this._dv();
    dv.setUint32(dstPtr + 0, assertSafeU32(rnd.kind ?? 0, "round.kind"), true);
    dv.setUint32(dstPtr + 4, assertSafeU32(rnd.rv ?? 0, "round.rv"), true);
    dv.setUint32(dstPtr + 8, assertSafeU32(rnd.repeat ?? 0, "round.repeat"), true);
    dv.setUint32(dstPtr + 12, assertSafeU32(rnd.session ?? 0, "round.session"), true);
    dv.setUint32(dstPtr + 16, assertSafeU32(rnd.sequence ?? 0, "round.sequence"), true);
    dv.setUint32(dstPtr + 20, assertSafeU32(rnd.k ?? 0, "round.k"), true);
    dv.setUint32(dstPtr + 24, assertSafeU32(rnd.rate ?? 0, "round.rate"), true);
    return dstPtr;
  }

  quantize(
    sigma2Q20,
    samplesQ12Buf,
    width,
    outLlrsBuf,
    sampleBytes = samplesQ12Buf?.byteLength,
    outBytes = outLlrsBuf?.byteLength
  ) {
    this._ensureAlive();
    const sig = assertSafeU32(sigma2Q20, "sigma2Q20");
    const w = assertSafeU32(width, "width");
    this._requireBuf(samplesQ12Buf, sampleBytes, "quantize samplesQ12Buf");
    this._requireBuf(outLlrsBuf, outBytes, "quantize outLlrsBuf");
    const dv = this._dv();
    dv.setUint32(this._paramsPtr, sig, true);
    const roS = this._spanSlot(0, samplesQ12Buf.ptr, sampleBytes);
    const rwL = this._spanSlot(1, outLlrsBuf.ptr, outBytes);
    this._check(
      this.exports.bobcat_quantize(this._ctxDefaultPtr, this._paramsPtr, roS, w, rwL),
      "bobcat_quantize"
    );
  }

  llrAccumulate(accumI16Buf, frameI8Buf, glareMaskU8Buf, len, confidenceWeight) {
    this._ensureAlive();
    const n = assertSafeU32(len, "llrAccumulate len", 0, 0x3fffffff);
    const cw = assertSafeU16(confidenceWeight, "llrAccumulate confidenceWeight");
    this._requireBuf(accumI16Buf, n * 2, "llrAccumulate accumI16Buf");
    this._requireBuf(frameI8Buf, n, "llrAccumulate frameI8Buf");
    let glarePtr = 0;
    if (glareMaskU8Buf !== null && glareMaskU8Buf !== undefined) {
      this._requireBuf(glareMaskU8Buf, n, "llrAccumulate glareMaskU8Buf");
      glarePtr = glareMaskU8Buf.ptr;
    }
    this._check(
      this.exports.bobcat_llr_accumulate(
        this._ctxDefaultPtr,
        accumI16Buf.ptr,
        frameI8Buf.ptr,
        glarePtr,
        n,
        cw
      ),
      "bobcat_llr_accumulate"
    );
  }

  llrFinalizeI8(accumI16Buf, outI8Buf, len) {
    this._ensureAlive();
    const n = assertSafeU32(len, "llrFinalizeI8 len", 0, 0x3fffffff);
    this._requireBuf(accumI16Buf, n * 2, "llrFinalizeI8 accumI16Buf");
    this._requireBuf(outI8Buf, n, "llrFinalizeI8 outI8Buf");
    this._check(
      this.exports.bobcat_llr_finalize_i8(this._ctxDefaultPtr, accumI16Buf.ptr, outI8Buf.ptr, n),
      "bobcat_llr_finalize_i8"
    );
  }

  verify(policyObj, evidenceObj, candidates, workspaceBuf) {
    this._ensureAlive();
    if (!Array.isArray(candidates)) {
      throw new TypeError("verify candidates must be an array");
    }
    if (candidates.length > BOBCAT_MAX_CANDIDATES) {
      throw new RangeError(`Too many candidates: ${candidates.length}`);
    }
    this._requireBuf(workspaceBuf, workspaceBuf?.byteLength ?? 0, "verify workspaceBuf");
    const polPtr = this._writePolicy(policyObj, this._polPtr);
    const dv = this._dv();
    zeroBytes(this._u8(), this._evPtr, 24);
    const ev = evidenceObj ?? {};
    dv.setUint32(this._evPtr + 0, assertSafeU32(ev.flags ?? 0, "evidence.flags"), true);
    dv.setBigInt64(this._evPtr + 8, assertSafeI64BigInt(ev.omittedHi ?? BOBCAT_LOG_ZERO, "evidence.omittedHi"), true);
    dv.setBigInt64(this._evPtr + 16, assertSafeI64BigInt(ev.referenceLo ?? 0n, "evidence.referenceLo"), true);

    for (let i = 0; i < candidates.length; i++) {
      const c = candidates[i];
      if (!c || typeof c !== "object") {
        throw new TypeError(`verify candidate[${i}] must be an object`);
      }
      const off = this._candBase + i * 32;
      dv.setBigInt64(off + 0, assertSafeI64BigInt(c.logMassLo, `candidate[${i}].logMassLo`), true);
      dv.setBigInt64(off + 8, assertSafeI64BigInt(c.logMassHi, `candidate[${i}].logMassHi`), true);
      dv.setUint32(off + 16, assertSafeU32(c.index ?? i, "candidate.index"), true);
      dv.setUint32(off + 20, assertSafeU32(c.checked ?? 0, "candidate.checked"), true);
      dv.setUint32(off + 24, assertSafeU32(c.failed ?? 0, "candidate.failed"), true);
      dv.setUint32(off + 28, assertSafeU32(c.residualRank ?? 0, "candidate.residualRank"), true);
    }

    const rwWs = this._spanSlot(0, workspaceBuf.ptr, workspaceBuf._allocByteLength);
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
    this._ensureAlive();
    const bCnt = assertSafeU32(batch, "createPlan batch", 1, BOBCAT_MAX_WORDS);
    const fl = assertSafeU32(flags, "createPlan flags");
    const pPtr = this._writeCodecParams(codec, params, this._paramsPtr);
    const dv = this._dv();
    dv.setUint32(this._specPtr + 0, codec, true);
    dv.setUint32(this._specPtr + 4, fl, true);
    dv.setUint32(this._specPtr + 8, bCnt, true);
    dv.setUint32(this._specPtr + 12, pPtr, true);

    this._check(this.exports.bobcat_plan_storage_bytes(this._specPtr, this._sizeOutPtr), "bobcat_plan_storage_bytes");
    const planBytes = this._dv().getUint32(this._sizeOutPtr, true);

    // B2-21: Only route ADS-B to experimental opt-in context when caller explicitly passed BOBCAT_EXPERIMENTAL_ADSB!
    const useAdsbExp = codec === BobcatCodec.ADSB && (((params.flags ?? 0) & BOBCAT_EXPERIMENTAL_ADSB) !== 0);
    const ctxPtr = useAdsbExp ? this._ctxAdsbPtr : this._ctxDefaultPtr;

    let planStorage = null;
    try {
      planStorage = this.allocAligned(planBytes);
      const rwPlan = this._spanSlot(0, planStorage.ptr, planStorage._allocByteLength);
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
      return new BobcatPlan(this, planStorage, planPtr, geometry, bCnt);
    } catch (err) {
      if (planStorage) planStorage.free();
      throw err;
    }
  }

  shortDecodeBatch(
    params,
    rxSpec,
    looks,
    workspaceBuf,
    outDataBuf,
    outDataBytes = outDataBuf?.byteLength,
    lookReportsBuf = null
  ) {
    this._ensureAlive();
    const lk = assertSafeU32(looks, "shortDecodeBatch looks", 1, BOBCAT_MAX_SHORT_BATCH_LOOKS);
    this._requireBuf(workspaceBuf, workspaceBuf?.byteLength ?? 0, "shortDecodeBatch workspaceBuf");
    this._requireBuf(outDataBuf, outDataBytes, "shortDecodeBatch outDataBuf");
    let lookPtr = 0;
    let lookCnt = 0;
    if (lookReportsBuf !== null && lookReportsBuf !== undefined) {
      // sizeof(bobcat_short_look_t) == 24 B on wasm32/x86_64/arm64
      this._requireBuf(lookReportsBuf, lk * 24, "shortDecodeBatch lookReportsBuf");
      lookPtr = lookReportsBuf.ptr;
      lookCnt = lk;
    }
    const pPtr = this._writeCodecParams(BobcatCodec.GOLAY_SHORT, params, this._paramsPtr);
    const rxPtr = this._writeRx(rxSpec, this._rxPtr);
    const rwWs = this._spanSlot(0, workspaceBuf.ptr, workspaceBuf._allocByteLength);
    const rwOut = this._spanSlot(1, outDataBuf.ptr, outDataBytes);
    this._check(
      this.exports.bobcat_short_decode_batch(
        this._ctxDefaultPtr,
        pPtr,
        rxPtr,
        lk,
        rwWs,
        rwOut,
        this._batchRepPtr,
        lookPtr,
        lookCnt
      ),
      "bobcat_short_decode_batch",
      workspaceBuf
    );
    return packShortBatchResult(this._dv(), this._batchRepPtr);
  }

  varaHfQrn(qrnParams, residualsQ12Buf, matchedQ12Buf, varianceQ24Buf, llrsQ8Buf) {
    this._ensureAlive();
    if (!qrnParams || typeof qrnParams !== "object") {
      throw new TypeError("qrnParams must be an object");
    }
    this._requireBuf(residualsQ12Buf, residualsQ12Buf?.byteLength ?? 0, "varaHfQrn residualsQ12Buf");
    this._requireBuf(matchedQ12Buf, matchedQ12Buf?.byteLength ?? 0, "varaHfQrn matchedQ12Buf");
    this._requireBuf(varianceQ24Buf, varianceQ24Buf?.byteLength ?? 0, "varaHfQrn varianceQ24Buf");
    this._requireBuf(llrsQ8Buf, llrsQ8Buf?.byteLength ?? 0, "varaHfQrn llrsQ8Buf");

    const dv = this._dv();
    const pPtr = this._paramsPtr;
    dv.setUint32(pPtr + 0, assertSafeU32(qrnParams.symbols, "qrn.symbols"), true);
    dv.setUint32(pPtr + 4, assertSafeU32(qrnParams.tones, "qrn.tones"), true);
    dv.setUint32(pPtr + 8, assertSafeU32(qrnParams.pilots, "qrn.pilots"), true);
    dv.setUint32(pPtr + 12, assertSafeU32(qrnParams.floorQ24, "qrn.floorQ24"), true);
    dv.setUint32(pPtr + 16, assertSafeU32(qrnParams.nominalQ24, "qrn.nominalQ24"), true);

    const roRes = this._spanSlot(0, residualsQ12Buf.ptr, residualsQ12Buf.byteLength);
    const roMat = this._spanSlot(1, matchedQ12Buf.ptr, matchedQ12Buf.byteLength);
    const rwVar = this._spanSlot(2, varianceQ24Buf.ptr, varianceQ24Buf.byteLength);
    const rwLlr = this._spanSlot(3, llrsQ8Buf.ptr, llrsQ8Buf.byteLength);
    this._check(
      this.exports.bobcat_vara_hf_qrn(this._ctxDefaultPtr, pPtr, roRes, roMat, rwVar, rwLlr),
      "bobcat_vara_hf_qrn"
    );
  }

  varaHfControlEncode(varaParams, roundObj, workspaceBuf, codedBuf, codedBytes = codedBuf?.byteLength) {
    this._ensureAlive();
    this._requireBuf(workspaceBuf, workspaceBuf?.byteLength ?? 0, "varaHfControlEncode workspaceBuf");
    this._requireBuf(codedBuf, codedBytes, "varaHfControlEncode codedBuf");
    const pPtr = this._writeCodecParams(BobcatCodec.VARA_HF, varaParams, this._paramsPtr);
    const rndPtr = this._writeRound(roundObj, this._roundPtr);
    const rwWs = this._spanSlot(0, workspaceBuf.ptr, workspaceBuf._allocByteLength);
    const rwCod = this._spanSlot(1, codedBuf.ptr, codedBytes);
    this._check(
      this.exports.bobcat_vara_hf_control_encode(this._ctxDefaultPtr, pPtr, rndPtr, rwWs, rwCod),
      "bobcat_vara_hf_control_encode"
    );
  }

  varaHfControlDecode(varaParams, rxSpec, workspaceBuf) {
    this._ensureAlive();
    this._requireBuf(workspaceBuf, workspaceBuf?.byteLength ?? 0, "varaHfControlDecode workspaceBuf");
    const pPtr = this._writeCodecParams(BobcatCodec.VARA_HF, varaParams, this._paramsPtr);
    const rxPtr = this._writeRx(rxSpec, this._rxPtr);
    const rwWs = this._spanSlot(0, workspaceBuf.ptr, workspaceBuf._allocByteLength);
    zeroBytes(this._u8(), this._roundPtr, 28);
    this._check(
      this.exports.bobcat_vara_hf_control_decode(this._ctxDefaultPtr, pPtr, rxPtr, rwWs, this._roundPtr, this._softRepPtr),
      "bobcat_vara_hf_control_decode",
      workspaceBuf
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

  createVaraSession(varaParams, policyObj = undefined) {
    this._ensureAlive();
    let paramsBuf = null;
    let stateStorage = null;
    let workspace = null;
    try {
      paramsBuf = this.allocAligned(64);
      this._writeCodecParams(BobcatCodec.VARA_HF, varaParams, paramsBuf.ptr);

      // B2-19 / RB2-3: Normative k-and-rate-dependent default looks (k=128 includes OSD-2 rescue factor 8)
      const kVal = varaParams.k;
      const rateVal = varaParams.rate;
      const defaultLooks = (kVal === 128 ? 8 : 4) * Math.max(1, 5 - rateVal);
      const effPolicy = policyObj === undefined
        ? { faBits: 24, oddsBits: 20, looks: defaultLooks }
        : { ...policyObj, looks: policyObj.looks ?? defaultLooks };

      this._check(this.exports.bobcat_vara_hf_workspace_bytes(paramsBuf.ptr, this._sizeOutPtr), "bobcat_vara_hf_workspace_bytes");
      const wsBytes = this._dv().getUint32(this._sizeOutPtr, true);
      this._check(this.exports.bobcat_vara_hf_state_bytes(paramsBuf.ptr, this._sizeOutPtr), "bobcat_vara_hf_state_bytes");
      const stBytes = this._dv().getUint32(this._sizeOutPtr, true);

      stateStorage = this.allocAligned(stBytes);
      workspace = this.allocAligned(wsBytes);
      const polPtr = this._writePolicy(effPolicy, this._polPtr);
      const rwSt = this._spanSlot(0, stateStorage.ptr, stateStorage._allocByteLength);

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

  // --- BOBCAT_2.0 Rectangular Extended-BCH Turbo Product Codes (TPC) ---

  tpcWorkspaceBytes(tpcParams) {
    this._ensureAlive();
    const pPtr = this._writeCodecParams(BobcatCodec.TPC, tpcParams, this._paramsPtr);
    this._check(this.exports.bobcat_tpc_workspace_bytes(pPtr, this._sizeOutPtr), "bobcat_tpc_workspace_bytes");
    return this._dv().getUint32(this._sizeOutPtr, true);
  }

  tpcEncode(
    tpcParams,
    dataBuf,
    workspaceBuf,
    codewordBuf,
    dataBytes = dataBuf?.byteLength,
    codewordBytes = codewordBuf?.byteLength
  ) {
    this._ensureAlive();
    this._requireBuf(dataBuf, dataBytes, "tpcEncode dataBuf");
    this._requireBuf(workspaceBuf, workspaceBuf?.byteLength ?? 0, "tpcEncode workspaceBuf");
    this._requireBuf(codewordBuf, codewordBytes, "tpcEncode codewordBuf");
    const pPtr = this._writeCodecParams(BobcatCodec.TPC, tpcParams, this._paramsPtr);
    const roData = this._spanSlot(0, dataBuf.ptr, dataBytes);
    const rwWs = this._spanSlot(1, workspaceBuf.ptr, workspaceBuf._allocByteLength);
    const rwCw = this._spanSlot(2, codewordBuf.ptr, codewordBytes);
    this._check(
      this.exports.bobcat_tpc_encode(this._ctxDefaultPtr, pPtr, roData, rwWs, rwCw),
      "bobcat_tpc_encode"
    );
  }

  tpcDecode(
    tpcParams,
    receivedBuf,
    workspaceBuf,
    outDataBuf,
    receivedBytes = receivedBuf?.byteLength,
    outDataBytes = outDataBuf?.byteLength
  ) {
    this._ensureAlive();
    this._requireBuf(receivedBuf, receivedBytes, "tpcDecode receivedBuf");
    this._requireBuf(workspaceBuf, workspaceBuf?.byteLength ?? 0, "tpcDecode workspaceBuf");
    this._requireBuf(outDataBuf, outDataBytes, "tpcDecode outDataBuf");
    const pPtr = this._writeCodecParams(BobcatCodec.TPC, tpcParams, this._paramsPtr);
    const roRx = this._spanSlot(0, receivedBuf.ptr, receivedBytes);
    const rwWs = this._spanSlot(1, workspaceBuf.ptr, workspaceBuf._allocByteLength);
    const rwOut = this._spanSlot(2, outDataBuf.ptr, outDataBytes);
    this._check(
      this.exports.bobcat_tpc_decode(this._ctxDefaultPtr, pPtr, roRx, rwWs, rwOut, this._hardRepPtr),
      "bobcat_tpc_decode",
      workspaceBuf
    );
    return packHardResult(this._dv(), this._hardRepPtr);
  }

  tpcDecodeSoft(
    tpcParams,
    rxSpec,
    workspaceBuf,
    outDataBuf,
    outDataBytes = outDataBuf?.byteLength
  ) {
    this._ensureAlive();
    this._requireBuf(workspaceBuf, workspaceBuf?.byteLength ?? 0, "tpcDecodeSoft workspaceBuf");
    this._requireBuf(outDataBuf, outDataBytes, "tpcDecodeSoft outDataBuf");
    const pPtr = this._writeCodecParams(BobcatCodec.TPC, tpcParams, this._paramsPtr);
    const rxPtr = this._writeRx(rxSpec, this._rxPtr);
    const rwWs = this._spanSlot(0, workspaceBuf.ptr, workspaceBuf._allocByteLength);
    const rwOut = this._spanSlot(1, outDataBuf.ptr, outDataBytes);
    this._check(
      this.exports.bobcat_tpc_decode_soft(this._ctxDefaultPtr, pPtr, rxPtr, rwWs, rwOut, this._softRepPtr),
      "bobcat_tpc_decode_soft",
      workspaceBuf
    );
    return packSoftResult(this._dv(), this._softRepPtr);
  }

  // --- BOBCAT_2.0 ISO/IEC 18004 QR Model 2 (Versions 1..40, L/M/Q/H) Soft Helper ---

  qrModel2Geometry(qrParams) {
    this._ensureAlive();
    const pPtr = this._writeCodecParams(BobcatCodec.QR_MODEL2, qrParams, this._paramsPtr);
    zeroBytes(this._u8(), this._geomPtr, 64);
    this._check(this.exports.bobcat_qr_model2_geometry(pPtr, this._geomPtr), "bobcat_qr_model2_geometry");
    const dv = this._dv();
    const g = this._geomPtr;
    return {
      dimension: dv.getUint32(g + 0, true),
      totalBlocks: dv.getUint32(g + 4, true),
      group1Blocks: dv.getUint32(g + 8, true),
      group2Blocks: dv.getUint32(g + 12, true),
      group1N: dv.getUint32(g + 16, true),
      group1K: dv.getUint32(g + 20, true),
      group2N: dv.getUint32(g + 24, true),
      group2K: dv.getUint32(g + 28, true),
      parityBytes: dv.getUint32(g + 32, true),
      remainderBits: dv.getUint32(g + 36, true),
      totalCodewords: dv.getUint32(g + 40, true),
      dataBytes: dv.getUint32(g + 44, true),
      expectedLlrCount: dv.getUint32(g + 48, true),
      workspaceBytes: dv.getUint32(g + 52, true),
    };
  }

  qrModel2Encode(
    qrParams,
    dataBuf,
    workspaceBuf,
    outputBuf,
    dataBytes = dataBuf?.byteLength,
    outputBytes = outputBuf?.byteLength
  ) {
    this._ensureAlive();
    this._requireBuf(dataBuf, dataBytes, "qrModel2Encode dataBuf");
    this._requireBuf(workspaceBuf, workspaceBuf?.byteLength ?? 0, "qrModel2Encode workspaceBuf");
    this._requireBuf(outputBuf, outputBytes, "qrModel2Encode outputBuf");
    const pPtr = this._writeCodecParams(BobcatCodec.QR_MODEL2, qrParams, this._paramsPtr);
    const roData = this._spanSlot(0, dataBuf.ptr, dataBytes);
    const rwWs = this._spanSlot(1, workspaceBuf.ptr, workspaceBuf._allocByteLength);
    const rwOut = this._spanSlot(2, outputBuf.ptr, outputBytes);
    this._check(
      this.exports.bobcat_qr_model2_encode(this._ctxDefaultPtr, pPtr, roData, rwWs, rwOut),
      "bobcat_qr_model2_encode"
    );
  }

  qrModel2DecodeSoft(
    qrParams,
    rxSpec,
    workspaceBuf,
    outDataBuf,
    outDataBytes = outDataBuf?.byteLength
  ) {
    this._ensureAlive();
    this._requireBuf(workspaceBuf, workspaceBuf?.byteLength ?? 0, "qrModel2DecodeSoft workspaceBuf");
    this._requireBuf(outDataBuf, outDataBytes, "qrModel2DecodeSoft outDataBuf");
    const pPtr = this._writeCodecParams(BobcatCodec.QR_MODEL2, qrParams, this._paramsPtr);
    const rxPtr = this._writeRx(rxSpec, this._rxPtr);
    const rwWs = this._spanSlot(0, workspaceBuf.ptr, workspaceBuf._allocByteLength);
    const rwOut = this._spanSlot(1, outDataBuf.ptr, outDataBytes);
    this._check(
      this.exports.bobcat_qr_model2_decode_soft(this._ctxDefaultPtr, pPtr, rxPtr, rwWs, rwOut, this._softRepPtr),
      "bobcat_qr_model2_decode_soft",
      workspaceBuf
    );
    return packSoftResult(this._dv(), this._softRepPtr);
  }
}

// 52-byte WebAssembly 1.0 MVP indirect-function-table bridge `(candPtr: i32, kBits: i32, ctxPtr: i32) -> i32`
// enabling full multi-candidate C `verify_cb` list/Chase escalation inside 0-import reactor `.wasm` modules.
const VERIFY_TRAMP_WASM = new Uint8Array([
  0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,
  0x01, 0x08, 0x01, 0x60, 0x03, 0x7f, 0x7f, 0x7f, 0x01, 0x7f,
  0x02, 0x07, 0x01, 0x01, 0x65, 0x01, 0x66, 0x00, 0x00,
  0x03, 0x02, 0x01, 0x00,
  0x07, 0x05, 0x01, 0x01, 0x74, 0x00, 0x01,
  0x0a, 0x0c, 0x01, 0x0a, 0x00,
  0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0x10, 0x00, 0x0b,
]);

let _verifyTrampMod = null;
function getVerifyTrampModule() {
  if (_verifyTrampMod === null) {
    _verifyTrampMod = new WebAssembly.Module(VERIFY_TRAMP_WASM);
  }
  return _verifyTrampMod;
}

/**
 * Primary Bobcat 2.0 (`BOBCAT_2.0`, 26 C99 exports) Arbitrary-(n, k) Bit-FEC & Layer-2 WebAssembly wrapper.
 */
export class BobcatFecWasm {
  constructor(mod, instance) {
    this.module = mod;
    this.instance = instance;
    this.exports = instance.exports;
    this.memory = instance.exports.memory;
    this._disposed = false;
    this._busy = false;
    if (typeof this.exports._initialize === "function") {
      this.exports._initialize();
    }

    this._cachedBuf = null;
    this._cachedDv = null;
    this._cachedU8 = null;

    // Permanent 17 KiB 64-byte-aligned scratch region for C struct & optional key/known-mask staging:
    //   +0     : bobcat_decode_opts_t (32 B on wasm32)
    //   +64    : bobcat_diag_t (24 B)
    //   +128   : SipHash-40 mac_key (16 B)
    //   +144   : SipHash-40 whiten_key (16 B)
    //   +192   : staged known_mask (up to 8192 B for N=65536)
    //   +8384  : staged known_bits (up to 8192 B for N=65536)
    //   +16576 : bobcat_plan_info_t (40 B)
    this._scratch = this.allocAligned(16640);
    const base = this._scratch.ptr;
    this._optsPtr = base + 0;
    this._diagPtr = base + 64;
    this._macKeyPtr = base + 128;
    this._whitenKeyPtr = base + 144;
    this._knownMaskPtr = base + 192;
    this._knownBitsPtr = base + 8384;
    this._planInfoPtr = base + 16576;

    this.abiVersion = this.exports.bobcat_abi_version() >>> 0;
    this.version = readCString(this.memory.buffer, this.exports.bobcat_version_string());
    this.detectedIsa = this.exports.bobcat_detected_isa() >>> 0;
    this.workspaceAlignment = this.exports.bobcat_workspace_alignment() >>> 0;

    if (this.abiVersion !== BOBCAT_ABI_VERSION) {
      this.dispose();
      throw new BobcatError(
        BobcatStatus.ERR_ABI_MISMATCH,
        `ABI mismatch: expected 0x${BOBCAT_ABI_VERSION.toString(16)}, got 0x${this.abiVersion.toString(16)}`,
        "bobcat_abi_version"
      );
    }

    this._activeVerifyMode = 0; // 0 = none, 1 = sip40, 2 = jsVerifyFn
    this._activeVerifyFn = null;
    this._activeSipN = 0;
    this._activeSipFrameId = 0;
    this._cbError = null;
    this._verifySlot = 0;

    const tbl = this.exports.__indirect_function_table;
    if (tbl instanceof WebAssembly.Table) {
      try {
        const self = this;
        const trampInst = new WebAssembly.Instance(getVerifyTrampModule(), {
          e: {
            f(candPtr, kBits, _ctxPtr) {
              if (self._cbError !== null) {
                return 0;
              }
              try {
                if (self._activeVerifyMode === 1) {
                  return self.exports.bobcat_sip40_open(
                    self._activeSipN,
                    kBits >>> 0,
                    self._activeSipFrameId,
                    self._macKeyPtr,
                    self._whitenKeyPtr,
                    candPtr >>> 0,
                    0
                  ) === 0 ? 1 : 0;
                }
                if (self._activeVerifyMode === 2 && self._activeVerifyFn !== null) {
                  const kb = ((kBits >>> 0) + 7) >>> 3;
                  const view = new Uint8Array(self.memory.buffer, candPtr >>> 0, kb);
                  // A callback may retain or edit its argument. Keep the
                  // decoder's candidate and temporary WASM memory private.
                  const accepted = self._activeVerifyFn(view.slice(), kBits >>> 0);
                  if (typeof accepted !== "boolean") {
                    // Observe rejected promises even when the caller catches
                    // the contract error. Never invoke a user-supplied then().
                    if (accepted !== null && typeof accepted === "object") {
                      try {
                        Promise.prototype.then.call(accepted, undefined, () => {});
                      } catch {
                        // The result lacks Promise internals.
                      }
                    }
                    throw new TypeError("verifyFn must return a synchronous boolean");
                  }
                  return accepted ? 1 : 0;
                }
                return 0;
              } catch (err) {
                // JavaScript allows throwing null or undefined.
                self._cbError = { error: err };
                return 0;
              }
            },
          },
        });
        let slot = tbl.grow(1);
        if (slot === 0) {
          slot = tbl.grow(1);
        }
        tbl.set(slot, trampInst.exports.t);
        this._verifySlot = slot >>> 0;
      } catch (_cspErr) {
        this._verifySlot = 0;
      }
    }
  }

  _ensureAlive() {
    if (this._disposed) {
      throw new Error("BobcatFecWasm instance has been disposed");
    }
  }

  _enterOp() {
    this._ensureAlive();
    if (this._busy) {
      throw new Error("BobcatFecWasm reentrant call prohibited");
    }
    this._busy = true;
  }

  _leaveOp() {
    this._busy = false;
  }

  dispose() {
    if (this._busy) {
      throw new Error("Cannot dispose BobcatFecWasm while an operation is in progress");
    }
    if (!this._disposed) {
      if (this._scratch) {
        this._scratch.free();
        this._scratch = null;
      }
      this._disposed = true;
      this._cachedBuf = null;
      this._cachedDv = null;
      this._cachedU8 = null;
    }
  }

  _dv() {
    this._ensureAlive();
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

  _requireBuf(buf, minBytes, label) {
    this._ensureAlive();
    if (!(buf instanceof BobcatBuffer) || buf._bobcat !== this) {
      throw new TypeError(`${label}: expected a live BobcatBuffer owned by this BobcatFecWasm instance`);
    }
    buf._ensureAlive();
    const req = assertSafeU32(minBytes, `${label} byteCount`, 0, 0x7fffff00);
    if (req > buf.byteLength) {
      throw new RangeError(`${label}: requested ${req} bytes exceeds buffer byteLength (${buf.byteLength})`);
    }
    return req;
  }

  _check(code, op, diag = null) {
    const c = code | 0;
    if (c !== BobcatStatus.OK) {
      throw new BobcatError(c, readCString(this.memory.buffer, this.exports.bobcat_status_string(c)), op, diag);
    }
  }

  statusString(code) {
    this._ensureAlive();
    const c = assertSafeI32(code, "statusCode");
    return readCString(this.memory.buffer, this.exports.bobcat_status_string(c));
  }

  isaName(isa) {
    this._ensureAlive();
    const u = assertSafeU32(isa, "isa");
    return readCString(this.memory.buffer, this.exports.bobcat_isa_name(u));
  }

  packedBytes(bits) {
    return packedBytes(bits);
  }

  wireFingerprint(nBits, kBits) {
    this._ensureAlive();
    return BigInt.asUintN(64, this.exports.bobcat_wire_fingerprint(
      assertSafeU32(nBits, "nBits"), assertSafeU32(kBits, "kBits")));
  }

  createFecPlan(n, k) {
    if (!this.paramsValid(n, k)) throw new RangeError("invalid plan dimensions");
    const bytes = this.exports.bobcat_plan_bytes(n, k) >>> 0;
    if (!bytes) throw new RangeError("plan unavailable");
    if (this._busy) throw new Error("BobcatFecWasm reentrant call prohibited");
    const plan = this.allocAligned(bytes);
    let info;
    try {
      this._check(this.exports.bobcat_fec_plan_init(n, k, plan.ptr, bytes), "bobcat_fec_plan_init");
      const p = this._planInfoPtr;
      this._check(this.exports.bobcat_plan_info(plan.ptr, p), "bobcat_plan_info");
      const v = this._dv();
      info = Object.freeze({
        wireFingerprintU64: v.getBigUint64(p, true),
        nBits: v.getUint32(p + 8, true),
        kBits: v.getUint32(p + 12, true),
        wireId: v.getUint32(p + 16, true),
        engineId: v.getUint32(p + 20, true),
        planBytes: v.getUint32(p + 24, true),
        scratchBytes: v.getUint32(p + 28, true),
        scratchBytesLowRam: v.getUint32(p + 32, true),
        scratchBytesGreedy: v.getUint32(p + 36, true),
      });
    } catch (err) {
      plan.free();
      throw err;
    }
    return {
      info,
      encode: (msg, out) => {
        this._enterOp();
        try {
          plan._ensureAlive();
          this._requireBuf(msg, packedBytes(k), "message");
          this._requireBuf(out, packedBytes(n), "codeword");
          this._check(this.exports.bobcat_encode_with_plan(plan.ptr, msg.ptr, out.ptr), "bobcat_encode_with_plan");
        } finally {
          this._leaveOp();
        }
      },
      decodeSoft: (llr, scratch, out, opts = {}) => {
        plan._ensureAlive();
        return this.#decodeSoft(plan.ptr, false, n, k, llr, scratch, out, opts);
      },
      decodeSoftQ8: (llr, scratch, out, opts = {}) => {
        plan._ensureAlive();
        return this.#decodeSoft(plan.ptr, true, n, k, llr, scratch, out, opts);
      },
      free: () => {
        if (this._busy) throw new Error("cannot free plan during decode");
        plan.free();
      },
    };
  }

  paramsValid(nBits, kBits) {
    this._ensureAlive();
    const n = assertSafeU32(nBits, "nBits");
    const k = assertSafeU32(kBits, "kBits");
    return Boolean(this.exports.bobcat_params_valid(n, k));
  }

  scratchBytes(nBits, kBits, effort = BobcatEffort.DEEP, flags = 0) {
    this._ensureAlive();
    const n = assertSafeU32(nBits, "nBits");
    const k = assertSafeU32(kBits, "kBits");
    const eff = assertSafeU32(effort, "effort");
    const fl = assertSafeU32(flags, "flags");
    return this.exports.bobcat_scratch_bytes(n, k, eff, fl) >>> 0;
  }

  allocAligned(byteLength) {
    this._ensureAlive();
    assertSafeU32(byteLength, "allocAligned byteLength", 0, 0x7fffff00);
    const allocLen = Math.max(64, byteLength);
    const raw = this.exports.malloc((allocLen + 64) >>> 0) >>> 0;
    if (raw === 0 || raw > 0xffffffff - (allocLen + 63)) {
      if (raw !== 0) this.exports.free(raw);
      throw new Error(`Bobcat WASM malloc(${allocLen + 64}) returned NULL or overflowed`);
    }
    const aligned = ((raw + 63) & ~63) >>> 0;
    this._u8().fill(0, aligned, aligned + allocLen);
    return new BobcatBuffer(this, raw, aligned, byteLength, allocLen);
  }

  allocScratch(nBits, kBits, effort = BobcatEffort.DEEP, flags = 0) {
    const req = this.scratchBytes(nBits, kBits, effort, flags);
    if (req === 0) {
      throw new RangeError(`Invalid Bobcat scratch parameters: nBits=${nBits}, kBits=${kBits}, effort=${effort}, flags=${flags}`);
    }
    return this.allocAligned(req);
  }

  encode(nBits, kBits, msgBuf, codewordBuf) {
    this._enterOp();
    try {
      const n = assertSafeU32(nBits, "nBits");
      const k = assertSafeU32(kBits, "kBits");
      const kBytes = packedBytes(k);
      const nBytes = packedBytes(n);
      this._requireBuf(msgBuf, kBytes, "encode msgBuf");
      this._requireBuf(codewordBuf, nBytes, "encode codewordBuf");
      this._check(this.exports.bobcat_encode(n, k, msgBuf.ptr, codewordBuf.ptr), "bobcat_encode");
    } finally {
      this._leaveOp();
    }
  }

  _stageKey16(key, dstPtr, label) {
    if (key instanceof BobcatBuffer) {
      this._requireBuf(key, BOBCAT_SIP40_KEY_BYTES, label);
      this._u8().set(key.u8.subarray(0, BOBCAT_SIP40_KEY_BYTES), dstPtr);
      return;
    }
    if (key instanceof Uint8Array) {
      if (key.byteLength < BOBCAT_SIP40_KEY_BYTES) {
        throw new RangeError(`${label}: expected >= 16 bytes, got ${key.byteLength}`);
      }
      this._u8().set(key.subarray(0, BOBCAT_SIP40_KEY_BYTES), dstPtr);
      return;
    }
    throw new TypeError(`${label}: expected Uint8Array or BobcatBuffer (16 bytes)`);
  }

  _stageKnownPtr(bufOrBytes, kBytes, stagingPtr, label) {
    if (bufOrBytes instanceof BobcatBuffer) {
      this._requireBuf(bufOrBytes, kBytes, label);
      return bufOrBytes.ptr;
    }
    if (bufOrBytes instanceof Uint8Array) {
      if (bufOrBytes.byteLength < kBytes) {
        throw new RangeError(`${label}: expected >= ${kBytes} bytes, got ${bufOrBytes.byteLength}`);
      }
      this._u8().set(bufOrBytes.subarray(0, kBytes), stagingPtr);
      return stagingPtr;
    }
    throw new TypeError(`${label}: expected BobcatBuffer or Uint8Array`);
  }

  _prepareDecodeOpts(n, k, opts) {
    if (opts !== null && opts !== undefined && typeof opts !== "object") {
      throw new TypeError("opts must be an object");
    }
    const o = opts ?? {};
    const effort = assertSafeU32(o.effort ?? BobcatEffort.DEEP, "opts.effort");
    const flags = assertSafeU32(o.flags ?? 0, "opts.flags");
    const maxVerifyCalls = assertSafeU32(o.maxVerifyCalls ?? BOBCAT_DEFAULT_VERIFY_CALLS, "opts.maxVerifyCalls");
    const isa = assertSafeU32(o.isa ?? BobcatIsa.AUTO, "opts.isa");

    const hasVerifyFn = o.verifyFn !== undefined && o.verifyFn !== null;
    const hasSip40 = o.sip40 !== undefined && o.sip40 !== null;
    if (hasVerifyFn && hasSip40) {
      throw new TypeError("opts.verifyFn and opts.sip40 are mutually exclusive");
    }

    let verifyCbIdx = 0;
    if (hasSip40) {
      if (typeof o.sip40 !== "object") {
        throw new TypeError("opts.sip40 must be { frameId, macKey, whitenKey }");
      }
      if (this._verifySlot === 0) {
        throw new Error("WASM indirect function table callback slot unavailable under current CSP");
      }
      this._activeSipN = n;
      this._activeSipFrameId = assertSafeU32(o.sip40.frameId ?? 0, "opts.sip40.frameId");
      this._stageKey16(o.sip40.macKey, this._macKeyPtr, "opts.sip40.macKey");
      this._stageKey16(o.sip40.whitenKey, this._whitenKeyPtr, "opts.sip40.whitenKey");
      this._activeVerifyMode = 1;
      this._activeVerifyFn = null;
      verifyCbIdx = this._verifySlot;
    } else if (hasVerifyFn) {
      if (typeof o.verifyFn !== "function") {
        throw new TypeError("opts.verifyFn must be a function (candBytes, kBits) => boolean");
      }
      if (this._verifySlot === 0) {
        throw new Error("WASM indirect function table callback slot unavailable under current CSP");
      }
      this._activeVerifyMode = 2;
      this._activeVerifyFn = o.verifyFn;
      verifyCbIdx = this._verifySlot;
    } else {
      this._activeVerifyMode = 0;
      this._activeVerifyFn = null;
    }

    const hasKnownMask = o.knownMask !== undefined && o.knownMask !== null;
    const hasKnownBits = o.knownBits !== undefined && o.knownBits !== null;
    if (hasKnownMask !== hasKnownBits) {
      this._check(BobcatStatus.ERR_INVALID_ARG, "bobcat_decode_opts_t(knownMask/knownBits)");
    }
    let knownMaskPtr = 0;
    let knownBitsPtr = 0;
    if (hasKnownMask) {
      const kBytes = packedBytes(k);
      if (kBytes > 8192) {
        this._check(BobcatStatus.ERR_INVALID_ARG, "bobcat_decode_opts_t(kBits)");
      }
      knownMaskPtr = this._stageKnownPtr(o.knownMask, kBytes, this._knownMaskPtr, "opts.knownMask");
      knownBitsPtr = this._stageKnownPtr(o.knownBits, kBytes, this._knownBitsPtr, "opts.knownBits");
    }

    const dv = this._dv();
    const p = this._optsPtr;
    dv.setUint32(p + 0, effort, true);
    dv.setUint32(p + 4, flags, true);
    dv.setUint32(p + 8, maxVerifyCalls, true);
    dv.setUint32(p + 12, isa, true);
    dv.setUint32(p + 16, verifyCbIdx, true);
    dv.setUint32(p + 20, 0, true);
    dv.setUint32(p + 24, knownMaskPtr, true);
    dv.setUint32(p + 28, knownBitsPtr, true);
    zeroBytes(this._u8(), this._diagPtr, 24);
    this._cbError = null;
    return p;
  }

  decodeSoft(nBits, kBits, llrBuf, scratchBuf, msgOutBuf, opts = {}) {
    return this.#decodeSoft(0, false, nBits, kBits, llrBuf, scratchBuf, msgOutBuf, opts);
  }

  decodeSoftQ8(nBits, kBits, llrBuf, scratchBuf, msgOutBuf, opts = {}) {
    return this.#decodeSoft(0, true, nBits, kBits, llrBuf, scratchBuf, msgOutBuf, opts);
  }

  #decodeSoft(plan, wide, nBits, kBits, llrBuf, scratchBuf, msgOutBuf, opts) {
    this._enterOp();
    try {
      const n = assertSafeU32(nBits, "nBits");
      const k = assertSafeU32(kBits, "kBits");
      this._requireBuf(llrBuf, wide ? 2 * n : n, wide ? "decodeSoftQ8 llrBuf" : "decodeSoft llrBuf");
      this._requireBuf(scratchBuf, 0, "decodeSoft scratchBuf");
      this._requireBuf(msgOutBuf, packedBytes(k), "decodeSoft msgOutBuf");
      const optsPtr = this._prepareDecodeOpts(n, k, opts);
      const op = plan
        ? (wide ? "bobcat_decode_soft_q8_with_plan" : "bobcat_decode_soft_with_plan")
        : (wide ? "bobcat_decode_soft_q8" : "bobcat_decode_soft");
      const decode = this.exports[op];
      const st = plan
        ? decode(plan, llrBuf.ptr, optsPtr, scratchBuf.ptr, scratchBuf.byteLength, msgOutBuf.ptr, this._diagPtr)
        : decode(n, k, llrBuf.ptr, optsPtr, scratchBuf.ptr, scratchBuf.byteLength, msgOutBuf.ptr, this._diagPtr);
      const cbErr = this._cbError;
      this._cbError = null;
      if (cbErr !== null) {
        throw cbErr.error;
      }
      const diag = packFecDiag(this._dv(), this._diagPtr);
      this._check(st, op, diag);
      return diag;
    } finally {
      this._activeVerifyMode = 0;
      this._activeVerifyFn = null;
      this._leaveOp();
    }
  }

  decodeHard(nBits, kBits, codewordBuf, scratchBuf, msgOutBuf, opts = {}) {
    this._enterOp();
    try {
      const n = assertSafeU32(nBits, "nBits");
      const k = assertSafeU32(kBits, "kBits");
      this._requireBuf(codewordBuf, packedBytes(n), "decodeHard codewordBuf");
      this._requireBuf(scratchBuf, 0, "decodeHard scratchBuf");
      this._requireBuf(msgOutBuf, packedBytes(k), "decodeHard msgOutBuf");
      const optsPtr = this._prepareDecodeOpts(n, k, opts);
      const st = this.exports.bobcat_decode_hard(
        n,
        k,
        codewordBuf.ptr,
        optsPtr,
        scratchBuf.ptr,
        scratchBuf.byteLength,
        msgOutBuf.ptr,
        this._diagPtr
      ) | 0;
      const cbErr = this._cbError;
      this._cbError = null;
      if (cbErr !== null) {
        throw cbErr.error;
      }
      const diag = packFecDiag(this._dv(), this._diagPtr);
      this._check(st, "bobcat_decode_hard", diag);
      return diag;
    } finally {
      this._activeVerifyMode = 0;
      this._activeVerifyFn = null;
      this._leaveOp();
    }
  }

  boxplusQ4I8(aQ4, bQ4) {
    this._ensureAlive();
    const a = assertSafeInt(aQ4, "aQ4", -128, 127);
    const b = assertSafeInt(bQ4, "bQ4", -128, 127);
    return (this.exports.bobcat_boxplus_q4_i8(a, b) << 24) >> 24;
  }

  boxplusQ4Array(aBuf, bBuf, count, outBuf) {
    this._enterOp();
    try {
      const cnt = assertSafeU32(count, "count", 0, 0x7fffff00);
      this._requireBuf(aBuf, cnt, "boxplusQ4Array aBuf");
      this._requireBuf(bBuf, cnt, "boxplusQ4Array bBuf");
      this._requireBuf(outBuf, cnt, "boxplusQ4Array outBuf");
      this._check(
        this.exports.bobcat_boxplus_q4_array(aBuf.ptr, bBuf.ptr, cnt, outBuf.ptr),
        "bobcat_boxplus_q4_array"
      );
    } finally {
      this._leaveOp();
    }
  }

  combineXorQ4(nBits, rxTargetBuf, rxXorBuf, partnerCodewordBuf, outLlrBuf) {
    this._enterOp();
    try {
      const n = assertSafeU32(nBits, "nBits");
      this._requireBuf(rxTargetBuf, n, "combineXorQ4 rxTargetBuf");
      this._requireBuf(rxXorBuf, n, "combineXorQ4 rxXorBuf");
      this._requireBuf(partnerCodewordBuf, packedBytes(n), "combineXorQ4 partnerCodewordBuf");
      this._requireBuf(outLlrBuf, n, "combineXorQ4 outLlrBuf");
      this._check(
        this.exports.bobcat_combine_xor_q4(
          n,
          rxTargetBuf.ptr,
          rxXorBuf.ptr,
          partnerCodewordBuf.ptr,
          outLlrBuf.ptr
        ),
        "bobcat_combine_xor_q4"
      );
    } finally {
      this._leaveOp();
    }
  }

  glareFilterQ4(rawSamplesQ3Buf, satMaskBuf, count, outLlrBuf) {
    this._enterOp();
    try {
      const cnt = assertSafeU32(count, "count", 0, 0x3fffffff);
      this._requireBuf(rawSamplesQ3Buf, cnt * 2, "glareFilterQ4 rawSamplesQ3Buf");
      let maskPtr = 0;
      if (satMaskBuf !== null && satMaskBuf !== undefined) {
        this._requireBuf(satMaskBuf, packedBytes(cnt), "glareFilterQ4 satMaskBuf");
        maskPtr = satMaskBuf.ptr;
      }
      this._requireBuf(outLlrBuf, cnt, "glareFilterQ4 outLlrBuf");
      this._check(
        this.exports.bobcat_glare_filter_q4(rawSamplesQ3Buf.ptr, maskPtr, cnt, outLlrBuf.ptr),
        "bobcat_glare_filter_q4"
      );
    } finally {
      this._leaveOp();
    }
  }

  glareFilterQuads224Q4(rawQ3Buf, satLsbBuf, validSymbols, outQ4Buf) {
    this._enterOp();
    try {
      const vs = assertSafeU32(validSymbols, "validSymbols", 0, 0x3fffffff);
      if (vs < 4 || vs > 224 || (vs & 3) !== 0) {
        this._check(BobcatStatus.ERR_INVALID_ARG, "bobcat_glare_filter_quads224_q4");
      }
      this._requireBuf(rawQ3Buf, vs * 2, "glareFilterQuads224Q4 rawQ3Buf");
      let satPtr = 0;
      if (satLsbBuf !== null && satLsbBuf !== undefined) {
        this._requireBuf(satLsbBuf, packedBytes(vs), "glareFilterQuads224Q4 satLsbBuf");
        satPtr = satLsbBuf.ptr;
      }
      this._requireBuf(outQ4Buf, vs, "glareFilterQuads224Q4 outQ4Buf");
      this._check(
        this.exports.bobcat_glare_filter_quads224_q4(rawQ3Buf.ptr, satPtr, vs, outQ4Buf.ptr),
        "bobcat_glare_filter_quads224_q4"
      );
    } finally {
      this._leaveOp();
    }
  }

  sip40Seal(nBits, kBits, frameId, macKey, whitenKey, payloadBuf, framedMsgOutBuf) {
    this._enterOp();
    try {
      const n = assertSafeU32(nBits, "nBits");
      const k = assertSafeU32(kBits, "kBits");
      const fid = assertSafeU32(frameId, "frameId");
      if (k <= BOBCAT_SIP40_TAG_BITS) {
        this._check(BobcatStatus.ERR_INVALID_ARG, "bobcat_sip40_seal");
      }
      this._stageKey16(macKey, this._macKeyPtr, "sip40Seal macKey");
      this._stageKey16(whitenKey, this._whitenKeyPtr, "sip40Seal whitenKey");
      this._requireBuf(payloadBuf, packedBytes(k - BOBCAT_SIP40_TAG_BITS), "sip40Seal payloadBuf");
      this._requireBuf(framedMsgOutBuf, packedBytes(k), "sip40Seal framedMsgOutBuf");
      this._check(
        this.exports.bobcat_sip40_seal(
          n,
          k,
          fid,
          this._macKeyPtr,
          this._whitenKeyPtr,
          payloadBuf.ptr,
          framedMsgOutBuf.ptr
        ),
        "bobcat_sip40_seal"
      );
    } finally {
      this._leaveOp();
    }
  }

  sip40Open(nBits, kBits, frameId, macKey, whitenKey, framedMsgBuf, payloadOutBuf = null) {
    this._enterOp();
    try {
      const n = assertSafeU32(nBits, "nBits");
      const k = assertSafeU32(kBits, "kBits");
      const fid = assertSafeU32(frameId, "frameId");
      if (k <= BOBCAT_SIP40_TAG_BITS) {
        this._check(BobcatStatus.ERR_INVALID_ARG, "bobcat_sip40_open");
      }
      this._stageKey16(macKey, this._macKeyPtr, "sip40Open macKey");
      this._stageKey16(whitenKey, this._whitenKeyPtr, "sip40Open whitenKey");
      this._requireBuf(framedMsgBuf, packedBytes(k), "sip40Open framedMsgBuf");
      let outPtr = 0;
      if (payloadOutBuf !== null && payloadOutBuf !== undefined) {
        this._requireBuf(payloadOutBuf, packedBytes(k - BOBCAT_SIP40_TAG_BITS), "sip40Open payloadOutBuf");
        outPtr = payloadOutBuf.ptr;
      }
      this._check(
        this.exports.bobcat_sip40_open(
          n,
          k,
          fid,
          this._macKeyPtr,
          this._whitenKeyPtr,
          framedMsgBuf.ptr,
          outPtr
        ),
        "bobcat_sip40_open"
      );
    } finally {
      this._leaveOp();
    }
  }
}

async function compileWasmSource(source, callerName) {
  if (source instanceof WebAssembly.Module) {
    return source;
  }
  if (source instanceof ArrayBuffer || ArrayBuffer.isView(source)) {
    return WebAssembly.compile(source);
  }
  if (typeof Response !== "undefined" && source instanceof Response) {
    if (!source.ok) {
      throw new Error(`${callerName} HTTP ${source.status} ${source.statusText}`);
    }
    return WebAssembly.compileStreaming(source);
  }
  throw new TypeError(`${callerName} expects a WebAssembly.Module, BufferSource, or Response`);
}

export async function loadBobcatWasm(source) {
  const mod = await compileWasmSource(source, "loadBobcatWasm");
  const instance = await WebAssembly.instantiate(mod, {});
  return new BobcatFecWasm(mod, instance);
}

export async function loadBobcatSoftDecisionWasm(source) {
  const mod = await compileWasmSource(source, "loadBobcatSoftDecisionWasm");
  const instance = await WebAssembly.instantiate(mod, {});
  return new BobcatSoftDecisionWasm(mod, instance);
}


export const softDecision = Object.freeze({
  BOBCAT_ABI_VERSION,
  BOBCAT_WORKSPACE_ALIGN,
  BOBCAT_MAX_WORDS,
  BOBCAT_MAX_SHORT_BATCH_LOOKS,
  BOBCAT_MAX_CANDIDATES,
  BOBCAT_MAX_OBSERVATIONS,
  BOBCAT_NO_INDEX,
  BOBCAT_EXPERIMENTAL_ADSB,
  BOBCAT_LOG_ZERO,
  BOBCAT_QR_MAX_DATA_BYTES,
  BOBCAT_QR_MAX_WORKSPACE_BYTES,
  BobcatStatus,
  BobcatIsa,
  BobcatCodec,
  BobcatVerifyModel,
  BobcatTailMode,
  BobcatResultKind,
  BobcatRsBasis,
  BobcatRsSoftMode,
  BobcatShortProfile,
  BobcatShortAlg,
  BobcatShortFlag,
  BobcatTermination,
  BobcatTrellisProfile,
  BobcatLineCode,
  BobcatOsdProfile,
  BobcatOsdFlag,
  BobcatLdpcGraph,
  BobcatVaraControl,
  BobcatVaraRate,
  BobcatHfRoundKind,
  BobcatRfidProfile,
  BobcatTpcProfile,
  BobcatQrEcLevel,
  BobcatQrInputKind,
  BobcatQrFlag,
  BobcatCheckFlag,
  BobcatVerifyFlag,
  decodedBytes,
  BobcatPlan,
  BobcatVaraSession,
  BobcatSoftDecisionWasm,
  loadBobcatSoftDecisionWasm,
});

/** readBytes(filename) returns a BufferSource, or null if the variant is absent. */
export async function loadBobcatWasmAuto(readBytes) {
  for (const tier of ["relaxed_simd128", "simd128", "scalar"]) {
    const bytes = await readBytes("bobcat_" + tier + ".wasm");
    if (bytes != null && WebAssembly.validate(bytes)) {
      return { tier, codec: await loadBobcatWasm(bytes) };
    }
  }
  throw new WebAssembly.CompileError("No compatible Bobcat module");
}

/** readBytes(filename) returns a BufferSource, or null if the variant is absent. */
export async function loadBobcatSoftDecisionWasmAuto(readBytes) {
  for (const tier of ["relaxed_simd128", "simd128", "scalar"]) {
    const bytes = await readBytes("bobcat_soft_decision_" + tier + ".wasm");
    if (bytes != null && WebAssembly.validate(bytes)) {
      return { tier, codec: await loadBobcatSoftDecisionWasm(bytes) };
    }
  }
  throw new WebAssembly.CompileError("No compatible BobcatSoftDecision module");
}

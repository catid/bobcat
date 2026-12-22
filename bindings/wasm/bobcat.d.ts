/**
 * TypeScript declarations for Bobcat Zero-Copy WebAssembly Bindings (BOBCAT_1.0 C99 ABI).
 */

export const BOBCAT_ABI_VERSION: 0x00010000;
export const BOBCAT_WORKSPACE_ALIGN: 64;
export const BOBCAT_MAX_WORDS: 4096;
export const BOBCAT_MAX_CANDIDATES: 64;
export const BOBCAT_MAX_OBSERVATIONS: 32768;
export const BOBCAT_NO_INDEX: number;
export const BOBCAT_EXPERIMENTAL_ADSB: 1;
export const BOBCAT_LOG_ZERO: bigint;

export const BobcatStatus: Readonly<Record<string, number>>;
export const BobcatIsa: Readonly<{
  AUTO: 0;
  SCALAR: 1;
  SSSE3: 2;
  AVX2: 3;
  AVX2_GFNI: 4;
  AVX512: 5;
  AVX512_GFNI: 6;
  NEON: 7;
  WASM_SIMD128: 8;
}>;
export const BobcatCodec: Readonly<{
  RS1B: 1;
  GOLAY_SHORT: 2;
  VITERBI_WAVA: 3;
  MLSE: 4;
  OSD: 5;
  LDPC_HF: 6;
  VARA_HF: 7;
  ADSB: 8;
  BLE: 9;
  RFID: 10;
}>;
export const BobcatRsBasis: Readonly<{ POLY: 0; CCSDS_DUAL: 1 }>;
export const BobcatRsSoftMode: Readonly<{ GMD_CHASE: 1; BIT_ERASURES: 2; GRAY_CHASE2: 3 }>;
export const BobcatShortProfile: Readonly<Record<string, number>>;
export const BobcatShortAlg: Readonly<{ ML: 1; CHASE: 2 }>;
export const BobcatShortFlag: Readonly<Record<string, number>>;
export const BobcatTermination: Readonly<{ ZERO_TAIL: 1; TRUNCATED: 2; TAIL_BITING: 3 }>;
export const BobcatTrellisProfile: Readonly<{ RAW: 0; M17_LSF: 1; CCSDS_RS: 2 }>;
export const BobcatLineCode: Readonly<{ FM0: 1; MILLER: 2 }>;
export const BobcatOsdProfile: Readonly<{ CUSTOM: 0; QR1H: 1; QR2H: 2; EBCH128: 3; IL2P15: 4 }>;
export const BobcatOsdFlag: Readonly<{ DMIN_TAIL: 1 }>;
export const BobcatLdpcGraph: Readonly<Record<string, number>>;
export const BobcatVaraControl: Readonly<{ WAVA: 1; EBCH: 2 }>;
export const BobcatVaraRate: Readonly<Record<string, number>>;
export const BobcatHfRoundKind: Readonly<{ DATA: 0; NAK: 1; ACK: 2 }>;
export const BobcatRfidProfile: Readonly<{ EPC: 1; QUERY: 2 }>;
export const BobcatCheckFlag: Readonly<Record<string, number>>;
export const BobcatVerifyFlag: Readonly<Record<string, number>>;

export interface BobcatVerifyPolicy {
  model?: number;
  tailMode?: number;
  llrScaleQ16?: number;
  esN0Q20?: number;
  faBits?: number;
  oddsBits?: number;
  looks?: number;
  requiredChecks?: number;
  calibrationId?: number;
  logH0H1Q16?: number;
}

export interface BobcatRxSpec {
  policy?: BobcatVerifyPolicy;
  dataBuf?: BobcatBuffer;
  dataPtr?: number;
  count: number;
  width?: 8 | 16;
  refBuf?: BobcatBuffer;
  refPtr?: number;
  refCount?: number;
  refWidth?: 8 | 16;
}

export interface BobcatVerifyResult {
  logPostRatio: bigint;
  accepted: number;
  candidateCount: number;
  pfaBoundLog2: number;
  flags: number;
  winner: number;
  residualRank: number;
}

export interface BobcatHardResult {
  status: number;
  kind: number;
  corrected: number;
  erasedUsed: number;
  failingWordIndex: number;
}

export interface BobcatSoftResult {
  verify: BobcatVerifyResult;
  bestMetric: bigint;
  secondMetric: bigint;
  kind: number;
  corrected: number;
  iterations: number;
  trials: number;
}

export interface BobcatShortBatchResult {
  verify: BobcatVerifyResult;
  bestMetric: bigint;
  secondMetric: bigint;
  llrMargin: bigint;
  hypothesisIndex: number;
  kind: number;
  corrected: number;
  effectiveLooks: number;
  polarityFlipped: number;
}

export interface BobcatGeometry {
  codec: number;
  minLooks: number;
  mandatoryChecks: number;
  maxBatch: number;
  dataBits: number;
  wireBits: number;
  dataBytes: number;
  wireBytes: number;
  workspaceBytes: number;
  planBytes: number;
}

export class BobcatError extends Error {
  readonly code: number;
}

export class BobcatBuffer {
  readonly ptr: number;
  readonly byteLength: number;
  readonly view: Uint8Array;
  readonly u8: Uint8Array;
  readonly i8: Int8Array;
  readonly i16: Int16Array | null;
  readonly u16: Uint16Array | null;
  readonly i32: Int32Array | null;
  readonly u32: Uint32Array | null;
  free(): void;
}

export class BobcatPlan {
  readonly ptr: number;
  readonly geometry: BobcatGeometry;
  readonly batch: number;
  readonly workspace: BobcatBuffer;
  encode(dataBuf: BobcatBuffer, codedBuf: BobcatBuffer, dataBytes?: number, codedBytes?: number): void;
  decode(
    receivedBuf: BobcatBuffer,
    decodedBuf: BobcatBuffer,
    erasedBuf?: BobcatBuffer | null,
    receivedBytes?: number,
    decodedBytes?: number
  ): BobcatHardResult[];
  decodeSoft(
    rxSpec: BobcatRxSpec,
    decodedBuf: BobcatBuffer,
    auxBuf?: BobcatBuffer | null,
    decodedBytes?: number
  ): BobcatSoftResult[];
  dispose(): void;
}

export class BobcatVaraSession {
  readonly statePtr: number;
  readonly workspace: BobcatBuffer;
  encode(roundObj: Record<string, number>, dataBuf: BobcatBuffer, txBuf: BobcatBuffer, dataBytes?: number, txBytes?: number): void;
  combine(roundObj: Record<string, number>, rxSpec: BobcatRxSpec): void;
  decode(outBuf: BobcatBuffer, outBytes?: number): BobcatSoftResult;
  ack(trustedPayloadBuf: BobcatBuffer, codedBuf: BobcatBuffer, payloadBytes?: number, codedBytes?: number): void;
  dispose(): void;
}

export class BobcatWasm {
  readonly module: WebAssembly.Module;
  readonly instance: WebAssembly.Instance;
  readonly exports: WebAssembly.Exports;
  readonly memory: WebAssembly.Memory;
  readonly abiVersion: number;
  readonly version: string;
  readonly detectedIsa: number;
  readonly workspaceAlignment: number;

  statusString(code: number): string;
  isaName(isa: number): string;
  allocAligned(byteLength: number): BobcatBuffer;
  quantize(
    sigma2Q20: number,
    samplesQ12Buf: BobcatBuffer,
    width: 8 | 16,
    outLlrsBuf: BobcatBuffer,
    sampleBytes?: number,
    outBytes?: number
  ): void;
  llrAccumulate(
    accumI16Buf: BobcatBuffer,
    frameI8Buf: BobcatBuffer,
    glareMaskU8Buf: BobcatBuffer | null,
    len: number,
    confidenceWeight: number
  ): void;
  llrFinalizeI8(accumI16Buf: BobcatBuffer, outI8Buf: BobcatBuffer, len: number): void;
  verify(
    policyObj: BobcatVerifyPolicy,
    evidenceObj: { flags?: number; omittedHi?: bigint; referenceLo?: bigint },
    candidates: ReadonlyArray<{
      logMassLo: bigint;
      logMassHi: bigint;
      index?: number;
      checked?: number;
      failed?: number;
      residualRank?: number;
    }>,
    workspaceBuf: BobcatBuffer
  ): BobcatVerifyResult;
  createPlan(codec: number, params: Record<string, unknown>, batch?: number, flags?: number): BobcatPlan;
  shortDecodeBatch(
    params: Record<string, unknown>,
    rxSpec: BobcatRxSpec,
    looks: number,
    workspaceBuf: BobcatBuffer,
    outDataBuf: BobcatBuffer,
    outDataBytes?: number,
    lookReportsBuf?: BobcatBuffer | null
  ): BobcatShortBatchResult;
  varaHfQrn(
    qrnParams: { symbols: number; tones: number; pilots: number; floorQ24: number; nominalQ24: number },
    residualsQ12Buf: BobcatBuffer,
    matchedQ12Buf: BobcatBuffer,
    varianceQ24Buf: BobcatBuffer,
    llrsQ8Buf: BobcatBuffer
  ): void;
  varaHfControlEncode(
    varaParams: Record<string, unknown>,
    roundObj: Record<string, number>,
    workspaceBuf: BobcatBuffer,
    codedBuf: BobcatBuffer,
    codedBytes?: number
  ): void;
  varaHfControlDecode(
    varaParams: Record<string, unknown>,
    rxSpec: BobcatRxSpec,
    workspaceBuf: BobcatBuffer
  ): { round: Record<string, number>; report: BobcatSoftResult };
  createVaraSession(varaParams: Record<string, unknown>, policyObj?: BobcatVerifyPolicy): BobcatVaraSession;
}

export function loadBobcatWasm(source: WebAssembly.Module | BufferSource | Response): Promise<BobcatWasm>;

/**
 * TypeScript declarations for Bobcat (BOBCAT_2.0) zero-copy WebAssembly bindings.
 */

export const BOBCAT_ABI_VERSION: 0x00020000;
export const BOBCAT_WORKSPACE_ALIGN: 64;
export const BOBCAT_MAX_WORDS: 4096;
export const BOBCAT_MAX_SHORT_BATCH_LOOKS: 1048576;
export const BOBCAT_MAX_CANDIDATES: 64;
export const BOBCAT_MAX_OBSERVATIONS: 65536;
export const BOBCAT_NO_INDEX: 0xffffffff;
export const BOBCAT_EXPERIMENTAL_ADSB: 0x00000001;
export const BOBCAT_LOG_ZERO: -9223372036854775808n;

export const BobcatStatus: Readonly<{
  OK: 0;
  ERR_REJECTED_UNVERIFIED: -1;
  ERR_UNCORRECTABLE: -2;
  ERR_INVALID_ARG: -3;
  ERR_BUFFER_TOO_SMALL: -4;
  ERR_WORKSPACE_TOO_SMALL: -5;
  ERR_UNALIGNED_WORKSPACE: -6;
  ERR_UNSUPPORTED_ISA: -7;
  ERR_EXPERIMENTAL_OPT_IN_REQUIRED: -8;
  ERR_UNSUPPORTED_PROFILE: -9;
  ERR_OVERLAP: -10;
  ERR_OVERFLOW: -11;
  ERR_BAD_STATE: -12;
  ERR_DUPLICATE: -13;
  ERR_NEED_MORE: -14;
  ERR_CALIBRATION: -15;
  ERR_INTERNAL: -16;
  ERR_ABI_MISMATCH: -17;
}>;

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
  TPC: 11;
  QR_MODEL2: 12;
}>;

export const BobcatVerifyModel: Readonly<{ SIGN: 1; REFERENCE: 2 }>;
export const BobcatTailMode: Readonly<{ ANALYTIC: 1; CELL: 2 }>;
export const BobcatResultKind: Readonly<{
  ORIGINAL_VALID: 1;
  ALGEBRAIC_CORRECTED: 2;
  SOFT_ML_CONFIRMED: 3;
  SOFT_LIST_CONFIRMED: 4;
  ERASURE_RECOVERED: 5;
}>;

export const BobcatRsBasis: Readonly<{ POLY: 0; CCSDS_DUAL: 1 }>;
export const BobcatRsSoftMode: Readonly<{ GMD_CHASE: 1; BIT_ERASURES: 2; GRAY_CHASE2: 3 }>;
export const BobcatShortProfile: Readonly<{
  M17: 1; POCSAG31: 2; POCSAG32: 3; BT15: 4; BT_HEC: 5;
  TC63: 6; P25_NID: 7; DMR_QR16: 8; QR_FORMAT: 9; QR_VERSION: 10;
}>;
export const BobcatShortAlg: Readonly<{ ML: 1; CHASE: 2 }>;
export const BobcatShortFlag: Readonly<{ POLARITY_INVARIANT: 1; ANTIPODAL_HALF_SPACE: 2; TC63_IGNORE_FILLER: 4 }>;
export const BobcatTermination: Readonly<{ ZERO_TAIL: 1; TRUNCATED: 2; TAIL_BITING: 3 }>;
export const BobcatTrellisProfile: Readonly<{ RAW: 0; M17_LSF: 1; CCSDS_RS: 2 }>;
export const BobcatLineCode: Readonly<{ FM0: 1; MILLER: 2 }>;
export const BobcatOsdProfile: Readonly<{ CUSTOM: 0; QR1H: 1; QR2H: 2; EBCH128: 3; IL2P15: 4 }>;
export const BobcatOsdFlag: Readonly<{ DMIN_TAIL: 1 }>;
export const BobcatLdpcGraph: Readonly<Record<string, number>>;
export const BobcatVaraControl: Readonly<{ WAVA: 1; EBCH: 2 }>;
export const BobcatVaraRate: Readonly<{ RATE_7_8: 0; RATE_3_4: 1; RATE_1_2: 2; RATE_1_3: 3; RATE_1_4: 4 }>;
export const BobcatHfRoundKind: Readonly<{ DATA: 0; NAK: 1; ACK: 2 }>;
export const BobcatRfidProfile: Readonly<{ EPC: 1; QUERY: 2 }>;
export const BobcatTpcProfile: Readonly<{
  P128X128: 1;
  P128X128_CRC32C: 2;
  P256X256: 3;
  P256X256_CRC32C: 4;
  EBCH_128X128: 1;
  EBCH_128X128_CRC32C: 2;
  EBCH_256X256: 3;
  EBCH_256X256_CRC32C: 4;
}>;
export const BobcatQrEcLevel: Readonly<{ L: 0; M: 1; Q: 2; H: 3 }>;
export const BobcatQrInputKind: Readonly<{ CODEWORD_LLRS: 0; GRID_LLRS: 1 }>;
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

export interface BobcatRxItemSpec {
  policy?: BobcatVerifyPolicy | null;
  dataBuf?: BobcatBuffer | null;
  dataPtr?: number;
  count: number;
  width?: 8 | 16;
  refBuf?: BobcatBuffer | null;
  refPtr?: number;
  refCount?: number;
  refWidth?: 8 | 16;
}

export type BobcatRxSpec = BobcatRxItemSpec | ReadonlyArray<BobcatRxItemSpec>;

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

export interface BobcatTpcParams {
  profile: number;
  halfIterations?: number;
  chaseBits?: number;
  flags?: number;
}

export interface BobcatQrModel2Params {
  version: number;
  ecLevel: number;
  maskPattern?: number;
  inputKind?: number;
  softMode?: number;
  flags?: number;
}

export interface BobcatQrModel2Geometry {
  dimension: number;
  totalBlocks: number;
  group1Blocks: number;
  group2Blocks: number;
  group1N: number;
  group1K: number;
  group2N: number;
  group2K: number;
  parityBytes: number;
  remainderBits: number;
  totalCodewords: number;
  dataBytes: number;
  expectedLlrCount: number;
  workspaceBytes: number;
}

export function packVerifyResult(dv: DataView, off: number): BobcatVerifyResult;
export function packHardResult(dv: DataView, off: number): BobcatHardResult;
export function packSoftResult(dv: DataView, off: number): BobcatSoftResult;
export function packShortBatchResult(dv: DataView, off: number): BobcatShortBatchResult;

export class BobcatError extends Error {
  readonly code: number;
  readonly op: string;
  readonly softDiag: BobcatSoftResult | null;
  readonly hardDiag: BobcatHardResult[] | null;
  readonly diag: BobcatSoftResult | BobcatHardResult[] | null;
  readonly verify: BobcatVerifyResult | null;
  constructor(
    code: number,
    message: string,
    op: string,
    diag?: BobcatSoftResult | BobcatHardResult[] | null
  );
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
  combine(roundObj: Record<string, number>, rxSpec: BobcatRxItemSpec): void;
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

  dispose(): void;
  statusString(code: number): string;
  isaName(isa: number): string;
  workspaceSoftDiag(workspaceBuf: BobcatBuffer): BobcatSoftResult | null;
  softDiag(workspaceBuf: BobcatBuffer): BobcatSoftResult | null;
  workspaceHardDiag(workspaceBuf: BobcatBuffer): BobcatHardResult[] | null;
  hardDiag(workspaceBuf: BobcatBuffer): BobcatHardResult[] | null;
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
    rxSpec: BobcatRxItemSpec,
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
    rxSpec: BobcatRxItemSpec,
    workspaceBuf: BobcatBuffer
  ): { round: Record<string, number>; report: BobcatSoftResult };
  createVaraSession(varaParams: Record<string, unknown>, policyObj?: BobcatVerifyPolicy): BobcatVaraSession;
  tpcWorkspaceBytes(tpcParams: BobcatTpcParams): number;
  tpcEncode(
    tpcParams: BobcatTpcParams,
    dataBuf: BobcatBuffer,
    workspaceBuf: BobcatBuffer,
    codewordBuf: BobcatBuffer,
    dataBytes?: number,
    codewordBytes?: number
  ): void;
  tpcDecode(
    tpcParams: BobcatTpcParams,
    receivedBuf: BobcatBuffer,
    workspaceBuf: BobcatBuffer,
    outDataBuf: BobcatBuffer,
    receivedBytes?: number,
    outDataBytes?: number
  ): BobcatHardResult;
  tpcDecodeSoft(
    tpcParams: BobcatTpcParams,
    rxSpec: BobcatRxItemSpec,
    workspaceBuf: BobcatBuffer,
    outDataBuf: BobcatBuffer,
    outDataBytes?: number
  ): BobcatSoftResult;
  qrModel2Geometry(qrParams: BobcatQrModel2Params): BobcatQrModel2Geometry;
  qrModel2Encode(
    qrParams: BobcatQrModel2Params,
    dataBuf: BobcatBuffer,
    workspaceBuf: BobcatBuffer,
    outputBuf: BobcatBuffer,
    dataBytes?: number,
    outputBytes?: number
  ): void;
  qrModel2DecodeSoft(
    qrParams: BobcatQrModel2Params,
    rxSpec: BobcatRxItemSpec,
    workspaceBuf: BobcatBuffer,
    outDataBuf: BobcatBuffer,
    outDataBytes?: number
  ): BobcatSoftResult;
}

export function loadBobcatWasm(source: WebAssembly.Module | BufferSource | Response): Promise<BobcatWasm>;

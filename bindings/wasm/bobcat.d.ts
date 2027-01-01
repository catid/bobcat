/**
 * TypeScript declarations for Bobcat 2.0.0 zero-copy WebAssembly bindings:
 *   - Primary `loadBobcatWasm` (`BobcatFecWasm`, `BOBCAT_2.0`, 26 C99 exports)
 *   - Companion `loadBobcatSoftDecisionWasm` (`BobcatSoftDecisionWasm` / `softDecision`,
 *     `BOBCAT_SOFT_DECISION_1.0`, 67 C99 exports)
 */

export const BOBCAT_ABI_VERSION: 0x00020000;
export const BOBCAT_SD_ABI_VERSION: 0x00010000;
export const BOBCAT_WORKSPACE_ALIGN: 64;
export const BOBCAT_MAX_N_BITS: 65536;
export const BOBCAT_DEFAULT_VERIFY_CALLS: 64;
export const BOBCAT_SIP40_TAG_BITS: 40;
export const BOBCAT_SIP40_KEY_BYTES: 16;
export const BOBCAT_MAX_WORDS: 4096;
export const BOBCAT_MAX_SHORT_BATCH_LOOKS: 1048576;
export const BOBCAT_MAX_CANDIDATES: 64;
export const BOBCAT_MAX_OBSERVATIONS: 65536;
export const BOBCAT_NO_INDEX: 0xffffffff;
export const BOBCAT_EXPERIMENTAL_ADSB: 0x00000001;
export const BOBCAT_LOG_ZERO: -9223372036854775808n;
export const BOBCAT_QR_MAX_DATA_BYTES: 2956;
export const BOBCAT_QR_MAX_WORKSPACE_BYTES: 720896;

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
  ERR_BUDGET_EXHAUSTED: -18;
}>;

export const BobcatEffort: Readonly<{
  ULTRA_FAST: 0;
  FAST: 1;
  BALANCED: 2;
  DEEP: 3;
}>;

export const BobcatDecodeFlag: Readonly<{
  LOW_RAM_32K: 1;
  ALLOW_UNVERIFIED: 2;
  GREEDY_ONLY: 4;
}>;

export const BobcatDiagFlag: Readonly<{
  VERIFIED: 1;
  UNVERIFIED_BEST: 2;
  LOW_RAM_32K: 4;
  BUDGET_HIT: 8;
}>;

export function packedBytes(bits: number): number;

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
  M17: 1;
  POCSAG31: 2;
  POCSAG32: 3;
  BT15: 4;
  BT_HEC: 5;
  TC63: 6;
  P25_NID: 7;
  DMR_QR16: 8;
  QR_FORMAT: 9;
  QR_VERSION: 10;
}>;
export const BobcatShortAlg: Readonly<{ ML: 1; CHASE: 2 }>;
export const BobcatShortFlag: Readonly<{
  POLARITY_INVARIANT: 1;
  ANTIPODAL_HALF_SPACE: 2;
  TC63_IGNORE_FILLER: 4;
}>;
export const BobcatTermination: Readonly<{ ZERO_TAIL: 1; TRUNCATED: 2; TAIL_BITING: 3 }>;
export const BobcatTrellisProfile: Readonly<{ RAW: 0; M17_LSF: 1; CCSDS_RS: 2 }>;
export const BobcatLineCode: Readonly<{ FM0: 1; MILLER: 2 }>;
export const BobcatOsdProfile: Readonly<{ CUSTOM: 0; QR1H: 1; QR2H: 2; EBCH128: 3; IL2P15: 4 }>;
export const BobcatOsdFlag: Readonly<{ DMIN_TAIL: 1 }>;
export const BobcatLdpcGraph: Readonly<{
  FT8: 1;
  MSK80: 2;
  MSK90: 3;
  FST101: 4;
  FST74: 5;
  TC128: 6;
  TC256: 7;
  TC512: 8;
  HRA56: 9;
  HRA112: 10;
  C2_128_256: 11;
  C2_256_512: 12;
  HRAB396: 13;
  H2064_516: 14;
  C2_1024_2048: 15;
  C2_4096_8192: 16;
  DATAC0: 17;
  DATAC1: 18;
  DATAC3: 19;
  DATAC4: 20;
  DATAC13: 21;
  C2_2020: 22;
}>;
export const BobcatVaraControl: Readonly<{ WAVA: 1; EBCH: 2 }>;
export const BobcatVaraRate: Readonly<{
  RATE_7_8: 0;
  RATE_3_4: 1;
  RATE_1_2: 2;
  RATE_1_3: 3;
  RATE_1_4: 4;
}>;
export const BobcatHfRoundKind: Readonly<{ DATA: 0; NAK: 1; ACK: 2 }>;
export const BobcatRfidProfile: Readonly<{ EPC: 1; QUERY: 2 }>;
export const BobcatTpcProfile: Readonly<{
  P128X128: 1;
  P128X128_CRC32C: 2;
  P256X256: 3;
  P256X256_CRC32C: 4;
}>;
export const BobcatQrEcLevel: Readonly<{ L: 0; M: 1; Q: 2; H: 3 }>;
export const BobcatQrInputKind: Readonly<{ CODEWORD_LLRS: 0; GRID_LLRS: 1 }>;
export const BobcatQrFlag: Readonly<{ AUTO_FORMAT: 1 }>;
export const BobcatCheckFlag: Readonly<{
  SYNDROME: 1;
  CRC: 2;
  PARITY: 4;
  SYNC: 8;
  SYNTAX: 16;
  TRACK: 32;
  SESSION: 64;
  REENCODE: 128;
}>;
export const BobcatVerifyFlag: Readonly<{
  H0: 1;
  NP_PASS: 2;
  FORNEY_PASS: 4;
  CHECKS_PASS: 8;
  TAIL_BOUND: 16;
  COMPLETE: 32;
  CALIBRATED: 64;
  TIE: 128;
  CLAMPED: 256;
  FOLDED: 512;
  EXPERIMENTAL: 1024;
  ERASURE: 2048;
  POLARITY_FLIPPED: 4096;
}>;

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

export interface BobcatRs1bParams {
  n: number;
  k: number;
  polynomial: number;
  fcr?: number;
  prim?: number;
  basis?: number;
  softMode?: number;
}

export interface BobcatGolayShortParams {
  profile: number;
  algorithm?: number;
  uap?: number;
  flags?: number;
  copies?: number;
  cosetMask?: bigint;
}

export interface BobcatViterbiWavaParams {
  constraint?: number;
  dataBits?: number;
  g0?: number;
  g1?: number;
  invert?: number;
  termination?: number;
  puncture?: bigint;
  period?: number;
  list?: number;
  profile?: number;
  interleave?: number;
  startState?: number;
}

export interface BobcatMlseParams {
  lineCode: number;
  dataBits: number;
  m: number;
  list?: number;
  lastLevel?: number;
  lastBit?: number;
}

export interface BobcatOsdParams {
  profile: number;
  order: number;
  n?: number;
  k?: number;
  flags?: number;
  generatorBuf?: BobcatBuffer | null;
  generatorPtr?: number;
  generatorBytes?: number;
}

export interface BobcatLdpcHfParams {
  graph: number;
  iterations?: number;
  order?: number;
  foldCrc?: number;
}

export interface BobcatVaraHfParams {
  k: number;
  rate: number;
  control?: number;
  session?: number;
  sequence?: number;
}

export interface BobcatVaraRound {
  kind?: number;
  rv?: number;
  repeat?: number;
  session?: number;
  sequence?: number;
  k?: number;
  rate?: number;
}

export interface BobcatDecodedVaraRound {
  kind: number;
  rv: number;
  repeat: number;
  session: number;
  sequence: number;
  k: number;
  rate: number;
}

export interface BobcatAdsbParams {
  flags?: number;
  knownAddress?: number;
  trackConfirmed?: number;
  burstStart?: number;
  burstBits?: number;
}

export interface BobcatBleParams {
  spreading: number;
  pduBits: number;
  accessAddress: number;
  crcInit: number;
  channel: number;
  list?: number;
}

export interface BobcatRfidLineParams {
  lineCode?: number;
  dataBits?: number;
  m?: number;
  list?: number;
  lastLevel?: number;
  lastBit?: number;
}

export interface BobcatRfidParams {
  profile: number;
  line?: BobcatRfidLineParams;
}

export interface BobcatTpcParams {
  profile: number;
  halfIterations?: number;
  chaseBits?: number;
  flags?: number;
}

export interface BobcatQrModel2Params {
  version?: number;
  ecLevel?: number;
  maskPattern?: number;
  inputKind?: number;
  softMode?: number;
  flags?: number;
}

export type BobcatCodecParams =
  | BobcatRs1bParams
  | BobcatGolayShortParams
  | BobcatViterbiWavaParams
  | BobcatMlseParams
  | BobcatOsdParams
  | BobcatLdpcHfParams
  | BobcatVaraHfParams
  | BobcatAdsbParams
  | BobcatBleParams
  | BobcatRfidParams
  | BobcatTpcParams
  | BobcatQrModel2Params;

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

export interface BobcatFecDiag {
  verifyCalls: number;
  subblocks: number;
  subblocksVerified: number;
  effortUsed: number;
  isaUsed: number;
  flagsOut: number;
}

export interface BobcatSip40Opts {
  frameId?: number;
  macKey: Uint8Array | BobcatBuffer;
  whitenKey: Uint8Array | BobcatBuffer;
}

export interface BobcatDecodeOpts {
  effort?: number;
  flags?: number;
  maxVerifyCalls?: number;
  isa?: number;
  verifyFn?: ((candidateMsgBytes: Uint8Array, kBits: number) => boolean) | null;
  sip40?: BobcatSip40Opts | null;
  knownMask?: Uint8Array | BobcatBuffer | null;
  knownBits?: Uint8Array | BobcatBuffer | null;
}

export function decodedBytes(geometry: BobcatGeometry): number;
export function packFecDiag(dv: DataView, off: number): BobcatFecDiag;
export function packVerifyResult(dv: DataView, off: number): BobcatVerifyResult;
export function packHardResult(dv: DataView, off: number): BobcatHardResult;
export function packSoftResult(dv: DataView, off: number): BobcatSoftResult;
export function packShortBatchResult(dv: DataView, off: number): BobcatShortBatchResult;

export class BobcatError extends Error {
  readonly code: number;
  readonly op: string;
  readonly fecDiag: BobcatFecDiag | null;
  readonly softDiag: BobcatSoftResult | null;
  readonly hardDiag: BobcatHardResult[] | null;
  readonly diag: BobcatFecDiag | BobcatSoftResult | BobcatHardResult[] | null;
  readonly verify: BobcatVerifyResult | null;
  constructor(
    code: number,
    message: string,
    op: string,
    diag?: BobcatFecDiag | BobcatSoftResult | BobcatHardResult[] | null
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
  encode(roundObj: BobcatVaraRound, dataBuf: BobcatBuffer, txBuf: BobcatBuffer, dataBytes?: number, txBytes?: number): void;
  combine(roundObj: BobcatVaraRound, rxSpec: BobcatRxItemSpec): void;
  decode(outBuf: BobcatBuffer, outBytes?: number): BobcatSoftResult;
  ack(trustedPayloadBuf: BobcatBuffer, codedBuf: BobcatBuffer, payloadBytes?: number, codedBytes?: number): void;
  dispose(): void;
}

export class BobcatSoftDecisionWasm {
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
  createPlan(codec: typeof BobcatCodec.RS1B, params: BobcatRs1bParams, batch?: number, flags?: number): BobcatPlan;
  createPlan(codec: typeof BobcatCodec.GOLAY_SHORT, params: BobcatGolayShortParams, batch?: number, flags?: number): BobcatPlan;
  createPlan(codec: typeof BobcatCodec.VITERBI_WAVA, params: BobcatViterbiWavaParams, batch?: number, flags?: number): BobcatPlan;
  createPlan(codec: typeof BobcatCodec.MLSE, params: BobcatMlseParams, batch?: number, flags?: number): BobcatPlan;
  createPlan(codec: typeof BobcatCodec.OSD, params: BobcatOsdParams, batch?: number, flags?: number): BobcatPlan;
  createPlan(codec: typeof BobcatCodec.LDPC_HF, params: BobcatLdpcHfParams, batch?: number, flags?: number): BobcatPlan;
  createPlan(codec: typeof BobcatCodec.VARA_HF, params: BobcatVaraHfParams, batch?: number, flags?: number): BobcatPlan;
  createPlan(codec: typeof BobcatCodec.ADSB, params: BobcatAdsbParams, batch?: number, flags?: number): BobcatPlan;
  createPlan(codec: typeof BobcatCodec.BLE, params: BobcatBleParams, batch?: number, flags?: number): BobcatPlan;
  createPlan(codec: typeof BobcatCodec.RFID, params: BobcatRfidParams, batch?: number, flags?: number): BobcatPlan;
  createPlan(codec: typeof BobcatCodec.TPC, params: BobcatTpcParams, batch?: number, flags?: number): BobcatPlan;
  createPlan(codec: typeof BobcatCodec.QR_MODEL2, params: BobcatQrModel2Params, batch?: number, flags?: number): BobcatPlan;
  createPlan(codec: number, params: BobcatCodecParams, batch?: number, flags?: number): BobcatPlan;
  shortDecodeBatch(
    params: BobcatGolayShortParams,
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
    varaParams: BobcatVaraHfParams,
    roundObj: BobcatVaraRound,
    workspaceBuf: BobcatBuffer,
    codedBuf: BobcatBuffer,
    codedBytes?: number
  ): void;
  varaHfControlDecode(
    varaParams: BobcatVaraHfParams,
    rxSpec: BobcatRxItemSpec,
    workspaceBuf: BobcatBuffer
  ): { round: BobcatDecodedVaraRound; report: BobcatSoftResult };
  createVaraSession(varaParams: BobcatVaraHfParams, policyObj?: BobcatVerifyPolicy): BobcatVaraSession;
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

export interface BobcatFecPlanInfo {
  readonly wireFingerprintU64: bigint;
  readonly nBits: number;
  readonly kBits: number;
  readonly wireId: number;
  readonly engineId: number;
  readonly planBytes: number;
  readonly scratchBytes: number;
  readonly scratchBytesLowRam: number;
  readonly scratchBytesGreedy: number;
}

export class BobcatFecWasm {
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
  packedBytes(bits: number): number;
  wireFingerprint(nBits: number, kBits: number): bigint;
  createFecPlan(nBits: number, kBits: number): {
    readonly info: BobcatFecPlanInfo;
    encode(msg: BobcatBuffer, out: BobcatBuffer): void;
    decodeSoftQ8(llr: BobcatBuffer, scratch: BobcatBuffer, out: BobcatBuffer, opts?: BobcatDecodeOpts): BobcatFecDiag;
    decodeSoft(llr: BobcatBuffer, scratch: BobcatBuffer, out: BobcatBuffer, opts?: BobcatDecodeOpts): BobcatFecDiag;
    free(): void;
  };
  paramsValid(nBits: number, kBits: number): boolean;
  scratchBytes(nBits: number, kBits: number, effort?: number, flags?: number): number;
  allocAligned(byteLength: number): BobcatBuffer;
  allocScratch(nBits: number, kBits: number, effort?: number, flags?: number): BobcatBuffer;
  encode(nBits: number, kBits: number, msgBuf: BobcatBuffer, codewordBuf: BobcatBuffer): void;
  decodeSoft(
    nBits: number,
    kBits: number,
    llrBuf: BobcatBuffer,
    scratchBuf: BobcatBuffer,
    msgOutBuf: BobcatBuffer,
    opts?: BobcatDecodeOpts
  ): BobcatFecDiag;
  decodeSoftQ8(
    nBits: number,
    kBits: number,
    llrBuf: BobcatBuffer,
    scratchBuf: BobcatBuffer,
    msgOutBuf: BobcatBuffer,
    opts?: BobcatDecodeOpts
  ): BobcatFecDiag;
  decodeHard(
    nBits: number,
    kBits: number,
    codewordBuf: BobcatBuffer,
    scratchBuf: BobcatBuffer,
    msgOutBuf: BobcatBuffer,
    opts?: BobcatDecodeOpts
  ): BobcatFecDiag;
  boxplusQ4I8(aQ4: number, bQ4: number): number;
  boxplusQ4Array(aBuf: BobcatBuffer, bBuf: BobcatBuffer, count: number, outBuf: BobcatBuffer): void;
  combineXorQ4(
    nBits: number,
    rxTargetBuf: BobcatBuffer,
    rxXorBuf: BobcatBuffer,
    partnerCodewordBuf: BobcatBuffer,
    outLlrBuf: BobcatBuffer
  ): void;
  glareFilterQ4(
    rawSamplesQ3Buf: BobcatBuffer,
    satMaskBuf: BobcatBuffer | null,
    count: number,
    outLlrBuf: BobcatBuffer
  ): void;
  glareFilterQuads224Q4(
    rawQ3Buf: BobcatBuffer,
    satLsbBuf: BobcatBuffer | null,
    validSymbols: number,
    outQ4Buf: BobcatBuffer
  ): void;
  sip40Seal(
    nBits: number,
    kBits: number,
    frameId: number,
    macKey: Uint8Array | BobcatBuffer,
    whitenKey: Uint8Array | BobcatBuffer,
    payloadBuf: BobcatBuffer,
    framedMsgOutBuf: BobcatBuffer
  ): void;
  sip40Open(
    nBits: number,
    kBits: number,
    frameId: number,
    macKey: Uint8Array | BobcatBuffer,
    whitenKey: Uint8Array | BobcatBuffer,
    framedMsgBuf: BobcatBuffer,
    payloadOutBuf?: BobcatBuffer | null
  ): void;
}


export function loadBobcatWasm(source: WebAssembly.Module | BufferSource | Response): Promise<BobcatFecWasm>;
export function loadBobcatSoftDecisionWasm(
  source: WebAssembly.Module | BufferSource | Response
): Promise<BobcatSoftDecisionWasm>;

export const softDecision: Readonly<{
  BOBCAT_ABI_VERSION: typeof BOBCAT_SD_ABI_VERSION;
  BOBCAT_WORKSPACE_ALIGN: typeof BOBCAT_WORKSPACE_ALIGN;
  BobcatStatus: typeof BobcatStatus;
  BobcatIsa: typeof BobcatIsa;
  BobcatCodec: typeof BobcatCodec;
  BobcatPlan: typeof BobcatPlan;
  BobcatVaraSession: typeof BobcatVaraSession;
  BobcatSoftDecisionWasm: typeof BobcatSoftDecisionWasm;
  loadBobcatSoftDecisionWasm: typeof loadBobcatSoftDecisionWasm;
}>;

/** Return null from readBytes for a tier that is not installed. */
export function loadBobcatWasmAuto(
  readBytes: (filename: string) => ArrayBuffer | Uint8Array | null | PromiseLike<ArrayBuffer | Uint8Array | null>
): Promise<{ tier: "relaxed_simd128" | "simd128" | "scalar"; codec: BobcatFecWasm }>;

/** Return null from readBytes for a tier that is not installed. */
export function loadBobcatSoftDecisionWasmAuto(
  readBytes: (filename: string) => ArrayBuffer | Uint8Array | null | PromiseLike<ArrayBuffer | Uint8Array | null>
): Promise<{ tier: "relaxed_simd128" | "simd128" | "scalar"; codec: BobcatSoftDecisionWasm }>;

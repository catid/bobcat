//! Low-level C99 FFI bindings to all 26 `BOBCAT_2.0` Bit-FEC exports in `include/bobcat/bobcat.h`
//! and (with the default `soft-decision` feature) all 67 `BOBCAT_SOFT_DECISION_1.0` exports in
//! `include/bobcat/soft_decision.h`.
#![allow(non_camel_case_types)]
#![allow(clippy::missing_safety_doc)]

use core::ffi::{c_char, c_void};
use core::mem::{align_of, offset_of, size_of};

pub const BOBCAT_VERSION_MAJOR: u32 = 2;
pub const BOBCAT_VERSION_MINOR: u32 = 0;
pub const BOBCAT_VERSION_PATCH: u32 = 0;
pub const BOBCAT_ABI_VERSION: u32 = 0x0002_0000;
pub const BOBCAT_SD_ABI_VERSION: u32 = 0x0001_0000;
pub const BOBCAT_SD_VERSION_MAJOR: u32 = 1;
pub const BOBCAT_SD_VERSION_MINOR: u32 = 0;
pub const BOBCAT_SD_VERSION_PATCH: u32 = 0;
pub const BOBCAT_WORKSPACE_ALIGN: usize = 64;
pub const BOBCAT_MAX_N_BITS: u32 = 65536;
pub const BOBCAT_DEFAULT_VERIFY_CALLS: u32 = 64;
pub const BOBCAT_SIP40_TAG_BITS: u32 = 40;
pub const BOBCAT_SIP40_KEY_BYTES: usize = 16;
pub const BOBCAT_MAX_WORDS: u32 = 4096;
pub const BOBCAT_MAX_CANDIDATES: u32 = 64;
pub const BOBCAT_MAX_OBSERVATIONS: u32 = 65536;
pub const BOBCAT_LOG_ZERO: i64 = i64::MIN;
pub const BOBCAT_NO_INDEX: u32 = u32::MAX;
pub const BOBCAT_EXPERIMENTAL_ADSB: u32 = 0x0000_0001;
pub const BOBCAT_GOLAY24_COSET_BALANCED: u64 = 0x0000_0000_0020_8104;

// bobcat_status_t (4-byte C enum)
pub type bobcat_status_t = i32;
pub const BOBCAT_OK: bobcat_status_t = 0;
pub const BOBCAT_ERR_REJECTED_UNVERIFIED: bobcat_status_t = -1;
pub const BOBCAT_ERR_UNCORRECTABLE: bobcat_status_t = -2;
pub const BOBCAT_ERR_INVALID_ARG: bobcat_status_t = -3;
pub const BOBCAT_ERR_BUFFER_TOO_SMALL: bobcat_status_t = -4;
pub const BOBCAT_ERR_WORKSPACE_TOO_SMALL: bobcat_status_t = -5;
pub const BOBCAT_ERR_UNALIGNED_WORKSPACE: bobcat_status_t = -6;
pub const BOBCAT_ERR_UNSUPPORTED_ISA: bobcat_status_t = -7;
pub const BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED: bobcat_status_t = -8;
pub const BOBCAT_ERR_UNSUPPORTED_PROFILE: bobcat_status_t = -9;
pub const BOBCAT_ERR_OVERLAP: bobcat_status_t = -10;
pub const BOBCAT_ERR_OVERFLOW: bobcat_status_t = -11;
pub const BOBCAT_ERR_BAD_STATE: bobcat_status_t = -12;
pub const BOBCAT_ERR_DUPLICATE: bobcat_status_t = -13;
pub const BOBCAT_ERR_NEED_MORE: bobcat_status_t = -14;
pub const BOBCAT_ERR_CALIBRATION: bobcat_status_t = -15;
pub const BOBCAT_ERR_INTERNAL: bobcat_status_t = -16;
pub const BOBCAT_ERR_ABI_MISMATCH: bobcat_status_t = -17;
pub const BOBCAT_ERR_BUDGET_EXHAUSTED: bobcat_status_t = -18;

pub type bobcat_wire_t = u32;
pub const BOBCAT_WIRE_INVALID: bobcat_wire_t = 0;
pub const BOBCAT_WIRE_IDENTITY: bobcat_wire_t = 1;
pub const BOBCAT_WIRE_REPETITION: bobcat_wire_t = 2;
pub const BOBCAT_WIRE_SPC: bobcat_wire_t = 3;
pub const BOBCAT_WIRE_FWHT: bobcat_wire_t = 4;
pub const BOBCAT_WIRE_ALGEBRAIC: bobcat_wire_t = 5;
pub const BOBCAT_WIRE_TRELLIS: bobcat_wire_t = 6;
pub const BOBCAT_WIRE_RATES: bobcat_wire_t = 7;
pub const BOBCAT_WIRE_HIGH: bobcat_wire_t = 8;

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, Eq, PartialEq)]
pub struct bobcat_plan_info_t {
    pub wire_fingerprint_u64: u64,
    pub n_bits: u32,
    pub k_bits: u32,
    pub wire_id: bobcat_wire_t,
    pub engine_id: u32,
    pub plan_bytes: u32,
    pub scratch_bytes: u32,
    pub scratch_bytes_low_ram: u32,
    pub scratch_bytes_greedy: u32,
}

// bobcat_effort_t & BOBCAT_2.0 Bit-FEC decode/diag flags
pub type bobcat_effort_t = u32;
pub const BOBCAT_EFFORT_ULTRA_FAST: bobcat_effort_t = 0;
pub const BOBCAT_EFFORT_FAST: bobcat_effort_t = 1;
pub const BOBCAT_EFFORT_BALANCED: bobcat_effort_t = 2;
pub const BOBCAT_EFFORT_DEEP: bobcat_effort_t = 3;

pub const BOBCAT_FLAG_LOW_RAM_32K: u32 = 1 << 0;
pub const BOBCAT_FLAG_ALLOW_UNVERIFIED: u32 = 1 << 1;
pub const BOBCAT_FLAG_GREEDY_ONLY: u32 = 1 << 2;

pub const BOBCAT_DIAG_FLAG_VERIFIED: u32 = 1 << 0;
pub const BOBCAT_DIAG_FLAG_UNVERIFIED_BEST: u32 = 1 << 1;
pub const BOBCAT_DIAG_FLAG_LOW_RAM_32K: u32 = 1 << 2;
pub const BOBCAT_DIAG_FLAG_BUDGET_HIT: u32 = 1 << 3;

pub type bobcat_verify_fn = Option<
    unsafe extern "C" fn(
        candidate_msg_bytes: *const u8,
        k_bits: u32,
        verify_ctx: *mut c_void,
    ) -> bool,
>;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct bobcat_decode_opts_t {
    pub effort: bobcat_effort_t,
    pub flags: u32,
    pub max_verify_calls: u32,
    pub isa: bobcat_isa_t,
    pub verify_cb: bobcat_verify_fn,
    pub verify_ctx: *mut c_void,
    pub known_mask: *const u8,
    pub known_bits: *const u8,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_diag_t {
    pub verify_calls: u32,
    pub subblocks: u32,
    pub subblocks_verified: u32,
    pub effort_used: bobcat_effort_t,
    pub isa_used: bobcat_isa_t,
    pub flags_out: u32,
}

#[inline]
pub const fn bobcat_packed_bytes(bits: u32) -> usize {
    ((bits as usize) + 7usize) >> 3
}

#[inline]
pub const fn bobcat_decode_opts_default() -> bobcat_decode_opts_t {
    bobcat_decode_opts_t {
        effort: BOBCAT_EFFORT_DEEP,
        flags: 0,
        max_verify_calls: BOBCAT_DEFAULT_VERIFY_CALLS,
        isa: BOBCAT_ISA_AUTO,
        verify_cb: None,
        verify_ctx: core::ptr::null_mut(),
        known_mask: core::ptr::null(),
        known_bits: core::ptr::null(),
    }
}

// bobcat_isa_t (4-byte C enum: 8 concrete ISA tiers + Auto runtime dispatch)
pub type bobcat_isa_t = u32;
pub const BOBCAT_ISA_AUTO: bobcat_isa_t = 0;
pub const BOBCAT_ISA_SCALAR: bobcat_isa_t = 1;
pub const BOBCAT_ISA_SSSE3: bobcat_isa_t = 2;
pub const BOBCAT_ISA_AVX2: bobcat_isa_t = 3;
pub const BOBCAT_ISA_AVX2_GFNI: bobcat_isa_t = 4;
pub const BOBCAT_ISA_AVX512: bobcat_isa_t = 5;
pub const BOBCAT_ISA_AVX512_GFNI: bobcat_isa_t = 6;
pub const BOBCAT_ISA_NEON: bobcat_isa_t = 7;
pub const BOBCAT_ISA_WASM_SIMD128: bobcat_isa_t = 8;

// bobcat_codec_t (4-byte C enum)
pub type bobcat_codec_t = u32;
pub const BOBCAT_CODEC_RS1B: bobcat_codec_t = 1;
pub const BOBCAT_CODEC_GOLAY_SHORT: bobcat_codec_t = 2;
pub const BOBCAT_CODEC_VITERBI_WAVA: bobcat_codec_t = 3;
pub const BOBCAT_CODEC_MLSE: bobcat_codec_t = 4;
pub const BOBCAT_CODEC_OSD: bobcat_codec_t = 5;
pub const BOBCAT_CODEC_LDPC_HF: bobcat_codec_t = 6;
pub const BOBCAT_CODEC_VARA_HF: bobcat_codec_t = 7;
pub const BOBCAT_CODEC_ADSB: bobcat_codec_t = 8;
pub const BOBCAT_CODEC_BLE: bobcat_codec_t = 9;
pub const BOBCAT_CODEC_RFID: bobcat_codec_t = 10;
pub const BOBCAT_CODEC_TPC: bobcat_codec_t = 11;
pub const BOBCAT_CODEC_QR_MODEL2: bobcat_codec_t = 12;

// bobcat_tpc_profile_t
pub type bobcat_tpc_profile_t = u32;
pub const BOBCAT_TPC_128X128: bobcat_tpc_profile_t = 1;
pub const BOBCAT_TPC_128X128_CRC32C: bobcat_tpc_profile_t = 2;
pub const BOBCAT_TPC_256X256: bobcat_tpc_profile_t = 3;
pub const BOBCAT_TPC_256X256_CRC32C: bobcat_tpc_profile_t = 4;

// bobcat_qr_ec_level_t & bobcat_qr_input_kind_t
pub type bobcat_qr_ec_level_t = u32;
pub const BOBCAT_QR_EC_L: bobcat_qr_ec_level_t = 0;
pub const BOBCAT_QR_EC_M: bobcat_qr_ec_level_t = 1;
pub const BOBCAT_QR_EC_Q: bobcat_qr_ec_level_t = 2;
pub const BOBCAT_QR_EC_H: bobcat_qr_ec_level_t = 3;

pub type bobcat_qr_input_kind_t = u32;
pub const BOBCAT_QR_INPUT_CODEWORD_LLRS: bobcat_qr_input_kind_t = 0;
pub const BOBCAT_QR_INPUT_GRID_LLRS: bobcat_qr_input_kind_t = 1;
pub const BOBCAT_QR_FLAG_AUTO_FORMAT: u32 = 0x0000_0001;
pub const BOBCAT_QR_MAX_DATA_BYTES: usize = 2956;
pub const BOBCAT_QR_MAX_WORKSPACE_BYTES: usize = 720_896;

// Verification structural check flags
pub const BOBCAT_CHECK_SYNDROME: u32 = 1;
pub const BOBCAT_CHECK_CRC: u32 = 2;
pub const BOBCAT_CHECK_PARITY: u32 = 4;
pub const BOBCAT_CHECK_SYNC: u32 = 8;
pub const BOBCAT_CHECK_SYNTAX: u32 = 16;
pub const BOBCAT_CHECK_TRACK: u32 = 32;
pub const BOBCAT_CHECK_SESSION: u32 = 64;
pub const BOBCAT_CHECK_REENCODE: u32 = 128;

// Verification result / evidence flags
pub const BOBCAT_V_H0: u32 = 1;
pub const BOBCAT_V_NP_PASS: u32 = 2;
pub const BOBCAT_V_FORNEY_PASS: u32 = 4;
pub const BOBCAT_V_CHECKS_PASS: u32 = 8;
pub const BOBCAT_V_TAIL_BOUND: u32 = 16;
pub const BOBCAT_V_COMPLETE: u32 = 32;
pub const BOBCAT_V_CALIBRATED: u32 = 64;
pub const BOBCAT_V_TIE: u32 = 128;
pub const BOBCAT_V_CLAMPED: u32 = 256;
pub const BOBCAT_V_FOLDED: u32 = 512;
pub const BOBCAT_V_EXPERIMENTAL: u32 = 1024;
pub const BOBCAT_V_ERASURE: u32 = 2048;
pub const BOBCAT_V_POLARITY_FLIPPED: u32 = 4096;

// Verification noise models and tail modes
pub const BOBCAT_MODEL_SIGN: u32 = 1;
pub const BOBCAT_MODEL_REFERENCE: u32 = 2;
pub const BOBCAT_TAIL_ANALYTIC: u32 = 1;
pub const BOBCAT_TAIL_CELL: u32 = 2;

// Decode outcome kind
pub const BOBCAT_ORIGINAL_VALID: u32 = 1;
pub const BOBCAT_ALGEBRAIC_CORRECTED: u32 = 2;
pub const BOBCAT_SOFT_ML_CONFIRMED: u32 = 3;
pub const BOBCAT_SOFT_LIST_CONFIRMED: u32 = 4;
pub const BOBCAT_ERASURE_RECOVERED: u32 = 5;

// RS1B constants
pub const BOBCAT_BASIS_POLY: u32 = 0;
pub const BOBCAT_BASIS_CCSDS_DUAL: u32 = 1;
pub const BOBCAT_RS_GMD_CHASE: u32 = 1;
pub const BOBCAT_RS_BIT_ERASURES: u32 = 2;
pub const BOBCAT_RS_GRAY_CHASE2: u32 = 3;

// Short block & QR header code profiles, algorithms, and flags
pub const BOBCAT_SHORT_M17: u32 = 1;
pub const BOBCAT_SHORT_POCSAG31: u32 = 2;
pub const BOBCAT_SHORT_POCSAG32: u32 = 3;
pub const BOBCAT_SHORT_BT15: u32 = 4;
pub const BOBCAT_SHORT_BT_HEC: u32 = 5;
pub const BOBCAT_SHORT_TC63: u32 = 6;
pub const BOBCAT_SHORT_P25_NID: u32 = 7;
pub const BOBCAT_SHORT_DMR_QR16: u32 = 8;
pub const BOBCAT_SHORT_QR_FORMAT: u32 = 9;
pub const BOBCAT_SHORT_QR_VERSION: u32 = 10;
pub const BOBCAT_SHORT_ML: u32 = 1;
pub const BOBCAT_SHORT_CHASE: u32 = 2;
pub const BOBCAT_SHORT_FLAG_POLARITY_INVARIANT: u32 = 1;
pub const BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE: u32 = 2;
pub const BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER: u32 = 4;

// Convolutional, concatenated & line code constants
pub const BOBCAT_ZERO_TAIL: u32 = 1;
pub const BOBCAT_TRUNCATED: u32 = 2;
pub const BOBCAT_TAIL_BITING: u32 = 3;
pub const BOBCAT_TRELLIS_RAW: u32 = 0;
pub const BOBCAT_TRELLIS_M17_LSF: u32 = 1;
pub const BOBCAT_TRELLIS_CCSDS_RS: u32 = 2;
pub const BOBCAT_FM0: u32 = 1;
pub const BOBCAT_MILLER: u32 = 2;

// OSD profiles and flags
pub const BOBCAT_OSD_CUSTOM: u32 = 0;
pub const BOBCAT_OSD_QR1H: u32 = 1;
pub const BOBCAT_OSD_QR2H: u32 = 2;
pub const BOBCAT_OSD_EBCH128: u32 = 3;
pub const BOBCAT_OSD_IL2P15: u32 = 4;
pub const BOBCAT_OSD_FLAG_DMIN_TAIL: u32 = 1;

// LDPC HF graphs
pub const BOBCAT_LDPC_FT8: u32 = 1;
pub const BOBCAT_LDPC_MSK80: u32 = 2;
pub const BOBCAT_LDPC_MSK90: u32 = 3;
pub const BOBCAT_LDPC_FST101: u32 = 4;
pub const BOBCAT_LDPC_FST74: u32 = 5;
pub const BOBCAT_LDPC_TC128: u32 = 6;
pub const BOBCAT_LDPC_TC256: u32 = 7;
pub const BOBCAT_LDPC_TC512: u32 = 8;
pub const BOBCAT_LDPC_HRA56: u32 = 9;
pub const BOBCAT_LDPC_HRA112: u32 = 10;
pub const BOBCAT_LDPC_C2_128_256: u32 = 11;
pub const BOBCAT_LDPC_C2_256_512: u32 = 12;
pub const BOBCAT_LDPC_HRAB396: u32 = 13;
pub const BOBCAT_LDPC_H2064_516: u32 = 14;
pub const BOBCAT_LDPC_C2_1024_2048: u32 = 15;
pub const BOBCAT_LDPC_C2_4096_8192: u32 = 16;
pub const BOBCAT_LDPC_DATAC0: u32 = 17;
pub const BOBCAT_LDPC_DATAC1: u32 = 18;
pub const BOBCAT_LDPC_DATAC3: u32 = 19;
pub const BOBCAT_LDPC_DATAC4: u32 = 20;
pub const BOBCAT_LDPC_DATAC13: u32 = 21;
pub const BOBCAT_LDPC_C2_2020: u32 = 22;

// Open HF control & incremental redundancy constants
pub const BOBCAT_CONTROL_WAVA: u32 = 1;
pub const BOBCAT_CONTROL_EBCH: u32 = 2;
pub const BOBCAT_RATE_7_8: u32 = 0;
pub const BOBCAT_RATE_3_4: u32 = 1;
pub const BOBCAT_RATE_1_2: u32 = 2;
pub const BOBCAT_RATE_1_3: u32 = 3;
pub const BOBCAT_RATE_1_4: u32 = 4;
pub const BOBCAT_HF_DATA: u32 = 0;
pub const BOBCAT_HF_NAK: u32 = 1;
pub const BOBCAT_HF_ACK: u32 = 2;

// RFID profiles
pub const BOBCAT_RFID_EPC: u32 = 1;
pub const BOBCAT_RFID_QUERY: u32 = 2;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct bobcat_ro_t {
    pub data: *const c_void,
    pub bytes: usize,
}

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct bobcat_rw_t {
    pub data: *mut c_void,
    pub bytes: usize,
}

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct bobcat_llr_t {
    pub data: *const c_void,
    pub count: usize,
    pub width: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_context_t {
    pub abi_cookie: u32,
    pub requested_isa: u32,
    pub active_isa: u32,
    pub flags: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_channel_model_t {
    pub sigma2_q20: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_verify_policy_t {
    pub model: u32,
    pub tail_mode: u32,
    pub llr_scale_q16: u32,
    pub es_n0_q20: u32,
    pub fa_bits: u32,
    pub odds_bits: u32,
    pub looks: u32,
    pub required_checks: u32,
    pub calibration_id: u32,
    pub log_h0_h1_q16: i32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct bobcat_rx_t {
    pub policy: *const bobcat_verify_policy_t,
    pub data: bobcat_llr_t,
    pub reference: bobcat_llr_t,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_candidate_t {
    pub log_mass_lo: i64,
    pub log_mass_hi: i64,
    pub index: u32,
    pub checked: u32,
    pub failed: u32,
    pub residual_rank: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_evidence_t {
    pub flags: u32,
    pub omitted_hi: i64,
    pub reference_lo: i64,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_verify_result_t {
    pub log_post_ratio: i64,
    pub accepted: u32,
    pub candidate_count: u32,
    pub pfa_bound_log2: i32,
    pub flags: u32,
    pub winner: u32,
    pub residual_rank: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct bobcat_hard_result_t {
    pub status: i32,
    pub kind: u32,
    pub corrected: u32,
    pub erased_used: u32,
    pub failing_word_index: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_soft_result_t {
    pub verify: bobcat_verify_result_t,
    pub best_metric: i64,
    pub second_metric: i64,
    pub kind: u32,
    pub corrected: u32,
    pub iterations: u32,
    pub trials: u32,
}

pub type bobcat_result_t = bobcat_soft_result_t;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_rs1b_params_t {
    pub n: u32,
    pub k: u32,
    pub polynomial: u32,
    pub fcr: u32,
    pub prim: u32,
    pub basis: u32,
    pub soft_mode: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_golay_short_params_t {
    pub profile: u32,
    pub algorithm: u32,
    pub uap: u32,
    pub flags: u32,
    pub copies: u32,
    pub coset_mask: u64,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_short_look_t {
    pub best_metric: i64,
    pub second_metric: i64,
    pub corrected: u32,
    pub polarity_flipped: u8,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct bobcat_short_batch_result_t {
    pub verify: bobcat_verify_result_t,
    pub best_metric: i64,
    pub second_metric: i64,
    pub llr_margin: i64,
    pub hypothesis_index: u32,
    pub kind: u32,
    pub corrected: u32,
    pub effective_looks: u32,
    pub polarity_flipped: u8,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_viterbi_wava_params_t {
    pub constraint: u32,
    pub data_bits: u32,
    pub g0: u32,
    pub g1: u32,
    pub invert: u32,
    pub termination: u32,
    pub puncture: u64,
    pub period: u32,
    pub list: u32,
    pub profile: u32,
    pub interleave: u32,
    pub start_state: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_mlse_params_t {
    pub line_code: u32,
    pub data_bits: u32,
    pub m: u32,
    pub list: u32,
    pub last_level: u32,
    pub last_bit: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct bobcat_osd_params_t {
    pub profile: u32,
    pub order: u32,
    pub n: u32,
    pub k: u32,
    pub flags: u32,
    pub generator: bobcat_ro_t,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_ldpc_hf_params_t {
    pub graph: u32,
    pub iterations: u32,
    pub order: u32,
    pub fold_crc: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_vara_hf_params_t {
    pub k: u32,
    pub rate: u32,
    pub control: u32,
    pub session: u32,
    pub sequence: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_round_t {
    pub kind: u32,
    pub rv: u32,
    pub repeat: u32,
    pub session: u32,
    pub sequence: u32,
    pub k: u32,
    pub rate: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_qrn_params_t {
    pub symbols: u32,
    pub tones: u32,
    pub pilots: u32,
    pub floor_q24: u32,
    pub nominal_q24: u32,
}

#[repr(C)]
pub struct bobcat_vara_state_t {
    _private: [u8; 0],
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_adsb_params_t {
    pub flags: u32,
    pub known_address: u32,
    pub track_confirmed: u32,
    pub burst_start: u32,
    pub burst_bits: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_ble_params_t {
    pub spreading: u32,
    pub pdu_bits: u32,
    pub access_address: u32,
    pub crc_init: u32,
    pub channel: u32,
    pub list: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_rfid_params_t {
    pub profile: u32,
    pub line: bobcat_mlse_params_t,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_tpc_params_t {
    pub profile: u32,
    pub half_iterations: u32,
    pub chase_bits: u32,
    pub flags: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_qr_model2_params_t {
    pub version: u32,
    pub ec_level: u32,
    pub mask_pattern: u32,
    pub input_kind: u32,
    pub soft_mode: u32,
    pub flags: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_qr_model2_geometry_t {
    pub dimension: u32,
    pub total_blocks: u32,
    pub group1_blocks: u32,
    pub group2_blocks: u32,
    pub group1_n: u32,
    pub group1_k: u32,
    pub group2_n: u32,
    pub group2_k: u32,
    pub parity_bytes: u32,
    pub remainder_bits: u32,
    pub total_codewords: usize,
    pub data_bytes: usize,
    pub expected_llr_count: usize,
    pub workspace_bytes: usize,
}

#[repr(C)]
pub struct bobcat_plan_t {
    _private: [u8; 0],
}

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct bobcat_plan_spec_t {
    pub codec: u32,
    pub flags: u32,
    pub batch: usize,
    pub params: *const c_void,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct bobcat_geometry_t {
    pub codec: u32,
    pub min_looks: u32,
    pub mandatory_checks: u32,
    pub max_batch: u32,
    pub data_bits: usize,
    pub wire_bits: usize,
    pub data_bytes: usize,
    pub wire_bytes: usize,
    pub workspace_bytes: usize,
    pub plan_bytes: usize,
}

// Compile-time ABI layout checks mirroring `bobcat_abi_checks` and `abi/layout.json`
// (`U64_PAD == 4` on LP64 / 8-byte-aligned u64 targets; `U64_PAD == 0` on i386 ILP32).
const U64_PAD: usize = align_of::<u64>() - 4;

const _: () = {
    assert!(U64_PAD == 0 || U64_PAD == 4);
    assert!(size_of::<bobcat_status_t>() == 4);
    assert!(size_of::<bobcat_isa_t>() == 4);
    assert!(size_of::<bobcat_codec_t>() == 4);
    assert!(size_of::<bobcat_context_t>() == 16);
    assert!(size_of::<bobcat_channel_model_t>() == 4);
    assert!(size_of::<bobcat_verify_policy_t>() == 40);
    assert!(size_of::<bobcat_candidate_t>() == 32);
    assert!(size_of::<bobcat_evidence_t>() == 20 + U64_PAD);
    assert!(offset_of!(bobcat_evidence_t, omitted_hi) == 4 + U64_PAD);
    assert!(offset_of!(bobcat_evidence_t, reference_lo) == 12 + U64_PAD);
    assert!(size_of::<bobcat_verify_result_t>() == 32);
    assert!(offset_of!(bobcat_verify_result_t, flags) == 20);
    assert!(size_of::<bobcat_hard_result_t>() == 20);
    assert!(offset_of!(bobcat_hard_result_t, erased_used) == 12);
    assert!(offset_of!(bobcat_hard_result_t, failing_word_index) == 16);
    assert!(size_of::<bobcat_soft_result_t>() == 64);
    assert!(size_of::<bobcat_rs1b_params_t>() == 28);
    assert!(size_of::<bobcat_golay_short_params_t>() == 28 + U64_PAD);
    assert!(offset_of!(bobcat_golay_short_params_t, copies) == 16);
    assert!(offset_of!(bobcat_golay_short_params_t, coset_mask) == 20 + U64_PAD);
    assert!(size_of::<bobcat_short_look_t>() == 24);
    assert!(size_of::<bobcat_short_batch_result_t>() == 76 + U64_PAD);
    assert!(offset_of!(bobcat_short_batch_result_t, hypothesis_index) == 56);
    assert!(offset_of!(bobcat_short_batch_result_t, polarity_flipped) == 72);
    assert!(size_of::<bobcat_viterbi_wava_params_t>() == 52 + U64_PAD);
    assert!(offset_of!(bobcat_viterbi_wava_params_t, puncture) == 24);
    assert!(size_of::<bobcat_mlse_params_t>() == 24);
    assert!(size_of::<bobcat_ldpc_hf_params_t>() == 16);
    assert!(size_of::<bobcat_vara_hf_params_t>() == 20);
    assert!(size_of::<bobcat_round_t>() == 28);
    assert!(size_of::<bobcat_qrn_params_t>() == 20);
    assert!(size_of::<bobcat_adsb_params_t>() == 20);
    assert!(size_of::<bobcat_ble_params_t>() == 24);
    assert!(size_of::<bobcat_rfid_params_t>() == 28);
    assert!(size_of::<bobcat_tpc_params_t>() == 16);
    assert!(size_of::<bobcat_qr_model2_params_t>() == 24);
    assert!(size_of::<bobcat_qr_model2_geometry_t>() == 40 + 4 * size_of::<usize>());
    assert!(offset_of!(bobcat_qr_model2_geometry_t, total_codewords) == 40);
    assert!(size_of::<bobcat_effort_t>() == 4);
    assert!(size_of::<bobcat_decode_opts_t>() == 16 + 4 * size_of::<*const c_void>());
    assert!(offset_of!(bobcat_decode_opts_t, verify_cb) == 16);
    assert!(size_of::<bobcat_diag_t>() == 24);
    assert!(size_of::<bobcat_plan_info_t>() == 40);
    assert!(offset_of!(bobcat_plan_info_t, wire_id) == 16);
    assert!(offset_of!(bobcat_plan_info_t, scratch_bytes) == 28);
};

#[cfg(target_pointer_width = "64")]
const _: () = {
    assert!(size_of::<bobcat_ro_t>() == 16);
    assert!(size_of::<bobcat_rw_t>() == 16);
    assert!(size_of::<bobcat_llr_t>() == 24);
    assert!(size_of::<bobcat_rx_t>() == 56);
    assert!(size_of::<bobcat_osd_params_t>() == 40);
    assert!(offset_of!(bobcat_osd_params_t, generator) == 24);
    assert!(size_of::<bobcat_plan_spec_t>() == 24);
    assert!(size_of::<bobcat_geometry_t>() == 64);
};

#[cfg(target_pointer_width = "32")]
const _: () = {
    assert!(size_of::<bobcat_ro_t>() == 8);
    assert!(size_of::<bobcat_rw_t>() == 8);
    assert!(size_of::<bobcat_llr_t>() == 12);
    assert!(size_of::<bobcat_rx_t>() == 28);
    assert!(size_of::<bobcat_osd_params_t>() == 28);
    assert!(offset_of!(bobcat_osd_params_t, generator) == 20);
    assert!(size_of::<bobcat_plan_spec_t>() == 16);
    assert!(size_of::<bobcat_geometry_t>() == 40);
};

static FEC_ABI_GUARD_VERIFIED: core::sync::atomic::AtomicBool =
    core::sync::atomic::AtomicBool::new(false);

/// Forces a guaranteed live link-time dependency on `bobcat_plan_info` (`BOBCAT_2.0`).
#[inline]
pub fn enforce_fec_abi_link_guard() {
    if !FEC_ABI_GUARD_VERIFIED.load(core::sync::atomic::Ordering::Relaxed) {
        let _ = unsafe { bobcat_plan_info(core::ptr::null(), core::ptr::null_mut()) };
        FEC_ABI_GUARD_VERIFIED.store(true, core::sync::atomic::Ordering::Relaxed);
    }
}

#[cfg(feature = "soft-decision")]
static ABI_GUARD_VERIFIED: core::sync::atomic::AtomicBool =
    core::sync::atomic::AtomicBool::new(false);

/// Forces a guaranteed live link-time dependency on `bobcat_context_init_abi` (`BOBCAT_SOFT_DECISION_1.0`).
#[cfg(feature = "soft-decision")]
#[inline]
pub fn enforce_abi_link_guard() {
    enforce_fec_abi_link_guard();
    if !ABI_GUARD_VERIFIED.load(core::sync::atomic::Ordering::Relaxed) {
        let _ = unsafe {
            bobcat_context_init_abi(
                core::ptr::null_mut(),
                BOBCAT_ISA_SCALAR,
                0,
                BOBCAT_SD_ABI_VERSION,
            )
        };
        ABI_GUARD_VERIFIED.store(true, core::sync::atomic::Ordering::Relaxed);
    }
}

#[cfg(not(feature = "soft-decision"))]
#[inline]
pub fn enforce_abi_link_guard() {
    enforce_fec_abi_link_guard();
}

/// Inline wrapper matching the C macro `#define bobcat_context_init(...)`.
///
/// # Safety
/// `out` must point to a valid writable `bobcat_context_t`.
#[cfg(feature = "soft-decision")]
#[inline]
pub unsafe fn bobcat_context_init(
    out: *mut bobcat_context_t,
    requested: bobcat_isa_t,
    flags: u32,
) -> bobcat_status_t {
    unsafe { bobcat_context_init_abi(out, requested, flags, BOBCAT_SD_ABI_VERSION) }
}

#[inline]
pub unsafe extern "C" fn bobcat_version_string() -> *const c_char {
    enforce_fec_abi_link_guard();
    unsafe { bobcat_version_string_raw() }
}

#[inline]
pub unsafe extern "C" fn bobcat_abi_version() -> u32 {
    enforce_fec_abi_link_guard();
    unsafe { bobcat_abi_version_raw() }
}

#[inline]
pub unsafe extern "C" fn bobcat_status_string(status: bobcat_status_t) -> *const c_char {
    enforce_fec_abi_link_guard();
    unsafe { bobcat_status_string_raw(status) }
}

#[inline]
pub unsafe extern "C" fn bobcat_isa_name(isa: bobcat_isa_t) -> *const c_char {
    enforce_fec_abi_link_guard();
    unsafe { bobcat_isa_name_raw(isa) }
}

#[inline]
pub unsafe extern "C" fn bobcat_detected_isa() -> bobcat_isa_t {
    enforce_fec_abi_link_guard();
    unsafe { bobcat_detected_isa_raw() }
}

#[inline]
pub unsafe extern "C" fn bobcat_workspace_alignment() -> usize {
    enforce_fec_abi_link_guard();
    unsafe { bobcat_workspace_alignment_raw() }
}

#[cfg(feature = "soft-decision")]
#[inline]
pub unsafe extern "C" fn bobcat_verify_policy_init(out: *mut bobcat_verify_policy_t) -> bobcat_status_t {
    enforce_abi_link_guard();
    unsafe { bobcat_verify_policy_init_raw(out) }
}

#[cfg(feature = "soft-decision")]
#[inline]
pub unsafe extern "C" fn bobcat_plan_storage_bytes(
    spec: *const bobcat_plan_spec_t,
    bytes: *mut usize,
) -> bobcat_status_t {
    enforce_abi_link_guard();
    unsafe { bobcat_plan_storage_bytes_raw(spec, bytes) }
}

// --------------------------------------------------------------------------
// Primary BOBCAT_2.0 Arbitrary-(n, k) Bit-FEC & Layer-2 C99 Exports (26)
// --------------------------------------------------------------------------
extern "C" {
    #[link_name = "bobcat_abi_version"]
    fn bobcat_abi_version_raw() -> u32;
    #[link_name = "bobcat_version_string"]
    fn bobcat_version_string_raw() -> *const c_char;
    #[link_name = "bobcat_detected_isa"]
    fn bobcat_detected_isa_raw() -> bobcat_isa_t;
    #[link_name = "bobcat_isa_name"]
    fn bobcat_isa_name_raw(isa: bobcat_isa_t) -> *const c_char;
    #[link_name = "bobcat_status_string"]
    fn bobcat_status_string_raw(status: bobcat_status_t) -> *const c_char;
    #[link_name = "bobcat_workspace_alignment"]
    fn bobcat_workspace_alignment_raw() -> usize;

    pub fn bobcat_params_valid(n_bits: u32, k_bits: u32) -> bool;
    pub fn bobcat_wire_fingerprint(n_bits: u32, k_bits: u32) -> u64;
    pub fn bobcat_plan_bytes(n_bits: u32, k_bits: u32) -> usize;
    pub fn bobcat_fec_plan_init(
        n_bits: u32, k_bits: u32, plan_buf: *mut c_void, plan_bytes: usize,
    ) -> bobcat_status_t;
    pub fn bobcat_plan_info(
        plan_buf: *const c_void, info_out: *mut bobcat_plan_info_t,
    ) -> bobcat_status_t;
    pub fn bobcat_encode_with_plan(
        plan_buf: *const c_void, msg_bytes: *const u8, codeword_bytes: *mut u8,
    ) -> bobcat_status_t;
    pub fn bobcat_decode_soft_with_plan(
        plan_buf: *const c_void, llr_q4: *const i8, opts: *const bobcat_decode_opts_t,
        scratch: *mut c_void, scratch_bytes: usize, msg_out: *mut u8, diag_out: *mut bobcat_diag_t,
    ) -> bobcat_status_t;
    pub fn bobcat_decode_soft_q8_with_plan(
        plan_buf: *const c_void, llr_q8: *const i16, opts: *const bobcat_decode_opts_t,
        scratch: *mut c_void, scratch_bytes: usize, msg_out: *mut u8, diag_out: *mut bobcat_diag_t,
    ) -> bobcat_status_t;
    pub fn bobcat_scratch_bytes(
        n_bits: u32,
        k_bits: u32,
        effort: bobcat_effort_t,
        flags: u32,
    ) -> usize;
    pub fn bobcat_encode(
        n_bits: u32,
        k_bits: u32,
        msg_bytes: *const u8,
        codeword_bytes: *mut u8,
    ) -> bobcat_status_t;
    pub fn bobcat_decode_soft(
        n_bits: u32,
        k_bits: u32,
        llr_q4: *const i8,
        opts: *const bobcat_decode_opts_t,
        scratch: *mut c_void,
        scratch_bytes: usize,
        msg_out: *mut u8,
        diag_out: *mut bobcat_diag_t,
    ) -> bobcat_status_t;
    pub fn bobcat_decode_soft_q8(
        n_bits: u32,
        k_bits: u32,
        llr_q8: *const i16,
        opts: *const bobcat_decode_opts_t,
        scratch: *mut c_void,
        scratch_bytes: usize,
        msg_out: *mut u8,
        diag_out: *mut bobcat_diag_t,
    ) -> bobcat_status_t;
    pub fn bobcat_decode_hard(
        n_bits: u32,
        k_bits: u32,
        codeword_bytes: *const u8,
        opts: *const bobcat_decode_opts_t,
        scratch: *mut c_void,
        scratch_bytes: usize,
        msg_out: *mut u8,
        diag_out: *mut bobcat_diag_t,
    ) -> bobcat_status_t;

    pub fn bobcat_boxplus_q4_i8(a_q4: i8, b_q4: i8) -> i8;
    pub fn bobcat_boxplus_q4_array(
        a_q4: *const i8,
        b_q4: *const i8,
        count: usize,
        out_q4: *mut i8,
    ) -> bobcat_status_t;
    pub fn bobcat_combine_xor_q4(
        n_bits: u32,
        rx_target_llr_q4: *const i8,
        rx_xor_llr_q4: *const i8,
        partner_codeword_bytes: *const u8,
        out_llr_q4: *mut i8,
    ) -> bobcat_status_t;
    pub fn bobcat_glare_filter_q4(
        raw_samples_q3: *const i16,
        sat_mask_bytes: *const u8,
        count: usize,
        out_llr_q4: *mut i8,
    ) -> bobcat_status_t;
    pub fn bobcat_glare_filter_quads224_q4(
        raw_q3: *const i16,
        sat_lsb: *const u8,
        valid_symbols: u32,
        out_q4: *mut i8,
    ) -> bobcat_status_t;
    pub fn bobcat_sip40_seal(
        n_bits: u32,
        k_bits: u32,
        frame_id: u32,
        mac_key: *const u8,
        whiten_key: *const u8,
        payload_bytes: *const u8,
        framed_msg_out: *mut u8,
    ) -> bobcat_status_t;
    pub fn bobcat_sip40_open(
        n_bits: u32,
        k_bits: u32,
        frame_id: u32,
        mac_key: *const u8,
        whiten_key: *const u8,
        framed_msg_bytes: *const u8,
        payload_out: *mut u8,
    ) -> bobcat_status_t;
}

// --------------------------------------------------------------------------
// Companion BOBCAT_SOFT_DECISION_1.0 Classical Standards C99 Exports (67)
// --------------------------------------------------------------------------
#[cfg(feature = "soft-decision")]
extern "C" {
    // 01-09. Version, dispatch, storage and workspace diagnostics
    pub fn bobcat_sd_version_string() -> *const c_char;
    pub fn bobcat_sd_abi_version() -> u32;
    pub fn bobcat_sd_status_string(status: bobcat_status_t) -> *const c_char;
    pub fn bobcat_sd_isa_name(isa: bobcat_isa_t) -> *const c_char;
    pub fn bobcat_sd_detected_isa() -> bobcat_isa_t;
    pub fn bobcat_context_init_abi(
        out: *mut bobcat_context_t,
        requested: bobcat_isa_t,
        flags: u32,
        abi_version: u32,
    ) -> bobcat_status_t;
    pub fn bobcat_sd_workspace_alignment() -> usize;
    pub fn bobcat_workspace_soft_diag(
        workspace: bobcat_ro_t,
        out: *mut bobcat_soft_result_t,
    ) -> bobcat_status_t;
    pub fn bobcat_workspace_hard_diag(
        workspace: bobcat_ro_t,
        out: *mut bobcat_hard_result_t,
        capacity: usize,
        out_count: *mut usize,
    ) -> bobcat_status_t;

    // 10-15. Compiled immutable codec plan API
    #[link_name = "bobcat_plan_storage_bytes"]
    fn bobcat_plan_storage_bytes_raw(
        spec: *const bobcat_plan_spec_t,
        bytes: *mut usize,
    ) -> bobcat_status_t;
    pub fn bobcat_plan_init(
        ctx: *const bobcat_context_t,
        spec: *const bobcat_plan_spec_t,
        plan_storage: bobcat_rw_t,
        out: *mut *const bobcat_plan_t,
    ) -> bobcat_status_t;
    pub fn bobcat_plan_geometry(
        plan: *const bobcat_plan_t,
        out: *mut bobcat_geometry_t,
    ) -> bobcat_status_t;
    pub fn bobcat_plan_encode(
        plan: *const bobcat_plan_t,
        data: bobcat_ro_t,
        workspace: bobcat_rw_t,
        coded: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_plan_decode(
        plan: *const bobcat_plan_t,
        received: bobcat_ro_t,
        erased: bobcat_ro_t,
        workspace: bobcat_rw_t,
        decoded: bobcat_rw_t,
        reports: *mut bobcat_hard_result_t,
        report_count: usize,
    ) -> bobcat_status_t;
    pub fn bobcat_plan_decode_soft(
        plan: *const bobcat_plan_t,
        rx: *const bobcat_rx_t,
        aux: bobcat_ro_t,
        workspace: bobcat_rw_t,
        decoded: bobcat_rw_t,
        reports: *mut bobcat_soft_result_t,
        report_count: usize,
    ) -> bobcat_status_t;

    // 16-21. Calibration, LLR stacking and common acceptance
    #[link_name = "bobcat_verify_policy_init"]
    fn bobcat_verify_policy_init_raw(out: *mut bobcat_verify_policy_t) -> bobcat_status_t;
    pub fn bobcat_quantize(
        ctx: *const bobcat_context_t,
        channel: *const bobcat_channel_model_t,
        samples_q12: bobcat_ro_t,
        width: u32,
        llrs: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_llr_accumulate(
        ctx: *const bobcat_context_t,
        accum: *mut i16,
        frame_llr: *const i8,
        glare_erasure_mask: *const u8,
        len: usize,
        confidence_weight: u16,
    ) -> bobcat_status_t;
    pub fn bobcat_llr_finalize_i8(
        ctx: *const bobcat_context_t,
        accum: *const i16,
        out_llr: *mut i8,
        len: usize,
    ) -> bobcat_status_t;
    pub fn bobcat_verify_workspace_bytes(count: usize, bytes: *mut usize) -> bobcat_status_t;
    pub fn bobcat_verify(
        ctx: *const bobcat_context_t,
        policy: *const bobcat_verify_policy_t,
        evidence: *const bobcat_evidence_t,
        list: *const bobcat_candidate_t,
        count: usize,
        workspace: bobcat_rw_t,
        out: *mut bobcat_verify_result_t,
    ) -> bobcat_status_t;

    // 22-25. Cyclic byte RS
    pub fn bobcat_rs1b_workspace_bytes(
        p: *const bobcat_rs1b_params_t,
        words: usize,
        bytes: *mut usize,
    ) -> bobcat_status_t;
    pub fn bobcat_rs1b_encode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_rs1b_params_t,
        words: usize,
        messages: bobcat_ro_t,
        workspace: bobcat_rw_t,
        codewords: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_rs1b_decode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_rs1b_params_t,
        words: usize,
        received: bobcat_ro_t,
        erased: bobcat_ro_t,
        workspace: bobcat_rw_t,
        corrected_words: bobcat_rw_t,
        reports: *mut bobcat_hard_result_t,
        report_count: usize,
    ) -> bobcat_status_t;
    pub fn bobcat_rs1b_decode_soft(
        ctx: *const bobcat_context_t,
        p: *const bobcat_rs1b_params_t,
        rx: *const bobcat_rx_t,
        words: usize,
        erased: bobcat_ro_t,
        workspace: bobcat_rw_t,
        corrected_words: bobcat_rw_t,
        reports: *mut bobcat_soft_result_t,
        report_count: usize,
    ) -> bobcat_status_t;

    // 26-30. Short block and QR header codes
    pub fn bobcat_golay_short_workspace_bytes(
        p: *const bobcat_golay_short_params_t,
        bytes: *mut usize,
    ) -> bobcat_status_t;
    pub fn bobcat_golay_short_encode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_golay_short_params_t,
        data: bobcat_ro_t,
        workspace: bobcat_rw_t,
        codeword: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_golay_short_decode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_golay_short_params_t,
        received: bobcat_ro_t,
        workspace: bobcat_rw_t,
        data: bobcat_rw_t,
        report: *mut bobcat_hard_result_t,
    ) -> bobcat_status_t;
    pub fn bobcat_golay_short_decode_soft(
        ctx: *const bobcat_context_t,
        p: *const bobcat_golay_short_params_t,
        rx: *const bobcat_rx_t,
        workspace: bobcat_rw_t,
        data: bobcat_rw_t,
        report: *mut bobcat_soft_result_t,
    ) -> bobcat_status_t;
    pub fn bobcat_short_decode_batch(
        ctx: *const bobcat_context_t,
        p: *const bobcat_golay_short_params_t,
        rx: *const bobcat_rx_t,
        looks: usize,
        workspace: bobcat_rw_t,
        data: bobcat_rw_t,
        report: *mut bobcat_short_batch_result_t,
        look_reports: *mut bobcat_short_look_t,
        look_report_count: usize,
    ) -> bobcat_status_t;

    // 31-35. Convolutional, concatenated CCSDS-RS and line codes
    pub fn bobcat_viterbi_wava_workspace_bytes(
        p: *const bobcat_viterbi_wava_params_t,
        bytes: *mut usize,
    ) -> bobcat_status_t;
    pub fn bobcat_viterbi_wava_encode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_viterbi_wava_params_t,
        data: bobcat_ro_t,
        workspace: bobcat_rw_t,
        coded: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_viterbi_wava_decode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_viterbi_wava_params_t,
        rx: *const bobcat_rx_t,
        workspace: bobcat_rw_t,
        data: bobcat_rw_t,
        report: *mut bobcat_soft_result_t,
    ) -> bobcat_status_t;
    pub fn bobcat_mlse_workspace_bytes(
        p: *const bobcat_mlse_params_t,
        bytes: *mut usize,
    ) -> bobcat_status_t;
    pub fn bobcat_mlse_decode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_mlse_params_t,
        rx: *const bobcat_rx_t,
        workspace: bobcat_rw_t,
        data: bobcat_rw_t,
        report: *mut bobcat_soft_result_t,
    ) -> bobcat_status_t;

    // 36-41. Binary images and HF parity graphs
    pub fn bobcat_osd_workspace_bytes(
        p: *const bobcat_osd_params_t,
        bytes: *mut usize,
    ) -> bobcat_status_t;
    pub fn bobcat_osd_encode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_osd_params_t,
        data: bobcat_ro_t,
        workspace: bobcat_rw_t,
        codeword: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_osd_decode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_osd_params_t,
        rx: *const bobcat_rx_t,
        workspace: bobcat_rw_t,
        data: bobcat_rw_t,
        report: *mut bobcat_soft_result_t,
    ) -> bobcat_status_t;
    pub fn bobcat_ldpc_hf_workspace_bytes(
        p: *const bobcat_ldpc_hf_params_t,
        bytes: *mut usize,
    ) -> bobcat_status_t;
    pub fn bobcat_ldpc_hf_encode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_ldpc_hf_params_t,
        data: bobcat_ro_t,
        workspace: bobcat_rw_t,
        codeword: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_ldpc_hf_decode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_ldpc_hf_params_t,
        rx: *const bobcat_rx_t,
        workspace: bobcat_rw_t,
        data: bobcat_rw_t,
        report: *mut bobcat_soft_result_t,
    ) -> bobcat_status_t;

    // 42-51. Open HF control and incremental redundancy
    pub fn bobcat_vara_hf_workspace_bytes(
        p: *const bobcat_vara_hf_params_t,
        bytes: *mut usize,
    ) -> bobcat_status_t;
    pub fn bobcat_vara_hf_state_bytes(
        p: *const bobcat_vara_hf_params_t,
        bytes: *mut usize,
    ) -> bobcat_status_t;
    pub fn bobcat_vara_hf_init(
        ctx: *const bobcat_context_t,
        p: *const bobcat_vara_hf_params_t,
        policy: *const bobcat_verify_policy_t,
        state_storage: bobcat_rw_t,
        out: *mut *mut bobcat_vara_state_t,
    ) -> bobcat_status_t;
    pub fn bobcat_vara_hf_qrn(
        ctx: *const bobcat_context_t,
        p: *const bobcat_qrn_params_t,
        residuals_q12: bobcat_ro_t,
        matched_q12: bobcat_ro_t,
        variance_q24: bobcat_rw_t,
        llrs_q8: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_vara_hf_control_encode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_vara_hf_params_t,
        round: *const bobcat_round_t,
        workspace: bobcat_rw_t,
        coded: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_vara_hf_control_decode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_vara_hf_params_t,
        rx: *const bobcat_rx_t,
        workspace: bobcat_rw_t,
        round: *mut bobcat_round_t,
        report: *mut bobcat_soft_result_t,
    ) -> bobcat_status_t;
    pub fn bobcat_vara_hf_encode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_vara_hf_params_t,
        round: *const bobcat_round_t,
        data: bobcat_ro_t,
        workspace: bobcat_rw_t,
        transmitted: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_vara_hf_combine(
        ctx: *const bobcat_context_t,
        state: *mut bobcat_vara_state_t,
        round: *const bobcat_round_t,
        rx: *const bobcat_rx_t,
        workspace: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_vara_hf_decode(
        ctx: *const bobcat_context_t,
        state: *const bobcat_vara_state_t,
        workspace: bobcat_rw_t,
        data: bobcat_rw_t,
        report: *mut bobcat_soft_result_t,
    ) -> bobcat_status_t;
    pub fn bobcat_vara_hf_ack(
        ctx: *const bobcat_context_t,
        state: *const bobcat_vara_state_t,
        trusted_payload: bobcat_ro_t,
        workspace: bobcat_rw_t,
        coded: bobcat_rw_t,
    ) -> bobcat_status_t;

    // 52-60. Receiver adapters
    pub fn bobcat_adsb_workspace_bytes(
        p: *const bobcat_adsb_params_t,
        bytes: *mut usize,
    ) -> bobcat_status_t;
    pub fn bobcat_adsb_encode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_adsb_params_t,
        payload: bobcat_ro_t,
        workspace: bobcat_rw_t,
        frame: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_adsb_decode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_adsb_params_t,
        rx: *const bobcat_rx_t,
        sums_q12: bobcat_ro_t,
        workspace: bobcat_rw_t,
        frame: bobcat_rw_t,
        report: *mut bobcat_soft_result_t,
    ) -> bobcat_status_t;
    pub fn bobcat_ble_workspace_bytes(
        p: *const bobcat_ble_params_t,
        bytes: *mut usize,
    ) -> bobcat_status_t;
    pub fn bobcat_ble_encode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_ble_params_t,
        pdu: bobcat_ro_t,
        workspace: bobcat_rw_t,
        chips: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_ble_decode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_ble_params_t,
        rx: *const bobcat_rx_t,
        workspace: bobcat_rw_t,
        pdu: bobcat_rw_t,
        report: *mut bobcat_soft_result_t,
    ) -> bobcat_status_t;
    pub fn bobcat_rfid_workspace_bytes(
        p: *const bobcat_rfid_params_t,
        bytes: *mut usize,
    ) -> bobcat_status_t;
    pub fn bobcat_rfid_encode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_rfid_params_t,
        data: bobcat_ro_t,
        workspace: bobcat_rw_t,
        encoded: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_rfid_decode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_rfid_params_t,
        rx: *const bobcat_rx_t,
        workspace: bobcat_rw_t,
        data: bobcat_rw_t,
        report: *mut bobcat_soft_result_t,
    ) -> bobcat_status_t;

    // 61-64. Rectangular Extended-BCH Turbo Product Codes (TPC)
    pub fn bobcat_tpc_workspace_bytes(
        p: *const bobcat_tpc_params_t,
        bytes: *mut usize,
    ) -> bobcat_status_t;
    pub fn bobcat_tpc_encode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_tpc_params_t,
        data: bobcat_ro_t,
        workspace: bobcat_rw_t,
        codeword: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_tpc_decode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_tpc_params_t,
        received: bobcat_ro_t,
        workspace: bobcat_rw_t,
        data: bobcat_rw_t,
        report: *mut bobcat_hard_result_t,
    ) -> bobcat_status_t;
    pub fn bobcat_tpc_decode_soft(
        ctx: *const bobcat_context_t,
        p: *const bobcat_tpc_params_t,
        rx: *const bobcat_rx_t,
        workspace: bobcat_rw_t,
        data: bobcat_rw_t,
        report: *mut bobcat_soft_result_t,
    ) -> bobcat_status_t;

    // 65-67. ISO/IEC 18004 QR Model 2 (Versions 1..40, L/M/Q/H) Soft Deinterleaver & Multi-Block RS Helper
    pub fn bobcat_qr_model2_geometry(
        p: *const bobcat_qr_model2_params_t,
        out: *mut bobcat_qr_model2_geometry_t,
    ) -> bobcat_status_t;
    pub fn bobcat_qr_model2_encode(
        ctx: *const bobcat_context_t,
        p: *const bobcat_qr_model2_params_t,
        data: bobcat_ro_t,
        workspace: bobcat_rw_t,
        output: bobcat_rw_t,
    ) -> bobcat_status_t;
    pub fn bobcat_qr_model2_decode_soft(
        ctx: *const bobcat_context_t,
        p: *const bobcat_qr_model2_params_t,
        rx: *const bobcat_rx_t,
        workspace: bobcat_rw_t,
        data: bobcat_rw_t,
        aggregate_report: *mut bobcat_soft_result_t,
    ) -> bobcat_status_t;
}

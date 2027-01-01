//! Safe, zero-allocation Rust bindings for `catid/bobcat` (`BOBCAT_2.0` + companion
//! `BOBCAT_SOFT_DECISION_1.0`).
//!
//! - **Primary `BOBCAT_2.0` Arbitrary-`(n, k)` Bit-FEC (`26` C99 exports, always available):**
//!   Stateless, zero-allocation LSB-first bit-level encoder and Q4 (`i8`) soft/hard decoder
//!   covering `1 <= k <= n <= 65,536` bits with 64-byte-aligned [`FecScratch`], plus
//!   opt-in Layer-2 channel and `Sip40` authenticated framing helpers.
//! - **Companion `BOBCAT_SOFT_DECISION_1.0` Classical Standards (`67` C99 exports, enabled by
//!   default `soft-decision` feature):** RS1B, Golay/Short, Viterbi/WAVA, MLSE, OSD, HF LDPC,
//!   VARA HF HARQ, BLE Coded, EPC Gen2 RFID, Rectangular eBCH TPC, QR Model 2, and standalone
//!   posterior verification ([`soft_decision`]).

#![deny(missing_debug_implementations)]

use core::ffi::{c_void, CStr};
use core::fmt;
use core::ptr::NonNull;
use purrfec_bobcat_sys as sys;
use std::alloc::{alloc_zeroed, dealloc, Layout};
use std::panic::{catch_unwind, resume_unwind, AssertUnwindSafe};

pub use sys::{
    bobcat_plan_info_t as FecPlanInfo, BOBCAT_SD_ABI_VERSION,
    BOBCAT_WIRE_INVALID, BOBCAT_WIRE_IDENTITY, BOBCAT_WIRE_REPETITION, BOBCAT_WIRE_SPC,
    BOBCAT_WIRE_FWHT, BOBCAT_WIRE_ALGEBRAIC, BOBCAT_WIRE_TRELLIS, BOBCAT_WIRE_RATES, BOBCAT_WIRE_HIGH,
    BOBCAT_ABI_VERSION, BOBCAT_DEFAULT_VERIFY_CALLS, BOBCAT_DIAG_FLAG_BUDGET_HIT,
    BOBCAT_DIAG_FLAG_LOW_RAM_32K, BOBCAT_DIAG_FLAG_UNVERIFIED_BEST, BOBCAT_DIAG_FLAG_VERIFIED,
    BOBCAT_FLAG_ALLOW_UNVERIFIED, BOBCAT_FLAG_GREEDY_ONLY, BOBCAT_FLAG_LOW_RAM_32K, BOBCAT_MAX_N_BITS,
    BOBCAT_SIP40_KEY_BYTES, BOBCAT_SIP40_TAG_BITS, BOBCAT_VERSION_MAJOR, BOBCAT_VERSION_MINOR,
    BOBCAT_VERSION_PATCH, BOBCAT_WORKSPACE_ALIGN,
};

#[cfg(feature = "soft-decision")]
pub mod soft_decision;

/// Typed Bobcat status code mirroring `bobcat_status_t`.
#[repr(i32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum Status {
    Ok = sys::BOBCAT_OK,
    RejectedUnverified = sys::BOBCAT_ERR_REJECTED_UNVERIFIED,
    Uncorrectable = sys::BOBCAT_ERR_UNCORRECTABLE,
    InvalidArg = sys::BOBCAT_ERR_INVALID_ARG,
    BufferTooSmall = sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
    WorkspaceTooSmall = sys::BOBCAT_ERR_WORKSPACE_TOO_SMALL,
    UnalignedWorkspace = sys::BOBCAT_ERR_UNALIGNED_WORKSPACE,
    UnsupportedIsa = sys::BOBCAT_ERR_UNSUPPORTED_ISA,
    ExperimentalOptInRequired = sys::BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED,
    UnsupportedProfile = sys::BOBCAT_ERR_UNSUPPORTED_PROFILE,
    Overlap = sys::BOBCAT_ERR_OVERLAP,
    Overflow = sys::BOBCAT_ERR_OVERFLOW,
    BadState = sys::BOBCAT_ERR_BAD_STATE,
    Duplicate = sys::BOBCAT_ERR_DUPLICATE,
    NeedMore = sys::BOBCAT_ERR_NEED_MORE,
    Calibration = sys::BOBCAT_ERR_CALIBRATION,
    Internal = sys::BOBCAT_ERR_INTERNAL,
    AbiMismatch = sys::BOBCAT_ERR_ABI_MISMATCH,
    BudgetExhausted = sys::BOBCAT_ERR_BUDGET_EXHAUSTED,
}

impl Status {
    /// Converts a raw C `bobcat_status_t` into a [`Status`] if recognized.
    pub fn from_raw(code: sys::bobcat_status_t) -> Option<Self> {
        match code {
            sys::BOBCAT_OK => Some(Self::Ok),
            sys::BOBCAT_ERR_REJECTED_UNVERIFIED => Some(Self::RejectedUnverified),
            sys::BOBCAT_ERR_UNCORRECTABLE => Some(Self::Uncorrectable),
            sys::BOBCAT_ERR_INVALID_ARG => Some(Self::InvalidArg),
            sys::BOBCAT_ERR_BUFFER_TOO_SMALL => Some(Self::BufferTooSmall),
            sys::BOBCAT_ERR_WORKSPACE_TOO_SMALL => Some(Self::WorkspaceTooSmall),
            sys::BOBCAT_ERR_UNALIGNED_WORKSPACE => Some(Self::UnalignedWorkspace),
            sys::BOBCAT_ERR_UNSUPPORTED_ISA => Some(Self::UnsupportedIsa),
            sys::BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED => Some(Self::ExperimentalOptInRequired),
            sys::BOBCAT_ERR_UNSUPPORTED_PROFILE => Some(Self::UnsupportedProfile),
            sys::BOBCAT_ERR_OVERLAP => Some(Self::Overlap),
            sys::BOBCAT_ERR_OVERFLOW => Some(Self::Overflow),
            sys::BOBCAT_ERR_BAD_STATE => Some(Self::BadState),
            sys::BOBCAT_ERR_DUPLICATE => Some(Self::Duplicate),
            sys::BOBCAT_ERR_NEED_MORE => Some(Self::NeedMore),
            sys::BOBCAT_ERR_CALIBRATION => Some(Self::Calibration),
            sys::BOBCAT_ERR_INTERNAL => Some(Self::Internal),
            sys::BOBCAT_ERR_ABI_MISMATCH => Some(Self::AbiMismatch),
            sys::BOBCAT_ERR_BUDGET_EXHAUSTED => Some(Self::BudgetExhausted),
            _ => None,
        }
    }
}

/// Error returned by Bobcat C99 API calls.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Error {
    pub(crate) code: sys::bobcat_status_t,
}

impl Error {
    /// Raw C `bobcat_status_t` value.
    pub const fn code(self) -> sys::bobcat_status_t {
        self.code
    }

    /// Typed [`Status`] enum variant if recognized.
    pub fn status(self) -> Option<Status> {
        Status::from_raw(self.code)
    }

    /// Static C status name returned by `bobcat_status_string`.
    pub fn message(self) -> &'static str {
        status_string(self.code)
    }
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{} ({})", self.message(), self.code)
    }
}

impl std::error::Error for Error {}

/// Result type returned by safe Bobcat operations.
pub type Result<T> = core::result::Result<T, Error>;

#[inline]
pub(crate) fn check(code: sys::bobcat_status_t) -> Result<()> {
    if code == sys::BOBCAT_OK {
        Ok(())
    } else {
        Err(Error { code })
    }
}

/// CPU ISA selector mirroring `bobcat_isa_t` (8 concrete ISA tiers + `Auto` runtime dispatch).
#[repr(u32)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash)]
pub enum Isa {
    #[default]
    Auto = sys::BOBCAT_ISA_AUTO,
    Scalar = sys::BOBCAT_ISA_SCALAR,
    Ssse3 = sys::BOBCAT_ISA_SSSE3,
    Avx2 = sys::BOBCAT_ISA_AVX2,
    Avx2Gfni = sys::BOBCAT_ISA_AVX2_GFNI,
    Avx512 = sys::BOBCAT_ISA_AVX512,
    Avx512Gfni = sys::BOBCAT_ISA_AVX512_GFNI,
    Neon = sys::BOBCAT_ISA_NEON,
    WasmSimd128 = sys::BOBCAT_ISA_WASM_SIMD128,
}

impl Isa {
    /// Converts a raw C `bobcat_isa_t` into an [`Isa`] if recognized.
    pub fn from_raw(raw: sys::bobcat_isa_t) -> Option<Self> {
        match raw {
            sys::BOBCAT_ISA_AUTO => Some(Self::Auto),
            sys::BOBCAT_ISA_SCALAR => Some(Self::Scalar),
            sys::BOBCAT_ISA_SSSE3 => Some(Self::Ssse3),
            sys::BOBCAT_ISA_AVX2 => Some(Self::Avx2),
            sys::BOBCAT_ISA_AVX2_GFNI => Some(Self::Avx2Gfni),
            sys::BOBCAT_ISA_AVX512 => Some(Self::Avx512),
            sys::BOBCAT_ISA_AVX512_GFNI => Some(Self::Avx512Gfni),
            sys::BOBCAT_ISA_NEON => Some(Self::Neon),
            sys::BOBCAT_ISA_WASM_SIMD128 => Some(Self::WasmSimd128),
            _ => None,
        }
    }

    /// Human-readable ISA name returned by `bobcat_isa_name`.
    pub fn name(self) -> &'static str {
        isa_name(self)
    }
}

/// Returns the Bobcat library version string (`"2.0.0"`).
pub fn version_string() -> &'static str {
    sys::enforce_abi_link_guard();
    let ptr = unsafe { sys::bobcat_version_string() };
    if ptr.is_null() {
        ""
    } else {
        unsafe { CStr::from_ptr(ptr) }.to_str().unwrap_or("")
    }
}

/// Returns the compiled C99 ABI version (`BOBCAT_ABI_VERSION`, `0x0002_0000`).
pub fn abi_version() -> u32 {
    sys::enforce_abi_link_guard();
    unsafe { sys::bobcat_abi_version() }
}

/// Returns the required workspace alignment in bytes (`64`).
pub fn workspace_alignment() -> usize {
    unsafe { sys::bobcat_workspace_alignment() }
}

/// Returns the highest compiled and host-supported `BOBCAT_2.0` ISA tier.
pub fn detected_isa() -> Isa {
    Isa::from_raw(unsafe { sys::bobcat_detected_isa() }).unwrap_or(Isa::Scalar)
}

/// Returns the human-readable name of an [`Isa`] tier via `bobcat_isa_name`.
pub fn isa_name(isa: Isa) -> &'static str {
    let ptr = unsafe { sys::bobcat_isa_name(isa as sys::bobcat_isa_t) };
    if ptr.is_null() {
        "unknown"
    } else {
        unsafe { CStr::from_ptr(ptr) }
            .to_str()
            .unwrap_or("unknown")
    }
}

/// Returns the static C status string for a raw `bobcat_status_t`.
pub fn status_string(code: sys::bobcat_status_t) -> &'static str {
    let ptr = unsafe { sys::bobcat_status_string(code) };
    if ptr.is_null() {
        "BOBCAT_ERR_UNKNOWN"
    } else {
        unsafe { CStr::from_ptr(ptr) }
            .to_str()
            .unwrap_or("BOBCAT_ERR_UNKNOWN")
    }
}

/// Internal heap-owned aligned memory buffer with deterministic `Drop`.
pub(crate) struct AlignedBuf {
    ptr: NonNull<u8>,
    layout: Layout,
    len: usize,
}

impl fmt::Debug for AlignedBuf {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("AlignedBuf")
            .field("len", &self.len)
            .field("align", &self.layout.align())
            .finish()
    }
}

impl AlignedBuf {
    pub(crate) fn new(len: usize, align: usize) -> Result<Self> {
        let alloc_len = len.max(align);
        let layout = Layout::from_size_align(alloc_len, align).map_err(|_| Error {
            code: sys::BOBCAT_ERR_OVERFLOW,
        })?;
        // SAFETY: `alloc_len >= align > 0` and `align` is a power of two.
        let raw = unsafe { alloc_zeroed(layout) };
        let ptr = NonNull::new(raw).ok_or(Error {
            code: sys::BOBCAT_ERR_INTERNAL,
        })?;
        Ok(Self { ptr, layout, len })
    }

    #[cfg(feature = "soft-decision")]
    #[inline]
    pub(crate) fn as_ro(&self) -> sys::bobcat_ro_t {
        sys::bobcat_ro_t {
            data: self.ptr.as_ptr().cast::<c_void>(),
            bytes: self.len,
        }
    }

    #[cfg(feature = "soft-decision")]
    #[inline]
    pub(crate) fn as_rw(&mut self) -> sys::bobcat_rw_t {
        sys::bobcat_rw_t {
            data: self.ptr.as_ptr().cast::<c_void>(),
            bytes: self.len,
        }
    }

    #[inline]
    pub(crate) fn as_mut_ptr(&mut self) -> *mut c_void {
        self.ptr.as_ptr().cast::<c_void>()
    }

    #[inline]
    pub(crate) fn len(&self) -> usize {
        self.len
    }

    #[inline]
    pub(crate) fn alignment(&self) -> usize {
        self.layout.align()
    }
}

impl Drop for AlignedBuf {
    fn drop(&mut self) {
        // SAFETY: `self.ptr` was allocated with `self.layout` in `AlignedBuf::new`.
        unsafe { dealloc(self.ptr.as_ptr(), self.layout) };
    }
}

// ==========================================================================
// Primary BOBCAT_2.0 Arbitrary-(n, k) Bit-FEC & Layer-2 Safe API
// ==========================================================================

/// Packed LSB-first byte length `ceil(bits / 8)` matching `bobcat_packed_bytes`.
#[inline]
pub const fn packed_bytes(bits: u32) -> usize {
    ((bits as usize) + 7) >> 3
}

/// Returns `true` when `(n_bits, k_bits)` is valid (`1 <= k_bits <= n_bits <= BOBCAT_MAX_N_BITS`).
#[inline]
pub fn params_valid(n_bits: u32, k_bits: u32) -> bool {
    unsafe { sys::bobcat_params_valid(n_bits, k_bits) }
}

/// Search effort tier for `BOBCAT_2.0` soft/hard decoding (`bobcat_effort_t`).
#[repr(u32)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash)]
pub enum Effort {
    UltraFast = sys::BOBCAT_EFFORT_ULTRA_FAST,
    Fast = sys::BOBCAT_EFFORT_FAST,
    Balanced = sys::BOBCAT_EFFORT_BALANCED,
    #[default]
    Deep = sys::BOBCAT_EFFORT_DEEP,
}

impl Effort {
    /// Converts a raw `bobcat_effort_t` into [`Effort`] if recognized.
    pub fn from_raw(raw: sys::bobcat_effort_t) -> Option<Self> {
        match raw {
            sys::BOBCAT_EFFORT_ULTRA_FAST => Some(Self::UltraFast),
            sys::BOBCAT_EFFORT_FAST => Some(Self::Fast),
            sys::BOBCAT_EFFORT_BALANCED => Some(Self::Balanced),
            sys::BOBCAT_EFFORT_DEEP => Some(Self::Deep),
            _ => None,
        }
    }
}

/// Returns the required scratch byte count for the selected parameters.
pub fn scratch_bytes(n_bits: u32, k_bits: u32, effort: Effort, flags: u32) -> Result<usize> {
    let req = unsafe {
        sys::bobcat_scratch_bytes(n_bits, k_bits, effort as sys::bobcat_effort_t, flags)
    };
    if req == 0 {
        Err(Error {
            code: sys::BOBCAT_ERR_INVALID_ARG,
        })
    } else {
        Ok(req)
    }
}

/// Reusable 64-byte-aligned scratch memory for zero-allocation `BOBCAT_2.0` decode calls.
///
/// `FecScratch` is `Send`; concurrent worker threads each hold their own `FecScratch`.
#[derive(Debug)]
pub struct FecScratch {
    buf: AlignedBuf,
}

// SAFETY: `FecScratch` uniquely owns its aligned heap allocation with no thread-local affinity.
unsafe impl Send for FecScratch {}

impl FecScratch {
    /// Allocates a 64-byte-aligned scratch buffer of `bytes` (`> 0`).
    pub fn new(bytes: usize) -> Result<Self> {
        if bytes == 0 {
            return Err(Error {
                code: sys::BOBCAT_ERR_INVALID_ARG,
            });
        }
        let align = workspace_alignment().max(BOBCAT_WORKSPACE_ALIGN);
        Ok(Self {
            buf: AlignedBuf::new(bytes, align)?,
        })
    }

    /// Allocates a scratch buffer sized for `(n_bits, k_bits, effort, flags)`.
    pub fn for_params(n_bits: u32, k_bits: u32, effort: Effort, flags: u32) -> Result<Self> {
        Self::new(scratch_bytes(n_bits, k_bits, effort, flags)?)
    }

    /// Allocates the `8 KiB` (`8,192 B`) clean greedy-only scratch tier for single-block ZT / identity / repetition decodes.
    pub fn greedy_8k() -> Result<Self> {
        Self::new(8_192)
    }

    /// Allocates the `32 KiB` (`32,768 B`) L1 scratch tier covering all `BOBCAT_FLAG_LOW_RAM_32K` calls.
    pub fn l1_32k() -> Result<Self> {
        Self::new(32_768)
    }

    /// Allocates the `512 KiB` (`524,288 B`) universal L2 scratch tier covering all `(n, k)` and efforts.
    pub fn l2_512k() -> Result<Self> {
        Self::new(524_288)
    }

    /// Grows the scratch buffer if `min_bytes > self.len()` (no-op when already large enough).
    pub fn ensure(&mut self, min_bytes: usize) -> Result<()> {
        if min_bytes <= self.buf.len() {
            return Ok(());
        }
        let align = self.buf.alignment();
        self.buf = AlignedBuf::new(min_bytes, align)?;
        Ok(())
    }

    /// Scratch capacity in bytes.
    #[inline]
    pub fn len(&self) -> usize {
        self.buf.len()
    }

    /// Returns `false` because `FecScratch` always holds `>= 1` byte.
    #[inline]
    pub fn is_empty(&self) -> bool {
        self.buf.len() == 0
    }

    /// Scratch alignment in bytes (`>= 64`).
    #[inline]
    pub fn alignment(&self) -> usize {
        self.buf.alignment()
    }

    /// Mutable raw pointer to the 64-byte-aligned scratch region.
    #[inline]
    pub fn as_mut_ptr(&mut self) -> *mut c_void {
        self.buf.as_mut_ptr()
    }
}

/// Diagnostic summary returned by `BOBCAT_2.0` soft and hard decode calls (`bobcat_diag_t`).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct FecDiag {
    raw: sys::bobcat_diag_t,
}

impl FecDiag {
    /// Raw C `bobcat_diag_t` record.
    #[inline]
    pub const fn as_raw(&self) -> &sys::bobcat_diag_t {
        &self.raw
    }

    /// Total candidate verification callback invocations used.
    #[inline]
    pub const fn verify_calls(&self) -> u32 {
        self.raw.verify_calls
    }

    /// Number of sub-blocks (one for the 1.0 codec).
    #[inline]
    pub const fn subblocks(&self) -> u32 {
        self.raw.subblocks
    }

    /// Number of sub-blocks whose internal trellis/algebraic check verified cleanly.
    #[inline]
    pub const fn subblocks_verified(&self) -> u32 {
        self.raw.subblocks_verified
    }

    /// Highest [`Effort`] tier executed before returning.
    #[inline]
    pub fn effort_used(&self) -> Effort {
        Effort::from_raw(self.raw.effort_used).unwrap_or(Effort::Fast)
    }

    /// Concrete [`Isa`] tier executed by the decoder.
    #[inline]
    pub fn isa_used(&self) -> Isa {
        Isa::from_raw(self.raw.isa_used).unwrap_or(Isa::Scalar)
    }

    /// Bitmask of `BOBCAT_DIAG_FLAG_*` flags.
    #[inline]
    pub const fn flags_out(&self) -> u32 {
        self.raw.flags_out
    }

    /// `true` when accepted by `verify_cb` (or exact `k == n` identity).
    #[inline]
    pub const fn is_verified(&self) -> bool {
        (self.raw.flags_out & BOBCAT_DIAG_FLAG_VERIFIED) != 0
    }

    /// `true` when returned under explicit `BOBCAT_FLAG_ALLOW_UNVERIFIED` without external auth.
    #[inline]
    pub const fn is_unverified_best(&self) -> bool {
        (self.raw.flags_out & BOBCAT_DIAG_FLAG_UNVERIFIED_BEST) != 0
    }

    /// `true` when executed inside the `32 KiB` L1 workspace tier.
    #[inline]
    pub const fn is_low_ram_32k(&self) -> bool {
        (self.raw.flags_out & BOBCAT_DIAG_FLAG_LOW_RAM_32K) != 0
    }

    /// `true` when candidate search stopped because `max_verify_calls` was exhausted.
    #[inline]
    pub const fn is_budget_hit(&self) -> bool {
        (self.raw.flags_out & BOBCAT_DIAG_FLAG_BUDGET_HIT) != 0
    }
}

/// Zero-allocation native `Sip40` candidate verifier configuration for [`DecodeOpts::with_sip40`].
#[derive(Clone, Copy, Debug)]
pub struct Sip40Params<'a> {
    pub n_bits: u32,
    pub frame_id: u32,
    pub mac_key: &'a [u8; BOBCAT_SIP40_KEY_BYTES],
    pub whiten_key: &'a [u8; BOBCAT_SIP40_KEY_BYTES],
}

impl<'a> Sip40Params<'a> {
    /// Creates a native `Sip40` candidate authentication context.
    #[inline]
    pub const fn new(
        n_bits: u32,
        frame_id: u32,
        mac_key: &'a [u8; BOBCAT_SIP40_KEY_BYTES],
        whiten_key: &'a [u8; BOBCAT_SIP40_KEY_BYTES],
    ) -> Self {
        Self {
            n_bits,
            frame_id,
            mac_key,
            whiten_key,
        }
    }
}

#[repr(C)]
struct NativeSip40Ctx {
    n_bits: u32,
    frame_id: u32,
    mac_key: *const u8,
    whiten_key: *const u8,
}

unsafe extern "C" fn native_sip40_verify_cb(
    candidate_msg_bytes: *const u8,
    k_bits: u32,
    verify_ctx: *mut c_void,
) -> bool {
    let ctx = unsafe { &*(verify_ctx as *const NativeSip40Ctx) };
    unsafe {
        sys::bobcat_sip40_open(
            ctx.n_bits,
            k_bits,
            ctx.frame_id,
            ctx.mac_key,
            ctx.whiten_key,
            candidate_msg_bytes,
            core::ptr::null_mut(),
        ) == sys::BOBCAT_OK
    }
}

struct ClosureVerifyCtx<'f, F> {
    cb: &'f mut F,
    panic_payload: Option<Box<dyn core::any::Any + Send + 'static>>,
}

unsafe extern "C" fn closure_verify_trampoline<F>(
    candidate_msg_bytes: *const u8,
    k_bits: u32,
    verify_ctx: *mut c_void,
) -> bool
where
    F: FnMut(&[u8], u32) -> bool,
{
    let ctx = unsafe { &mut *(verify_ctx as *mut ClosureVerifyCtx<'_, F>) };
    if ctx.panic_payload.is_some() {
        return false;
    }
    let kb = packed_bytes(k_bits);
    let slice = if kb == 0 || candidate_msg_bytes.is_null() {
        &[]
    } else {
        unsafe { core::slice::from_raw_parts(candidate_msg_bytes, kb) }
    };
    match catch_unwind(AssertUnwindSafe(|| (ctx.cb)(slice, k_bits))) {
        Ok(accepted) => accepted,
        Err(payload) => {
            ctx.panic_payload = Some(payload);
            false
        }
    }
}

/// Safe configuration builder for `BOBCAT_2.0` [`decode_soft`] and [`decode_hard`].
#[derive(Clone, Copy, Debug)]
pub struct DecodeOpts<'a> {
    pub effort: Effort,
    pub flags: u32,
    pub max_verify_calls: u32,
    pub isa: Isa,
    pub sip40: Option<Sip40Params<'a>>,
    pub known_mask: Option<&'a [u8]>,
    pub known_bits: Option<&'a [u8]>,
}

impl Default for DecodeOpts<'_> {
    fn default() -> Self {
        Self::new()
    }
}

impl<'a> DecodeOpts<'a> {
    /// Default options (`Effort::Deep` progressive max_effort, `max_verify_calls = 64`, `Isa::Auto`, fail-closed).
    #[inline]
    pub const fn new() -> Self {
        Self {
            effort: Effort::Deep,
            flags: 0,
            max_verify_calls: BOBCAT_DEFAULT_VERIFY_CALLS,
            isa: Isa::Auto,
            sip40: None,
            known_mask: None,
            known_bits: None,
        }
    }

    /// Selects the decoder [`Effort`] tier.
    #[inline]
    pub const fn with_effort(mut self, effort: Effort) -> Self {
        self.effort = effort;
        self
    }

    /// Replaces `flags` (`BOBCAT_FLAG_*`).
    #[inline]
    pub const fn with_flags(mut self, flags: u32) -> Self {
        self.flags = flags;
        self
    }

    /// Enables `BOBCAT_FLAG_LOW_RAM_32K` (`<= 32 KiB` L1 workspace).
    #[inline]
    pub const fn low_ram_32k(mut self) -> Self {
        self.flags |= BOBCAT_FLAG_LOW_RAM_32K;
        self
    }

    /// Enables `BOBCAT_FLAG_ALLOW_UNVERIFIED` (explicit opt-in when no external verifier is supplied).
    #[inline]
    pub const fn allow_unverified(mut self) -> Self {
        self.flags |= BOBCAT_FLAG_ALLOW_UNVERIFIED;
        self
    }

    /// Enables `BOBCAT_FLAG_GREEDY_ONLY` (`O(n)` zero-disagreement clean pre-pass).
    #[inline]
    pub const fn greedy_only(mut self) -> Self {
        self.flags |= BOBCAT_FLAG_GREEDY_ONLY;
        self
    }

    /// Sets the maximum candidate verifier calls (`0` uses `BOBCAT_DEFAULT_VERIFY_CALLS = 64`).
    #[inline]
    pub const fn with_max_verify_calls(mut self, max_calls: u32) -> Self {
        self.max_verify_calls = max_calls;
        self
    }

    /// Forces a specific [`Isa`] tier (or [`Isa::Auto`]).
    #[inline]
    pub const fn with_isa(mut self, isa: Isa) -> Self {
        self.isa = isa;
        self
    }

    /// Attaches a zero-allocation native `Sip40` verifier (`bobcat_sip40_open`).
    #[inline]
    pub const fn with_sip40(mut self, sip40: Sip40Params<'a>) -> Self {
        self.sip40 = Some(sip40);
        self
    }

    /// Pins known message bit positions (`known_mask` & `known_bits`, each `>= packed_bytes(k_bits)`).
    #[inline]
    pub const fn with_known_bits(mut self, known_mask: &'a [u8], known_bits: &'a [u8]) -> Self {
        self.known_mask = Some(known_mask);
        self.known_bits = Some(known_bits);
        self
    }

    fn validate_known_slices(&self, k_bits: u32) -> Result<(*const u8, *const u8)> {
        let kb = packed_bytes(k_bits);
        match (self.known_mask, self.known_bits) {
            (None, None) => Ok((core::ptr::null(), core::ptr::null())),
            (Some(m), Some(b)) => {
                if m.len() < kb || b.len() < kb {
                    return Err(Error {
                        code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
                    });
                }
                Ok((m.as_ptr(), b.as_ptr()))
            }
            _ => Err(Error {
                code: sys::BOBCAT_ERR_INVALID_ARG,
            }),
        }
    }
}

/// Encodes `k_bits` LSB-first message bits into `n_bits` LSB-first codeword bits (`0` heap allocations).
pub fn encode(n_bits: u32, k_bits: u32, msg: &[u8], codeword_out: &mut [u8]) -> Result<()> {
    if !params_valid(n_bits, k_bits) {
        return Err(Error {
            code: sys::BOBCAT_ERR_INVALID_ARG,
        });
    }
    let kb = packed_bytes(k_bits);
    let nb = packed_bytes(n_bits);
    if msg.len() < kb || codeword_out.len() < nb {
        return Err(Error {
            code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
        });
    }
    check(unsafe {
        sys::bobcat_encode(n_bits, k_bits, msg.as_ptr(), codeword_out.as_mut_ptr())
    })
}

/// Wire identifier for this build and geometry. Zero means unavailable.
pub fn wire_fingerprint(n_bits: u32, k_bits: u32) -> u64 {
    unsafe { sys::bobcat_wire_fingerprint(n_bits, k_bits) }
}

/// Immutable Bit-FEC plan. Reuse with independent scratch buffers.
#[derive(Debug)]
pub struct FecPlan {
    n: u32,
    k: u32,
    buf: AlignedBuf,
}

impl FecPlan {
    pub fn new(n: u32, k: u32) -> Result<Self> {
        let len = unsafe { sys::bobcat_plan_bytes(n, k) };
        if len == 0 {
            return Err(Error { code: sys::BOBCAT_ERR_INVALID_ARG });
        }
        let mut buf = AlignedBuf::new(len, workspace_alignment())?;
        check(unsafe { sys::bobcat_fec_plan_init(n, k, buf.as_mut_ptr(), len) })?;
        Ok(Self { n, k, buf })
    }

    /// Returns a snapshot of the wire, engine, and per-policy scratch sizes.
    pub fn info(&self) -> Result<FecPlanInfo> {
        let mut info = FecPlanInfo::default();
        check(unsafe { sys::bobcat_plan_info(self.buf.ptr.as_ptr().cast(), &mut info) })?;
        Ok(info)
    }

    pub fn encode(&self, msg: &[u8], out: &mut [u8]) -> Result<()> {
        if msg.len() < packed_bytes(self.k) || out.len() < packed_bytes(self.n) {
            return Err(Error { code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL });
        }
        check(unsafe {
            sys::bobcat_encode_with_plan(self.buf.ptr.as_ptr().cast(), msg.as_ptr(), out.as_mut_ptr())
        })
    }

    pub fn decode_soft(&self, llr: &[i8], opts: &DecodeOpts<'_>, scratch: &mut FecScratch,
                       out: &mut [u8]) -> Result<FecDiag> {
        decode_impl(SoftCode::Planned(self), Samples::Q4(llr), opts, scratch, out, None)
    }

    /// Decode native signed Q8 samples with this immutable plan.
    pub fn decode_soft_q8(&self, llr: &[i16], opts: &DecodeOpts<'_>, scratch: &mut FecScratch,
                          out: &mut [u8]) -> Result<FecDiag> {
        decode_impl(SoftCode::Planned(self), Samples::Q8(llr), opts, scratch, out, None)
    }

    /// Decode signed Q4 samples with a per-call verifier.
    pub fn decode_soft_with<F>(&self, llr: &[i8], opts: &DecodeOpts<'_>, verify_fn: F,
                                 scratch: &mut FecScratch, out: &mut [u8]) -> Result<FecDiag>
    where
        F: FnMut(&[u8], u32) -> bool,
    {
        decode_with(SoftCode::Planned(self), Samples::Q4(llr), opts, verify_fn, scratch, out)
    }

    /// Decode signed Q8 samples with a per-call verifier.
    pub fn decode_soft_q8_with<F>(&self, llr: &[i16], opts: &DecodeOpts<'_>, verify_fn: F,
                                 scratch: &mut FecScratch, out: &mut [u8]) -> Result<FecDiag>
    where
        F: FnMut(&[u8], u32) -> bool,
    {
        decode_with(SoftCode::Planned(self), Samples::Q8(llr), opts, verify_fn, scratch, out)
    }
}

/// Decodes `n_bits` signed Q4 (`i8`) LLRs into `k_bits` LSB-first message bits (`0` heap allocations).
///
/// Uses [`DecodeOpts::sip40`] if configured; otherwise requires [`DecodeOpts::allow_unverified`]
/// (or `k_bits == n_bits`). On any error or rejection, `msg_out` is guaranteed untouched.
pub fn decode_soft(
    n_bits: u32,
    k_bits: u32,
    llr_q4: &[i8],
    opts: &DecodeOpts<'_>,
    scratch: &mut FecScratch,
    msg_out: &mut [u8],
) -> Result<FecDiag> {
    decode_impl(SoftCode::Direct(n_bits, k_bits), Samples::Q4(llr_q4), opts, scratch, msg_out, None)
}

/// Decode signed Q8 samples. The scratch size is identical to Q4.
pub fn decode_soft_q8(
    n_bits: u32,
    k_bits: u32,
    llr_q8: &[i16],
    opts: &DecodeOpts<'_>,
    scratch: &mut FecScratch,
    msg_out: &mut [u8],
) -> Result<FecDiag> {
    decode_impl(SoftCode::Direct(n_bits, k_bits), Samples::Q8(llr_q8), opts, scratch, msg_out, None)
}

#[derive(Clone, Copy)]
enum SoftCode<'a> {
    Direct(u32, u32),
    Planned(&'a FecPlan),
}

#[derive(Clone, Copy)]
enum Samples<'a> {
    Q4(&'a [i8]),
    Q8(&'a [i16]),
}

fn decode_impl(
    code: SoftCode<'_>,
    samples: Samples<'_>,
    opts: &DecodeOpts<'_>,
    scratch: &mut FecScratch,
    msg_out: &mut [u8],
    verifier: Option<(sys::bobcat_verify_fn, *mut c_void)>,
) -> Result<FecDiag> {
    let (n_bits, k_bits) = match code {
        SoftCode::Direct(n, k) => (n, k),
        SoftCode::Planned(plan) => (plan.n, plan.k),
    };
    let count = match samples {
        Samples::Q4(x) => x.len(),
        Samples::Q8(x) => x.len(),
    };
    if !params_valid(n_bits, k_bits) {
        return Err(Error {
            code: sys::BOBCAT_ERR_INVALID_ARG,
        });
    }
    if count < (n_bits as usize) || msg_out.len() < packed_bytes(k_bits) {
        return Err(Error {
            code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
        });
    }
    let (km_ptr, kb_ptr) = opts.validate_known_slices(k_bits)?;
    let mut sip_ctx = NativeSip40Ctx {
        n_bits: 0,
        frame_id: 0,
        mac_key: core::ptr::null(),
        whiten_key: core::ptr::null(),
    };
    let (verify_cb, verify_ctx): (sys::bobcat_verify_fn, *mut c_void) =
        if let Some(cb) = verifier {
            cb
        } else if let Some(sip) = opts.sip40 {
            if sip.n_bits != n_bits {
                return Err(Error {
                    code: sys::BOBCAT_ERR_INVALID_ARG,
                });
            }
            sip_ctx.n_bits = sip.n_bits;
            sip_ctx.frame_id = sip.frame_id;
            sip_ctx.mac_key = sip.mac_key.as_ptr();
            sip_ctx.whiten_key = sip.whiten_key.as_ptr();
            (
                Some(native_sip40_verify_cb),
                (&mut sip_ctx as *mut NativeSip40Ctx).cast::<c_void>(),
            )
        } else {
            (None, core::ptr::null_mut())
        };
    let raw_opts = sys::bobcat_decode_opts_t {
        effort: opts.effort as sys::bobcat_effort_t,
        flags: opts.flags,
        max_verify_calls: opts.max_verify_calls,
        isa: opts.isa as sys::bobcat_isa_t,
        verify_cb,
        verify_ctx,
        known_mask: km_ptr,
        known_bits: kb_ptr,
    };
    let mut diag = FecDiag::default();
    let st = unsafe {
        match (code, samples) {
            (SoftCode::Planned(p), Samples::Q4(q)) => sys::bobcat_decode_soft_with_plan(
                p.buf.ptr.as_ptr().cast(), q.as_ptr(), &raw_opts, scratch.as_mut_ptr(),
                scratch.len(), msg_out.as_mut_ptr(), &mut diag.raw,
            ),
            (SoftCode::Planned(p), Samples::Q8(q)) => sys::bobcat_decode_soft_q8_with_plan(
                p.buf.ptr.as_ptr().cast(), q.as_ptr(), &raw_opts, scratch.as_mut_ptr(),
                scratch.len(), msg_out.as_mut_ptr(), &mut diag.raw,
            ),
            (SoftCode::Direct(n, k), Samples::Q4(q)) => sys::bobcat_decode_soft(
                n, k, q.as_ptr(), &raw_opts, scratch.as_mut_ptr(),
                scratch.len(), msg_out.as_mut_ptr(), &mut diag.raw,
            ),
            (SoftCode::Direct(n, k), Samples::Q8(q)) => sys::bobcat_decode_soft_q8(
                n, k, q.as_ptr(), &raw_opts, scratch.as_mut_ptr(),
                scratch.len(), msg_out.as_mut_ptr(), &mut diag.raw,
            ),
        }
    };
    check(st)?;
    Ok(diag)
}

/// Decodes `n_bits` signed Q4 (`i8`) LLRs using a custom Rust candidate-authentication closure.
///
/// Zero heap allocations on the normal execution path; any panic inside `verify_fn` is caught
/// cleanly before crossing the C FFI boundary and resumed once C returns.
pub fn decode_soft_with<F>(
    n_bits: u32,
    k_bits: u32,
    llr_q4: &[i8],
    opts: &DecodeOpts<'_>,
    verify_fn: F,
    scratch: &mut FecScratch,
    msg_out: &mut [u8],
) -> Result<FecDiag>
where
    F: FnMut(&[u8], u32) -> bool,
{
    decode_with(SoftCode::Direct(n_bits, k_bits), Samples::Q4(llr_q4), opts, verify_fn, scratch, msg_out)
}

/// Decode signed Q8 samples with a per-call verifier. Panics resume after the C call.
pub fn decode_soft_q8_with<F>(
    n_bits: u32,
    k_bits: u32,
    llr_q8: &[i16],
    opts: &DecodeOpts<'_>,
    verify_fn: F,
    scratch: &mut FecScratch,
    msg_out: &mut [u8],
) -> Result<FecDiag>
where
    F: FnMut(&[u8], u32) -> bool,
{
    decode_with(SoftCode::Direct(n_bits, k_bits), Samples::Q8(llr_q8), opts, verify_fn, scratch, msg_out)
}

fn decode_with<F>(
    code: SoftCode<'_>,
    samples: Samples<'_>,
    opts: &DecodeOpts<'_>,
    mut verify_fn: F,
    scratch: &mut FecScratch,
    msg_out: &mut [u8],
) -> Result<FecDiag>
where
    F: FnMut(&[u8], u32) -> bool,
{
    if opts.sip40.is_some() {
        return Err(Error { code: sys::BOBCAT_ERR_INVALID_ARG });
    }
    let mut cb_ctx = ClosureVerifyCtx {
        cb: &mut verify_fn,
        panic_payload: None,
    };
    let result = decode_impl(
        code, samples, opts, scratch, msg_out,
        Some((
            Some(closure_verify_trampoline::<F>),
            (&mut cb_ctx as *mut ClosureVerifyCtx<'_, F>).cast::<c_void>(),
        )),
    );
    if let Some(payload) = cb_ctx.panic_payload {
        resume_unwind(payload);
    }
    result
}

/// Decodes `n_bits` LSB-first hard-decision codeword bits into `k_bits` message bits (`0` heap allocations).
pub fn decode_hard(
    n_bits: u32,
    k_bits: u32,
    codeword: &[u8],
    opts: &DecodeOpts<'_>,
    scratch: &mut FecScratch,
    msg_out: &mut [u8],
) -> Result<FecDiag> {
    if !params_valid(n_bits, k_bits) {
        return Err(Error {
            code: sys::BOBCAT_ERR_INVALID_ARG,
        });
    }
    if codeword.len() < packed_bytes(n_bits) || msg_out.len() < packed_bytes(k_bits) {
        return Err(Error {
            code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
        });
    }
    let (km_ptr, kb_ptr) = opts.validate_known_slices(k_bits)?;
    let mut sip_ctx = NativeSip40Ctx {
        n_bits: 0,
        frame_id: 0,
        mac_key: core::ptr::null(),
        whiten_key: core::ptr::null(),
    };
    let (verify_cb, verify_ctx): (sys::bobcat_verify_fn, *mut c_void) =
        if let Some(sip) = opts.sip40 {
            if sip.n_bits != n_bits {
                return Err(Error {
                    code: sys::BOBCAT_ERR_INVALID_ARG,
                });
            }
            sip_ctx.n_bits = sip.n_bits;
            sip_ctx.frame_id = sip.frame_id;
            sip_ctx.mac_key = sip.mac_key.as_ptr();
            sip_ctx.whiten_key = sip.whiten_key.as_ptr();
            (
                Some(native_sip40_verify_cb),
                (&mut sip_ctx as *mut NativeSip40Ctx).cast::<c_void>(),
            )
        } else {
            (None, core::ptr::null_mut())
        };
    let raw_opts = sys::bobcat_decode_opts_t {
        effort: opts.effort as sys::bobcat_effort_t,
        flags: opts.flags,
        max_verify_calls: opts.max_verify_calls,
        isa: opts.isa as sys::bobcat_isa_t,
        verify_cb,
        verify_ctx,
        known_mask: km_ptr,
        known_bits: kb_ptr,
    };
    let mut diag = FecDiag::default();
    let st = unsafe {
        sys::bobcat_decode_hard(
            n_bits,
            k_bits,
            codeword.as_ptr(),
            &raw_opts,
            scratch.as_mut_ptr(),
            scratch.len(),
            msg_out.as_mut_ptr(),
            &mut diag.raw,
        )
    };
    check(st)?;
    Ok(diag)
}

/// Decodes `n_bits` LSB-first hard-decision codeword bits with a custom Rust candidate-authentication closure.
pub fn decode_hard_with<F>(
    n_bits: u32,
    k_bits: u32,
    codeword: &[u8],
    opts: &DecodeOpts<'_>,
    mut verify_fn: F,
    scratch: &mut FecScratch,
    msg_out: &mut [u8],
) -> Result<FecDiag>
where
    F: FnMut(&[u8], u32) -> bool,
{
    if !params_valid(n_bits, k_bits) || opts.sip40.is_some() {
        return Err(Error {
            code: sys::BOBCAT_ERR_INVALID_ARG,
        });
    }
    if codeword.len() < packed_bytes(n_bits) || msg_out.len() < packed_bytes(k_bits) {
        return Err(Error {
            code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
        });
    }
    let (km_ptr, kb_ptr) = opts.validate_known_slices(k_bits)?;
    let mut cb_ctx = ClosureVerifyCtx {
        cb: &mut verify_fn,
        panic_payload: None,
    };
    let raw_opts = sys::bobcat_decode_opts_t {
        effort: opts.effort as sys::bobcat_effort_t,
        flags: opts.flags,
        max_verify_calls: opts.max_verify_calls,
        isa: opts.isa as sys::bobcat_isa_t,
        verify_cb: Some(closure_verify_trampoline::<F>),
        verify_ctx: (&mut cb_ctx as *mut ClosureVerifyCtx<'_, F>).cast::<c_void>(),
        known_mask: km_ptr,
        known_bits: kb_ptr,
    };
    let mut diag = FecDiag::default();
    let st = unsafe {
        sys::bobcat_decode_hard(
            n_bits,
            k_bits,
            codeword.as_ptr(),
            &raw_opts,
            scratch.as_mut_ptr(),
            scratch.len(),
            msg_out.as_mut_ptr(),
            &mut diag.raw,
        )
    };
    if let Some(payload) = cb_ctx.panic_payload {
        resume_unwind(payload);
    }
    check(st)?;
    Ok(diag)
}

/// Scalar Q4 check-node box-plus `a [+] b` (`bobcat_boxplus_q4_i8`).
#[inline]
pub fn boxplus_q4_i8(a_q4: i8, b_q4: i8) -> i8 {
    unsafe { sys::bobcat_boxplus_q4_i8(a_q4, b_q4) }
}

/// Vectorized SIMD Q4 box-plus over `a_q4.len()` elements (`bobcat_boxplus_q4_array`).
pub fn boxplus_q4_array(a_q4: &[i8], b_q4: &[i8], out_q4: &mut [i8]) -> Result<()> {
    let n = a_q4.len();
    if b_q4.len() < n || out_q4.len() < n {
        return Err(Error {
            code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
        });
    }
    if n == 0 {
        return Ok(());
    }
    check(unsafe {
        sys::bobcat_boxplus_q4_array(a_q4.as_ptr(), b_q4.as_ptr(), n, out_q4.as_mut_ptr())
    })
}

/// Combines direct target Q4 LLRs with XOR-relay Q4 LLRs and a decoded partner codeword (`bobcat_combine_xor_q4`).
pub fn combine_xor_q4(
    n_bits: u32,
    rx_target_llr_q4: &[i8],
    rx_xor_llr_q4: &[i8],
    partner_codeword: &[u8],
    out_llr_q4: &mut [i8],
) -> Result<()> {
    if n_bits == 0 || n_bits > BOBCAT_MAX_N_BITS {
        return Err(Error {
            code: sys::BOBCAT_ERR_INVALID_ARG,
        });
    }
    let n = n_bits as usize;
    let nb = packed_bytes(n_bits);
    if rx_target_llr_q4.len() < n
        || rx_xor_llr_q4.len() < n
        || partner_codeword.len() < nb
        || out_llr_q4.len() < n
    {
        return Err(Error {
            code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
        });
    }
    check(unsafe {
        sys::bobcat_combine_xor_q4(
            n_bits,
            rx_target_llr_q4.as_ptr(),
            rx_xor_llr_q4.as_ptr(),
            partner_codeword.as_ptr(),
            out_llr_q4.as_mut_ptr(),
        )
    })
}

/// Huber / impulse-blanking soft limiter converting `i16` Q3 raw samples to `i8` Q4 LLRs (`bobcat_glare_filter_q4`).
pub fn glare_filter_q4(
    raw_samples_q3: &[i16],
    sat_mask: Option<&[u8]>,
    out_llr_q4: &mut [i8],
) -> Result<()> {
    let n = raw_samples_q3.len();
    if out_llr_q4.len() < n {
        return Err(Error {
            code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
        });
    }
    let sat_ptr = match sat_mask {
        Some(mask) => {
            let need = (n + 7) >> 3;
            if mask.len() < need {
                return Err(Error {
                    code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
                });
            }
            mask.as_ptr()
        }
        None => core::ptr::null(),
    };
    if n == 0 {
        return Ok(());
    }
    check(unsafe {
        sys::bobcat_glare_filter_q4(raw_samples_q3.as_ptr(), sat_ptr, n, out_llr_q4.as_mut_ptr())
    })
}

/// Spatial `2x2`-quad Bayesian optical/glare filter converting `i16` Q3 samples and optional
/// LSB-first packed saturation bits (`sat_lsb`, `ceil(valid_symbols / 8)` bytes) into
/// symmetric-rounded `i8` Q4 LLRs (`bobcat_glare_filter_quads224_q4`).
pub fn glare_filter_quads224_q4(
    raw_q3: &[i16],
    sat_lsb: Option<&[u8]>,
    valid_symbols: u32,
    out_q4: &mut [i8],
) -> Result<()> {
    if !(4..=224).contains(&valid_symbols) || (valid_symbols & 3) != 0 {
        return Err(Error {
            code: sys::BOBCAT_ERR_INVALID_ARG,
        });
    }
    let vs = valid_symbols as usize;
    if raw_q3.len() < vs || out_q4.len() < vs {
        return Err(Error {
            code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
        });
    }
    let sat_ptr = match sat_lsb {
        Some(sat) => {
            let need = (vs + 7) >> 3;
            if sat.len() < need {
                return Err(Error {
                    code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
                });
            }
            sat.as_ptr()
        }
        None => core::ptr::null(),
    };
    check(unsafe {
        sys::bobcat_glare_filter_quads224_q4(
            raw_q3.as_ptr(),
            sat_ptr,
            valid_symbols,
            out_q4.as_mut_ptr(),
        )
    })
}

/// Whitens `(k_bits - 40)` payload bits and appends a 40-bit keyed SipHash-2-4 tag (`bobcat_sip40_seal`).
pub fn sip40_seal(
    n_bits: u32,
    k_bits: u32,
    frame_id: u32,
    mac_key: &[u8; BOBCAT_SIP40_KEY_BYTES],
    whiten_key: &[u8; BOBCAT_SIP40_KEY_BYTES],
    payload: &[u8],
    framed_msg_out: &mut [u8],
) -> Result<()> {
    if !params_valid(n_bits, k_bits) || k_bits < BOBCAT_SIP40_TAG_BITS {
        return Err(Error {
            code: sys::BOBCAT_ERR_INVALID_ARG,
        });
    }
    let p_bytes = packed_bytes(k_bits - BOBCAT_SIP40_TAG_BITS);
    let k_bytes = packed_bytes(k_bits);
    if payload.len() < p_bytes || framed_msg_out.len() < k_bytes {
        return Err(Error {
            code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
        });
    }
    let p_ptr = if p_bytes == 0 {
        core::ptr::null()
    } else {
        payload.as_ptr()
    };
    check(unsafe {
        sys::bobcat_sip40_seal(
            n_bits,
            k_bits,
            frame_id,
            mac_key.as_ptr(),
            whiten_key.as_ptr(),
            p_ptr,
            framed_msg_out.as_mut_ptr(),
        )
    })
}

/// Verifies the 40-bit SipHash-2-4 tag in constant time and unwhitens `(k_bits - 40)` payload bits (`bobcat_sip40_open`).
pub fn sip40_open(
    n_bits: u32,
    k_bits: u32,
    frame_id: u32,
    mac_key: &[u8; BOBCAT_SIP40_KEY_BYTES],
    whiten_key: &[u8; BOBCAT_SIP40_KEY_BYTES],
    framed_msg: &[u8],
    payload_out: &mut [u8],
) -> Result<()> {
    if !params_valid(n_bits, k_bits) || k_bits < BOBCAT_SIP40_TAG_BITS {
        return Err(Error {
            code: sys::BOBCAT_ERR_INVALID_ARG,
        });
    }
    let p_bytes = packed_bytes(k_bits - BOBCAT_SIP40_TAG_BITS);
    let k_bytes = packed_bytes(k_bits);
    if framed_msg.len() < k_bytes || payload_out.len() < p_bytes {
        return Err(Error {
            code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
        });
    }
    let out_ptr = if p_bytes == 0 {
        core::ptr::null_mut()
    } else {
        payload_out.as_mut_ptr()
    };
    check(unsafe {
        sys::bobcat_sip40_open(
            n_bits,
            k_bits,
            frame_id,
            mac_key.as_ptr(),
            whiten_key.as_ptr(),
            framed_msg.as_ptr(),
            out_ptr,
        )
    })
}

/// Constant-time `Sip40` candidate verification without writing payload bytes (`payload_out == NULL`).
pub fn sip40_verify(
    n_bits: u32,
    k_bits: u32,
    frame_id: u32,
    mac_key: &[u8; BOBCAT_SIP40_KEY_BYTES],
    whiten_key: &[u8; BOBCAT_SIP40_KEY_BYTES],
    framed_msg: &[u8],
) -> bool {
    if !params_valid(n_bits, k_bits)
        || k_bits < BOBCAT_SIP40_TAG_BITS
        || framed_msg.len() < packed_bytes(k_bits)
    {
        return false;
    }
    unsafe {
        sys::bobcat_sip40_open(
            n_bits,
            k_bits,
            frame_id,
            mac_key.as_ptr(),
            whiten_key.as_ptr(),
            framed_msg.as_ptr(),
            core::ptr::null_mut(),
        ) == sys::BOBCAT_OK
    }
}

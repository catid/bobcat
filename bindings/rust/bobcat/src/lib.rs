//! Safe, zero-allocation Rust bindings for `catid/bobcat` (`BOBCAT_1.0`).
//!
//! Covers all 56 `BOBCAT_1.0` C99 ABI functions with:
//! - Immutable [`Context`] (`Send + Sync`) selecting any of the 8 ISA dispatch tiers.
//! - Reusable 64-byte-aligned [`Workspace`] (`Send`, intentionally `!Sync`) for strictly
//!   zero-allocation steady-state encoding, decoding, quantization, and verification.
//! - Exact preservation of `bobcat_verify` verify-then-commit (VTC) non-mutation semantics:
//!   on any error, caller output buffers and reports remain untouched.

#![deny(missing_debug_implementations)]

use bobcat_sys as sys;
use core::ffi::{c_void, CStr};
use core::fmt;
use core::marker::PhantomData;
use core::ptr::NonNull;
use std::alloc::{alloc_zeroed, dealloc, Layout};

pub use sys::{
    BOBCAT_ABI_VERSION, BOBCAT_CHECK_CRC, BOBCAT_CHECK_PARITY, BOBCAT_CHECK_REENCODE,
    BOBCAT_CHECK_SESSION, BOBCAT_CHECK_SYNC, BOBCAT_CHECK_SYNDROME, BOBCAT_CHECK_SYNTAX,
    BOBCAT_CHECK_TRACK, BOBCAT_EXPERIMENTAL_ADSB, BOBCAT_LOG_ZERO, BOBCAT_MAX_CANDIDATES,
    BOBCAT_MAX_OBSERVATIONS, BOBCAT_MAX_WORDS, BOBCAT_MODEL_REFERENCE, BOBCAT_MODEL_SIGN,
    BOBCAT_NO_INDEX, BOBCAT_TAIL_ANALYTIC, BOBCAT_TAIL_CELL, BOBCAT_TC63_IGNORE_FILLER,
    BOBCAT_VERSION_MAJOR,
    BOBCAT_VERSION_MINOR, BOBCAT_VERSION_PATCH, BOBCAT_V_CALIBRATED, BOBCAT_V_CHECKS_PASS,
    BOBCAT_V_CLAMPED, BOBCAT_V_COMPLETE, BOBCAT_V_ERASURE, BOBCAT_V_EXPERIMENTAL,
    BOBCAT_V_FOLDED, BOBCAT_V_FORNEY_PASS, BOBCAT_V_H0, BOBCAT_V_NP_PASS, BOBCAT_V_TAIL_BOUND,
    BOBCAT_GOLAY24_COSET_BALANCED, BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE,
    BOBCAT_SHORT_FLAG_POLARITY_INVARIANT, BOBCAT_V_POLARITY_FLIPPED,
    BOBCAT_V_TIE, BOBCAT_WORKSPACE_ALIGN,
};

/// Ignore-filler option for `ShortProfile::Tc63` (`GolayShortParams::with_uap(TC63_IGNORE_FILLER)`).
pub const TC63_IGNORE_FILLER: u32 = sys::BOBCAT_TC63_IGNORE_FILLER;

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
    AbiMismatch = sys::BOBCAT_ERR_ABI_MISMATCH,
    Overlap = sys::BOBCAT_ERR_OVERLAP,
    Overflow = sys::BOBCAT_ERR_OVERFLOW,
    BadState = sys::BOBCAT_ERR_BAD_STATE,
    Duplicate = sys::BOBCAT_ERR_DUPLICATE,
    NeedMore = sys::BOBCAT_ERR_NEED_MORE,
    Calibration = sys::BOBCAT_ERR_CALIBRATION,
    ReservedNonzero = sys::BOBCAT_ERR_RESERVED_NONZERO,
    Internal = sys::BOBCAT_ERR_INTERNAL,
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
            sys::BOBCAT_ERR_ABI_MISMATCH => Some(Self::AbiMismatch),
            sys::BOBCAT_ERR_OVERLAP => Some(Self::Overlap),
            sys::BOBCAT_ERR_OVERFLOW => Some(Self::Overflow),
            sys::BOBCAT_ERR_BAD_STATE => Some(Self::BadState),
            sys::BOBCAT_ERR_DUPLICATE => Some(Self::Duplicate),
            sys::BOBCAT_ERR_NEED_MORE => Some(Self::NeedMore),
            sys::BOBCAT_ERR_CALIBRATION => Some(Self::Calibration),
            sys::BOBCAT_ERR_RESERVED_NONZERO => Some(Self::ReservedNonzero),
            sys::BOBCAT_ERR_INTERNAL => Some(Self::Internal),
            _ => None,
        }
    }
}

/// Error returned by Bobcat C99 API calls.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Error {
    code: sys::bobcat_status_t,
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
        let ptr = unsafe { sys::bobcat_status_string(self.code) };
        if ptr.is_null() {
            "BOBCAT_ERR_UNKNOWN"
        } else {
            unsafe { CStr::from_ptr(ptr) }
                .to_str()
                .unwrap_or("BOBCAT_ERR_UNKNOWN")
        }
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
fn check(code: sys::bobcat_status_t) -> Result<()> {
    if code == sys::BOBCAT_OK {
        Ok(())
    } else {
        Err(Error { code })
    }
}

#[inline]
fn ro_slice(s: &[u8]) -> sys::bobcat_ro_t {
    if s.is_empty() {
        sys::bobcat_ro_t {
            data: core::ptr::null(),
            bytes: 0,
        }
    } else {
        sys::bobcat_ro_t {
            data: s.as_ptr().cast::<c_void>(),
            bytes: s.len(),
        }
    }
}

#[inline]
fn ro_opt_slice(s: Option<&[u8]>) -> sys::bobcat_ro_t {
    match s {
        Some(slice) => ro_slice(slice),
        None => sys::bobcat_ro_t {
            data: core::ptr::null(),
            bytes: 0,
        },
    }
}

#[inline]
fn ro_i16_slice(s: &[i16]) -> Result<sys::bobcat_ro_t> {
    if s.is_empty() {
        return Ok(sys::bobcat_ro_t {
            data: core::ptr::null(),
            bytes: 0,
        });
    }
    let bytes = s
        .len()
        .checked_mul(core::mem::size_of::<i16>())
        .ok_or(Error {
            code: sys::BOBCAT_ERR_OVERFLOW,
        })?;
    Ok(sys::bobcat_ro_t {
        data: s.as_ptr().cast::<c_void>(),
        bytes,
    })
}

#[inline]
fn rw_slice(s: &mut [u8]) -> sys::bobcat_rw_t {
    if s.is_empty() {
        sys::bobcat_rw_t {
            data: core::ptr::null_mut(),
            bytes: 0,
        }
    } else {
        sys::bobcat_rw_t {
            data: s.as_mut_ptr().cast::<c_void>(),
            bytes: s.len(),
        }
    }
}

#[inline]
fn rw_i8_slice(s: &mut [i8]) -> sys::bobcat_rw_t {
    if s.is_empty() {
        sys::bobcat_rw_t {
            data: core::ptr::null_mut(),
            bytes: 0,
        }
    } else {
        sys::bobcat_rw_t {
            data: s.as_mut_ptr().cast::<c_void>(),
            bytes: s.len(),
        }
    }
}

#[inline]
fn rw_i16_slice(s: &mut [i16]) -> Result<sys::bobcat_rw_t> {
    if s.is_empty() {
        return Ok(sys::bobcat_rw_t {
            data: core::ptr::null_mut(),
            bytes: 0,
        });
    }
    let bytes = s
        .len()
        .checked_mul(core::mem::size_of::<i16>())
        .ok_or(Error {
            code: sys::BOBCAT_ERR_OVERFLOW,
        })?;
    Ok(sys::bobcat_rw_t {
        data: s.as_mut_ptr().cast::<c_void>(),
        bytes,
    })
}

#[inline]
fn rw_u32_slice(s: &mut [u32]) -> Result<sys::bobcat_rw_t> {
    if s.is_empty() {
        return Ok(sys::bobcat_rw_t {
            data: core::ptr::null_mut(),
            bytes: 0,
        });
    }
    let bytes = s
        .len()
        .checked_mul(core::mem::size_of::<u32>())
        .ok_or(Error {
            code: sys::BOBCAT_ERR_OVERFLOW,
        })?;
    Ok(sys::bobcat_rw_t {
        data: s.as_mut_ptr().cast::<c_void>(),
        bytes,
    })
}

/// CPU ISA selector mirroring `bobcat_isa_t`.
#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum Isa {
    Auto = sys::BOBCAT_ISA_AUTO,
    Scalar = sys::BOBCAT_ISA_SCALAR,
    Ssse3 = sys::BOBCAT_ISA_SSSE3,
    Avx2 = sys::BOBCAT_ISA_AVX2,
    Avx2Gfni = sys::BOBCAT_ISA_AVX2_GFNI,
    Avx512 = sys::BOBCAT_ISA_AVX512,
    Avx512Gfni = sys::BOBCAT_ISA_AVX512_GFNI,
    Neon = sys::BOBCAT_ISA_NEON,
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
            _ => None,
        }
    }

    /// Human-readable ISA name returned by `bobcat_isa_name`.
    pub fn name(self) -> &'static str {
        let ptr = unsafe { sys::bobcat_isa_name(self as sys::bobcat_isa_t) };
        if ptr.is_null() {
            "unknown"
        } else {
            unsafe { CStr::from_ptr(ptr) }
                .to_str()
                .unwrap_or("unknown")
        }
    }
}

/// Returns the Bobcat library version string (`"1.0.0"`).
pub fn version_string() -> &'static str {
    let ptr = unsafe { sys::bobcat_version_string() };
    if ptr.is_null() {
        ""
    } else {
        unsafe { CStr::from_ptr(ptr) }.to_str().unwrap_or("")
    }
}

/// Returns the compiled C99 ABI version (`BOBCAT_ABI_VERSION`).
pub fn abi_version() -> u32 {
    unsafe { sys::bobcat_abi_version() }
}

/// Returns the required workspace alignment in bytes (`64`).
pub fn workspace_alignment() -> usize {
    unsafe { sys::bobcat_workspace_alignment() }
}

/// Returns the highest compiled and host-supported ISA tier.
pub fn detected_isa() -> Isa {
    Isa::from_raw(unsafe { sys::bobcat_detected_isa() }).unwrap_or(Isa::Scalar)
}

/// Internal heap-owned aligned memory buffer with deterministic `Drop`.
struct AlignedBuf {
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
    fn new(len: usize, align: usize) -> Result<Self> {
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

    #[inline]
    fn as_rw(&mut self) -> sys::bobcat_rw_t {
        if self.len == 0 {
            sys::bobcat_rw_t {
                data: core::ptr::null_mut(),
                bytes: 0,
            }
        } else {
            sys::bobcat_rw_t {
                data: self.ptr.as_ptr().cast::<c_void>(),
                bytes: self.len,
            }
        }
    }

    #[inline]
    fn len(&self) -> usize {
        self.len
    }

    #[inline]
    fn alignment(&self) -> usize {
        self.layout.align()
    }
}

impl Drop for AlignedBuf {
    fn drop(&mut self) {
        // SAFETY: `self.ptr` was allocated with `self.layout` in `AlignedBuf::new`.
        unsafe { dealloc(self.ptr.as_ptr(), self.layout) };
    }
}

const EMPTY_RAW_RX: sys::bobcat_rx_t = sys::bobcat_rx_t {
    policy: core::ptr::null(),
    data: sys::bobcat_llr_t {
        data: core::ptr::null(),
        count: 0,
        width: 0,
        reserved: 0,
    },
    reference: sys::bobcat_llr_t {
        data: core::ptr::null(),
        count: 0,
        width: 0,
        reserved: 0,
    },
};

/// Reusable 64-byte-aligned disposable workspace for zero-allocation steady-state calls.
///
/// Implements [`Send`] and intentionally does **not** implement [`Sync`]; use distinct
/// workspaces per concurrent thread.
pub struct Workspace {
    buf: AlignedBuf,
    rx_scratch: Box<[sys::bobcat_rx_t]>,
    _not_sync: PhantomData<*mut u8>,
}

impl fmt::Debug for Workspace {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("Workspace")
            .field("buf", &self.buf)
            .field("rx_scratch_cap", &self.rx_scratch.len())
            .finish()
    }
}

// SAFETY: `Workspace` exclusively owns its `AlignedBuf` and cleared `rx_scratch` heap allocations.
unsafe impl Send for Workspace {}

impl Workspace {
    /// Allocates a zero-initialized 64-byte-aligned workspace of `bytes` bytes
    /// plus reusable multi-word descriptor staging capacity (`BOBCAT_MAX_WORDS`).
    pub fn new(bytes: usize) -> Result<Self> {
        let align = workspace_alignment();
        let rx_scratch = vec![EMPTY_RAW_RX; BOBCAT_MAX_WORDS as usize].into_boxed_slice();
        Ok(Self {
            buf: AlignedBuf::new(bytes, align)?,
            rx_scratch,
            _not_sync: PhantomData,
        })
    }

    /// Ensures the workspace holds at least `min_bytes` bytes (zero allocations when already large enough).
    pub fn ensure_len(&mut self, min_bytes: usize) -> Result<()> {
        if self.buf.len() < min_bytes {
            let align = workspace_alignment();
            self.buf = AlignedBuf::new(min_bytes, align)?;
        }
        Ok(())
    }

    /// Usable workspace length in bytes.
    #[inline]
    pub fn len(&self) -> usize {
        self.buf.len()
    }

    /// Returns `true` if the workspace has zero usable bytes.
    #[inline]
    pub fn is_empty(&self) -> bool {
        self.buf.len() == 0
    }

    /// Alignment in bytes (`64`).
    #[inline]
    pub fn alignment(&self) -> usize {
        self.buf.alignment()
    }

    #[inline]
    fn as_rw(&mut self) -> sys::bobcat_rw_t {
        self.buf.as_rw()
    }

    #[inline]
    fn as_rw_and_rx_scratch(
        &mut self,
        words: usize,
    ) -> (sys::bobcat_rw_t, &mut [sys::bobcat_rx_t]) {
        (self.buf.as_rw(), &mut self.rx_scratch[..words])
    }
}

/// Immutable Bobcat dispatch context (`Send + Sync`).
#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Context(sys::bobcat_context_t);

impl Context {
    /// Initializes an immutable context with the requested ISA tier and zero flags.
    pub fn new(requested: Isa) -> Result<Self> {
        Self::with_flags(requested, 0)
    }

    /// Initializes an immutable context with explicit opt-in flags (e.g. [`BOBCAT_EXPERIMENTAL_ADSB`]).
    pub fn with_flags(requested: Isa, flags: u32) -> Result<Self> {
        let mut raw = sys::bobcat_context_t {
            struct_bytes: 0,
            abi_version: 0,
            requested_isa: 0,
            active_isa: 0,
            flags: 0,
            reserved: [0; 3],
        };
        check(unsafe {
            sys::bobcat_context_init(
                &mut raw,
                core::mem::size_of::<sys::bobcat_context_t>(),
                requested as sys::bobcat_isa_t,
                flags,
            )
        })?;
        Ok(Self(raw))
    }

    /// ISA tier requested during initialization.
    pub fn requested_isa(&self) -> Isa {
        Isa::from_raw(self.0.requested_isa).unwrap_or(Isa::Auto)
    }

    /// Active ISA tier selected by runtime dispatch.
    pub fn active_isa(&self) -> Isa {
        Isa::from_raw(self.0.active_isa).unwrap_or(Isa::Scalar)
    }

    /// Context flags.
    pub const fn flags(&self) -> u32 {
        self.0.flags
    }

    /// Borrows the raw `bobcat_context_t`.
    pub const fn as_raw(&self) -> &sys::bobcat_context_t {
        &self.0
    }
}

/// Borrowed soft log-likelihood ratio (`log2 P(0)/P(1)`) samples.
#[derive(Clone, Copy, Debug)]
pub enum LlrSlice<'a> {
    /// 8-bit signed Q3 LLRs (`width = 8`).
    I8(&'a [i8]),
    /// 16-bit signed Q8 LLRs (`width = 16`).
    I16(&'a [i16]),
}

impl<'a> LlrSlice<'a> {
    #[inline]
    fn to_raw(self) -> sys::bobcat_llr_t {
        match self {
            Self::I8(s) => sys::bobcat_llr_t {
                data: if s.is_empty() {
                    core::ptr::null()
                } else {
                    s.as_ptr().cast::<c_void>()
                },
                count: s.len(),
                width: 8,
                reserved: 0,
            },
            Self::I16(s) => sys::bobcat_llr_t {
                data: if s.is_empty() {
                    core::ptr::null()
                } else {
                    s.as_ptr().cast::<c_void>()
                },
                count: s.len(),
                width: 16,
                reserved: 0,
            },
        }
    }

    #[inline]
    fn empty_raw() -> sys::bobcat_llr_t {
        sys::bobcat_llr_t {
            data: core::ptr::null(),
            count: 0,
            width: 0,
            reserved: 0,
        }
    }
}

/// Verification policy mirroring `bobcat_verify_policy_t`.
#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct VerifyPolicy(sys::bobcat_verify_policy_t);

impl VerifyPolicy {
    /// Initializes a canonical default policy via `bobcat_verify_policy_init`.
    pub fn new() -> Result<Self> {
        let mut raw = sys::bobcat_verify_policy_t {
            struct_bytes: 0,
            abi_version: 0,
            model: 0,
            tail_mode: 0,
            llr_scale_q16: 0,
            sigma2_q20: 0,
            es_n0_q20: 0,
            fa_bits: 0,
            odds_bits: 0,
            looks: 0,
            required_checks: 0,
            calibration_id: 0,
            log_h0_h1_q16: 0,
            reserved: [0; 3],
        };
        check(unsafe {
            sys::bobcat_verify_policy_init(
                &mut raw,
                core::mem::size_of::<sys::bobcat_verify_policy_t>(),
            )
        })?;
        Ok(Self(raw))
    }

    pub const fn with_model(mut self, model: u32) -> Self {
        self.0.model = model;
        self
    }

    pub const fn with_tail_mode(mut self, tail_mode: u32) -> Self {
        self.0.tail_mode = tail_mode;
        self
    }

    pub const fn with_llr_scale_q16(mut self, llr_scale_q16: u32) -> Self {
        self.0.llr_scale_q16 = llr_scale_q16;
        self
    }

    pub const fn with_sigma2_q20(mut self, sigma2_q20: u32) -> Self {
        self.0.sigma2_q20 = sigma2_q20;
        self
    }

    pub const fn with_es_n0_q20(mut self, es_n0_q20: u32) -> Self {
        self.0.es_n0_q20 = es_n0_q20;
        self
    }

    pub const fn with_fa_bits(mut self, fa_bits: u32) -> Self {
        self.0.fa_bits = fa_bits;
        self
    }

    pub const fn with_odds_bits(mut self, odds_bits: u32) -> Self {
        self.0.odds_bits = odds_bits;
        self
    }

    pub const fn with_looks(mut self, looks: u32) -> Self {
        self.0.looks = looks;
        self
    }

    pub const fn with_required_checks(mut self, required_checks: u32) -> Self {
        self.0.required_checks = required_checks;
        self
    }

    pub const fn with_calibration_id(mut self, calibration_id: u32) -> Self {
        self.0.calibration_id = calibration_id;
        self
    }

    pub const fn with_log_h0_h1_q16(mut self, log_h0_h1_q16: i32) -> Self {
        self.0.log_h0_h1_q16 = log_h0_h1_q16;
        self
    }

    pub const fn as_raw(&self) -> &sys::bobcat_verify_policy_t {
        &self.0
    }
}

/// Borrowed soft-decision receiver observation (`bobcat_rx_t`).
#[derive(Clone, Copy, Debug)]
pub struct Rx<'a> {
    policy: &'a VerifyPolicy,
    data: LlrSlice<'a>,
    reference: Option<LlrSlice<'a>>,
}

impl<'a> Rx<'a> {
    /// Creates an observation without an independent reference channel.
    pub const fn new(policy: &'a VerifyPolicy, data: LlrSlice<'a>) -> Self {
        Self {
            policy,
            data,
            reference: None,
        }
    }

    /// Creates an observation with both data LLRs and known reference/sync LLRs.
    pub const fn with_reference(
        policy: &'a VerifyPolicy,
        data: LlrSlice<'a>,
        reference: LlrSlice<'a>,
    ) -> Self {
        Self {
            policy,
            data,
            reference: Some(reference),
        }
    }

    #[inline]
    fn to_raw(self) -> sys::bobcat_rx_t {
        sys::bobcat_rx_t {
            policy: self.policy.as_raw(),
            data: self.data.to_raw(),
            reference: match self.reference {
                Some(r) => r.to_raw(),
                None => LlrSlice::empty_raw(),
            },
        }
    }
}

/// Distinct candidate entry for standalone [`Context::verify`].
#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Candidate(sys::bobcat_candidate_t);

impl Candidate {
    pub const fn new(
        index: u32,
        log_mass_lo: i64,
        log_mass_hi: i64,
        checked: u32,
        failed: u32,
        residual_rank: u32,
    ) -> Self {
        Self(sys::bobcat_candidate_t {
            log_mass_lo,
            log_mass_hi,
            index,
            checked,
            failed,
            residual_rank,
        })
    }

    pub const fn as_raw(&self) -> &sys::bobcat_candidate_t {
        &self.0
    }
}

/// Standalone verifier evidence envelope (`bobcat_evidence_t`).
#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Evidence(sys::bobcat_evidence_t);

impl Evidence {
    pub const fn new(flags: u32, omitted_hi: i64, reference_lo: i64) -> Self {
        Self(sys::bobcat_evidence_t {
            struct_bytes: core::mem::size_of::<sys::bobcat_evidence_t>() as u32,
            abi_version: BOBCAT_ABI_VERSION,
            flags,
            reserved: 0,
            omitted_hi,
            reference_lo,
        })
    }

    pub const fn as_raw(&self) -> &sys::bobcat_evidence_t {
        &self.0
    }
}

/// Output of standalone [`Context::verify`] or embedded inside [`DecodeResult`].
///
/// A standalone `bobcat_verify` call returns `Ok` for a completed evaluation; always
/// inspect [`VerifyResult::is_accepted`] before committing a candidate.
#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct VerifyResult(sys::bobcat_verify_result_t);

impl Default for VerifyResult {
    fn default() -> Self {
        Self(sys::bobcat_verify_result_t {
            log_post_ratio: 0,
            accepted: 0,
            candidate_count: 0,
            pfa_bound_log2: 0,
            flags: 0,
            winner: 0,
            residual_rank: 0,
        })
    }
}

impl VerifyResult {
    #[inline]
    pub const fn is_accepted(&self) -> bool {
        self.0.accepted != 0
    }

    #[inline]
    pub const fn log_post_ratio(&self) -> i64 {
        self.0.log_post_ratio
    }

    #[inline]
    pub const fn candidate_count(&self) -> u32 {
        self.0.candidate_count
    }

    #[inline]
    pub const fn pfa_bound_log2(&self) -> i32 {
        self.0.pfa_bound_log2
    }

    #[inline]
    pub const fn flags(&self) -> u32 {
        self.0.flags
    }

    #[inline]
    pub const fn winner(&self) -> Option<u32> {
        if self.0.winner == BOBCAT_NO_INDEX {
            None
        } else {
            Some(self.0.winner)
        }
    }

    #[inline]
    pub const fn residual_rank(&self) -> u32 {
        self.0.residual_rank
    }

    #[inline]
    pub const fn as_raw(&self) -> &sys::bobcat_verify_result_t {
        &self.0
    }
}

/// Decoder outcome kind mirroring `BOBCAT_ORIGINAL_VALID..BOBCAT_ERASURE_RECOVERED`.
#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum DecodeKind {
    OriginalValid = sys::BOBCAT_ORIGINAL_VALID,
    AlgebraicCorrected = sys::BOBCAT_ALGEBRAIC_CORRECTED,
    SoftMlConfirmed = sys::BOBCAT_SOFT_ML_CONFIRMED,
    SoftListConfirmed = sys::BOBCAT_SOFT_LIST_CONFIRMED,
    ErasureRecovered = sys::BOBCAT_ERASURE_RECOVERED,
}

impl DecodeKind {
    pub fn from_raw(raw: u32) -> Option<Self> {
        match raw {
            sys::BOBCAT_ORIGINAL_VALID => Some(Self::OriginalValid),
            sys::BOBCAT_ALGEBRAIC_CORRECTED => Some(Self::AlgebraicCorrected),
            sys::BOBCAT_SOFT_ML_CONFIRMED => Some(Self::SoftMlConfirmed),
            sys::BOBCAT_SOFT_LIST_CONFIRMED => Some(Self::SoftListConfirmed),
            sys::BOBCAT_ERASURE_RECOVERED => Some(Self::ErasureRecovered),
            _ => None,
        }
    }
}

/// Decoder report mirroring `bobcat_result_t`.
///
/// Layout-identical (`#[repr(transparent)]`) so `&mut [DecodeResult]` passes zero-copy
/// to batch RS1B decoders without any heap allocation.
#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct DecodeResult(sys::bobcat_result_t);

impl Default for DecodeResult {
    fn default() -> Self {
        Self(sys::bobcat_result_t {
            verify: VerifyResult::default().0,
            best_metric: 0,
            second_metric: 0,
            kind: 0,
            corrected: 0,
            iterations: 0,
            trials: 0,
        })
    }
}

impl DecodeResult {
    #[inline]
    pub const fn verify(&self) -> VerifyResult {
        VerifyResult(self.0.verify)
    }

    #[inline]
    pub const fn is_accepted(&self) -> bool {
        self.0.verify.accepted != 0
    }

    #[inline]
    pub const fn best_metric(&self) -> i64 {
        self.0.best_metric
    }

    #[inline]
    pub const fn second_metric(&self) -> i64 {
        self.0.second_metric
    }

    #[inline]
    pub fn kind(&self) -> Option<DecodeKind> {
        DecodeKind::from_raw(self.0.kind)
    }

    #[inline]
    pub const fn corrected(&self) -> u32 {
        self.0.corrected
    }

    #[inline]
    pub const fn iterations(&self) -> u32 {
        self.0.iterations
    }

    #[inline]
    pub const fn trials(&self) -> u32 {
        self.0.trials
    }

    #[inline]
    pub const fn as_raw(&self) -> &sys::bobcat_result_t {
        &self.0
    }
}

// -----------------------------------------------------------------------------
// 08-11. Calibration & Common Acceptance
// -----------------------------------------------------------------------------

/// Queries required workspace bytes for standalone [`Context::verify`].
pub fn verify_workspace_bytes(candidate_count: usize) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_verify_workspace_bytes(candidate_count, &mut bytes) })?;
    Ok(bytes)
}

impl Context {
    /// Quantizes signed Q12 channel observations into signed 8-bit Q3 LLRs.
    pub fn quantize_i8(
        &self,
        policy: &VerifyPolicy,
        samples_q12: &[i16],
        llrs_q3: &mut [i8],
    ) -> Result<()> {
        let src = ro_i16_slice(samples_q12)?;
        let dst = rw_i8_slice(llrs_q3);
        check(unsafe { sys::bobcat_quantize(&self.0, policy.as_raw(), src, 8, dst) })
    }

    /// Quantizes signed Q12 channel observations into signed 16-bit Q8 LLRs.
    pub fn quantize_i16(
        &self,
        policy: &VerifyPolicy,
        samples_q12: &[i16],
        llrs_q8: &mut [i16],
    ) -> Result<()> {
        let src = ro_i16_slice(samples_q12)?;
        let dst = rw_i16_slice(llrs_q8)?;
        check(unsafe { sys::bobcat_quantize(&self.0, policy.as_raw(), src, 16, dst) })
    }

    /// Pure-integer saturating multi-frame LLR stacker (`int8 * uint16 -> int16 [-32767, +32767]`).
    pub fn llr_accumulate(
        &self,
        accum: &mut [i16],
        frame_llr: &[i8],
        glare_erasure_mask: Option<&[u8]>,
        confidence_weight: u16,
    ) -> Result<()> {
        let len = accum.len();
        if len == 0 || frame_llr.len() != len {
            return Err(Error {
                code: sys::BOBCAT_ERR_INVALID_ARG,
            });
        }
        let mask_ptr = match glare_erasure_mask {
            Some(m) => {
                if m.len() != len {
                    return Err(Error {
                        code: sys::BOBCAT_ERR_INVALID_ARG,
                    });
                }
                m.as_ptr()
            }
            None => core::ptr::null(),
        };
        check(unsafe {
            sys::bobcat_llr_accumulate(
                &self.0,
                accum.as_mut_ptr(),
                frame_llr.as_ptr(),
                mask_ptr,
                len,
                confidence_weight,
            )
        })
    }

    /// Pure-integer Q15 dynamic-range scaling from `int16` accumulator into symmetric `int8 [-127, +127]`.
    pub fn llr_finalize_i8(&self, accum: &[i16], out_llr: &mut [i8]) -> Result<()> {
        let len = accum.len();
        if len == 0 || out_llr.len() != len {
            return Err(Error {
                code: sys::BOBCAT_ERR_INVALID_ARG,
            });
        }
        check(unsafe {
            sys::bobcat_llr_finalize_i8(&self.0, accum.as_ptr(), out_llr.as_mut_ptr(), len)
        })
    }

    /// Evaluates the standalone Bayesian posterior + Forney + Neyman-Pearson verifier
    /// into caller-owned `out` (leaves `out` untouched on error).
    pub fn verify_into(
        &self,
        policy: &VerifyPolicy,
        evidence: &Evidence,
        candidates: &[Candidate],
        ws: &mut Workspace,
        out: &mut VerifyResult,
    ) -> Result<()> {
        let list_ptr = if candidates.is_empty() {
            core::ptr::null()
        } else {
            candidates.as_ptr().cast::<sys::bobcat_candidate_t>()
        };
        check(unsafe {
            sys::bobcat_verify(
                &self.0,
                policy.as_raw(),
                evidence.as_raw(),
                list_ptr,
                candidates.len(),
                ws.as_rw(),
                &mut out.0,
            )
        })
    }

    /// Convenience wrapper returning [`VerifyResult`] by value. Always inspect
    /// [`VerifyResult::is_accepted`] before committing a winning candidate.
    pub fn verify(
        &self,
        policy: &VerifyPolicy,
        evidence: &Evidence,
        candidates: &[Candidate],
        ws: &mut Workspace,
    ) -> Result<VerifyResult> {
        let mut out = VerifyResult::default();
        self.verify_into(policy, evidence, candidates, ws, &mut out)?;
        Ok(out)
    }
}

// -----------------------------------------------------------------------------
// 12-17. Cyclic Byte RS (RS1B) & QR Optical Headers
// -----------------------------------------------------------------------------

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum Rs1bBasis {
    Poly = sys::BOBCAT_BASIS_POLY,
    CcsdsDual = sys::BOBCAT_BASIS_CCSDS_DUAL,
}

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum Rs1bSoftMode {
    HardOnly = 0,
    GmdChase = sys::BOBCAT_RS_GMD_CHASE,
    BitErasures = sys::BOBCAT_RS_BIT_ERASURES,
}

#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Rs1bParams(sys::bobcat_rs1b_params_t);

impl Rs1bParams {
    pub const fn new(
        n: u32,
        k: u32,
        polynomial: u32,
        fcr: u32,
        prim: u32,
        basis: Rs1bBasis,
    ) -> Self {
        Self(sys::bobcat_rs1b_params_t {
            struct_bytes: core::mem::size_of::<sys::bobcat_rs1b_params_t>() as u32,
            abi_version: BOBCAT_ABI_VERSION,
            n,
            k,
            polynomial,
            fcr,
            prim,
            basis: basis as u32,
            soft_mode: 0,
            reserved: [0; 3],
        })
    }

    /// ISO/IEC 18004 QR Reed-Solomon preset (`0x11D`, `fcr=0`, `prim=1`, polynomial basis).
    pub const fn qr(n: u32, k: u32) -> Self {
        Self::new(n, k, 0x11D, 0, 1, Rs1bBasis::Poly)
    }

    /// CCSDS `RS(255,223)` dual-basis preset (`0x187`, `fcr=112`, `prim=11`).
    pub const fn ccsds_dual() -> Self {
        Self::new(255, 223, 0x187, 112, 11, Rs1bBasis::CcsdsDual)
    }

    pub const fn with_soft_mode(mut self, mode: Rs1bSoftMode) -> Self {
        self.0.soft_mode = mode as u32;
        self
    }

    pub const fn as_raw(&self) -> &sys::bobcat_rs1b_params_t {
        &self.0
    }
}

pub fn rs1b_workspace_bytes(params: &Rs1bParams, words: usize) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_rs1b_workspace_bytes(params.as_raw(), words, &mut bytes) })?;
    Ok(bytes)
}

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum QrHeaderProfile {
    Format = sys::BOBCAT_QR_FORMAT,
    Version = sys::BOBCAT_QR_VERSION,
}

#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct QrHeaderParams(sys::bobcat_qr_header_params_t);

impl QrHeaderParams {
    pub const fn new(profile: QrHeaderProfile, copies: u32) -> Self {
        Self(sys::bobcat_qr_header_params_t {
            struct_bytes: core::mem::size_of::<sys::bobcat_qr_header_params_t>() as u32,
            abi_version: BOBCAT_ABI_VERSION,
            profile: profile as u32,
            copies,
        })
    }

    pub const fn as_raw(&self) -> &sys::bobcat_qr_header_params_t {
        &self.0
    }
}

pub fn qr_header_workspace_bytes(params: &QrHeaderParams) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_qr_header_workspace_bytes(params.as_raw(), &mut bytes) })?;
    Ok(bytes)
}

impl Context {
    pub fn rs1b_encode(
        &self,
        params: &Rs1bParams,
        words: usize,
        messages: &[u8],
        ws: &mut Workspace,
        codewords: &mut [u8],
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_rs1b_encode(
                &self.0,
                params.as_raw(),
                words,
                ro_slice(messages),
                ws.as_rw(),
                rw_slice(codewords),
            )
        })
    }

    #[allow(clippy::too_many_arguments)]
    pub fn rs1b_decode(
        &self,
        params: &Rs1bParams,
        words: usize,
        received: &[u8],
        erased: Option<&[u8]>,
        ws: &mut Workspace,
        corrected_words: &mut [u8],
        reports: &mut [DecodeResult],
    ) -> Result<()> {
        let rep_ptr = if reports.is_empty() {
            core::ptr::null_mut()
        } else {
            reports.as_mut_ptr().cast::<sys::bobcat_result_t>()
        };
        check(unsafe {
            sys::bobcat_rs1b_decode(
                &self.0,
                params.as_raw(),
                words,
                ro_slice(received),
                ro_opt_slice(erased),
                ws.as_rw(),
                rw_slice(corrected_words),
                rep_ptr,
                reports.len(),
            )
        })
    }

    /// Soft-decision RS1B batch decoder (`1..=BOBCAT_MAX_WORDS` words).
    ///
    /// Stages `rx` into `ws`'s preallocated descriptor array with strictly zero heap allocations.
    pub fn rs1b_decode_soft(
        &self,
        params: &Rs1bParams,
        rx: &[Rx<'_>],
        erased: Option<&[u8]>,
        ws: &mut Workspace,
        corrected_words: &mut [u8],
        reports: &mut [DecodeResult],
    ) -> Result<()> {
        let words = rx.len();
        if words == 0 || words > (BOBCAT_MAX_WORDS as usize) {
            return Err(Error {
                code: sys::BOBCAT_ERR_INVALID_ARG,
            });
        }
        if reports.is_empty() {
            return Err(Error {
                code: sys::BOBCAT_ERR_INVALID_ARG,
            });
        }
        if reports.len() < words {
            return Err(Error {
                code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
            });
        }
        if reports.len() != words {
            return Err(Error {
                code: sys::BOBCAT_ERR_INVALID_ARG,
            });
        }
        let (rw_ws, rx_scratch) = ws.as_rw_and_rx_scratch(words);
        for (dst, src) in rx_scratch.iter_mut().zip(rx.iter()) {
            *dst = src.to_raw();
        }
        let rx_ptr = rx_scratch.as_ptr();
        let rep_ptr = reports.as_mut_ptr().cast::<sys::bobcat_result_t>();
        let st = unsafe {
            sys::bobcat_rs1b_decode_soft(
                &self.0,
                params.as_raw(),
                rx_ptr,
                words,
                ro_opt_slice(erased),
                rw_ws,
                rw_slice(corrected_words),
                rep_ptr,
                reports.len(),
            )
        };
        rx_scratch.fill(EMPTY_RAW_RX);
        check(st)
    }

    pub fn qr_header_encode(
        &self,
        params: &QrHeaderParams,
        value: u8,
        ws: &mut Workspace,
        codeword: &mut [u8],
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_qr_header_encode(
                &self.0,
                params.as_raw(),
                value,
                ws.as_rw(),
                rw_slice(codeword),
            )
        })
    }

    pub fn qr_header_decode_soft(
        &self,
        params: &QrHeaderParams,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        value: &mut u8,
        report: &mut DecodeResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        check(unsafe {
            sys::bobcat_qr_header_decode_soft(
                &self.0,
                params.as_raw(),
                &raw_rx,
                ws.as_rw(),
                value,
                &mut report.0,
            )
        })
    }
}

// -----------------------------------------------------------------------------
// 18-21. Short Block Codes (Turyn Golay / BCH / QR16)
// -----------------------------------------------------------------------------

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum ShortProfile {
    M17 = sys::BOBCAT_SHORT_M17,
    Pocsag31 = sys::BOBCAT_SHORT_POCSAG31,
    Pocsag32 = sys::BOBCAT_SHORT_POCSAG32,
    Bt15 = sys::BOBCAT_SHORT_BT15,
    BtHec = sys::BOBCAT_SHORT_BT_HEC,
    Tc63 = sys::BOBCAT_SHORT_TC63,
    P25Nid = sys::BOBCAT_SHORT_P25_NID,
    DmrQr16 = sys::BOBCAT_SHORT_DMR_QR16,
    QrFormat = sys::BOBCAT_SHORT_QR_FORMAT,
    QrVersion = sys::BOBCAT_SHORT_QR_VERSION,
}

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum ShortAlgorithm {
    Ml = sys::BOBCAT_SHORT_ML,
    Chase = sys::BOBCAT_SHORT_CHASE,
}

#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct GolayShortParams(sys::bobcat_golay_short_params_t);

impl GolayShortParams {
    pub const fn new(profile: ShortProfile, algorithm: ShortAlgorithm) -> Self {
        Self(sys::bobcat_golay_short_params_t {
            struct_bytes: core::mem::size_of::<sys::bobcat_golay_short_params_t>() as u32,
            abi_version: BOBCAT_ABI_VERSION,
            profile: profile as u32,
            algorithm: algorithm as u32,
            uap: 0,
            flags: 0,
            coset_mask_lo: 0,
            coset_mask_hi: 0,
        })
    }

    pub const fn with_uap(mut self, uap: u32) -> Self {
        self.0.uap = uap;
        self
    }

    pub const fn with_flags(mut self, flags: u32) -> Self {
        self.0.flags = flags;
        self
    }

    pub const fn with_coset_mask(mut self, coset_mask: u64) -> Self {
        self.0.coset_mask_lo = coset_mask as u32;
        self.0.coset_mask_hi = (coset_mask >> 32) as u32;
        self
    }

    pub const fn coset_mask(&self) -> u64 {
        (self.0.coset_mask_lo as u64) | ((self.0.coset_mask_hi as u64) << 32)
    }

    pub const fn as_raw(&self) -> &sys::bobcat_golay_short_params_t {
        &self.0
    }
}

/// Per-hypothesis diagnostic entry mirroring `bobcat_short_look_t` (`24 B`).
#[repr(transparent)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ShortLook(sys::bobcat_short_look_t);

impl ShortLook {
    #[inline]
    pub const fn best_metric(&self) -> i64 {
        self.0.best_metric
    }

    #[inline]
    pub const fn second_metric(&self) -> i64 {
        self.0.second_metric
    }

    #[inline]
    pub const fn llr_margin(&self) -> i64 {
        if self.0.second_metric == i64::MAX {
            i64::MAX
        } else {
            self.0.second_metric.saturating_sub(self.0.best_metric)
        }
    }

    #[inline]
    pub const fn corrected(&self) -> u32 {
        self.0.corrected
    }

    #[inline]
    pub const fn polarity_flipped(&self) -> u8 {
        self.0.polarity_flipped
    }

    #[inline]
    pub const fn as_raw(&self) -> &sys::bobcat_short_look_t {
        &self.0
    }
}

/// Multi-hypothesis short-code batch report mirroring `bobcat_short_batch_result_t` (`80 B`).
#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct ShortBatchResult(sys::bobcat_short_batch_result_t);

impl Default for ShortBatchResult {
    fn default() -> Self {
        Self(sys::bobcat_short_batch_result_t {
            verify: VerifyResult::default().0,
            best_metric: 0,
            second_metric: 0,
            llr_margin: 0,
            hypothesis_index: BOBCAT_NO_INDEX,
            kind: 0,
            corrected: 0,
            effective_looks: 0,
            polarity_flipped: 0,
            reserved: [0; 7],
        })
    }
}

impl ShortBatchResult {
    #[inline]
    pub const fn verify(&self) -> VerifyResult {
        VerifyResult(self.0.verify)
    }

    #[inline]
    pub const fn is_accepted(&self) -> bool {
        self.0.verify.accepted != 0
    }

    #[inline]
    pub const fn log_post_ratio(&self) -> i64 {
        self.0.verify.log_post_ratio
    }

    #[inline]
    pub const fn posterior_q(&self) -> i64 {
        self.0.verify.log_post_ratio
    }

    #[inline]
    pub const fn pfa_bound_log2(&self) -> i32 {
        self.0.verify.pfa_bound_log2
    }

    #[inline]
    pub const fn flags(&self) -> u32 {
        self.0.verify.flags
    }

    #[inline]
    pub const fn best_metric(&self) -> i64 {
        self.0.best_metric
    }

    #[inline]
    pub const fn second_metric(&self) -> i64 {
        self.0.second_metric
    }

    #[inline]
    pub const fn llr_margin(&self) -> i64 {
        self.0.llr_margin
    }

    #[inline]
    pub const fn hypothesis_index(&self) -> u32 {
        self.0.hypothesis_index
    }

    #[inline]
    pub fn kind(&self) -> Option<DecodeKind> {
        DecodeKind::from_raw(self.0.kind)
    }

    #[inline]
    pub const fn corrected(&self) -> u32 {
        self.0.corrected
    }

    #[inline]
    pub const fn effective_looks(&self) -> u32 {
        self.0.effective_looks
    }

    #[inline]
    pub const fn polarity_flipped(&self) -> u8 {
        self.0.polarity_flipped
    }

    #[inline]
    pub const fn as_raw(&self) -> &sys::bobcat_short_batch_result_t {
        &self.0
    }
}

pub fn golay_short_workspace_bytes(params: &GolayShortParams) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_golay_short_workspace_bytes(params.as_raw(), &mut bytes) })?;
    Ok(bytes)
}

impl Context {
    pub fn golay_short_encode(
        &self,
        params: &GolayShortParams,
        data: &[u8],
        ws: &mut Workspace,
        codeword: &mut [u8],
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_golay_short_encode(
                &self.0,
                params.as_raw(),
                ro_slice(data),
                ws.as_rw(),
                rw_slice(codeword),
            )
        })
    }

    pub fn golay_short_decode(
        &self,
        params: &GolayShortParams,
        received: &[u8],
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut DecodeResult,
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_golay_short_decode(
                &self.0,
                params.as_raw(),
                ro_slice(received),
                ws.as_rw(),
                rw_slice(data),
                &mut report.0,
            )
        })
    }

    pub fn golay_short_decode_soft(
        &self,
        params: &GolayShortParams,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut DecodeResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        check(unsafe {
            sys::bobcat_golay_short_decode_soft(
                &self.0,
                params.as_raw(),
                &raw_rx,
                ws.as_rw(),
                rw_slice(data),
                &mut report.0,
            )
        })
    }

    #[allow(clippy::too_many_arguments)]
    pub fn short_decode_batch(
        &self,
        params: &GolayShortParams,
        rx: &Rx<'_>,
        looks: usize,
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut ShortBatchResult,
        look_reports: Option<&mut [ShortLook]>,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        let (lk_ptr, lk_cnt) = match look_reports {
            Some(s) => {
                if s.is_empty() {
                    return Err(Error {
                        code: sys::BOBCAT_ERR_INVALID_ARG,
                    });
                }
                (s.as_mut_ptr().cast::<sys::bobcat_short_look_t>(), s.len())
            }
            None => (core::ptr::null_mut(), 0usize),
        };
        check(unsafe {
            sys::bobcat_short_decode_batch(
                &self.0,
                params.as_raw(),
                &raw_rx,
                looks,
                ws.as_rw(),
                rw_slice(data),
                &mut report.0,
                lk_ptr,
                lk_cnt,
            )
        })
    }
}

// -----------------------------------------------------------------------------
// 22-27. Convolutional (Viterbi/WAVA), CCSDS Concatenated & Line Codes (MLSE)
// -----------------------------------------------------------------------------

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum Termination {
    ZeroTail = sys::BOBCAT_ZERO_TAIL,
    Truncated = sys::BOBCAT_TRUNCATED,
    TailBiting = sys::BOBCAT_TAIL_BITING,
}

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum TrellisProfile {
    Raw = sys::BOBCAT_TRELLIS_RAW,
    M17Lsf = sys::BOBCAT_TRELLIS_M17_LSF,
    CcsdsRs = sys::BOBCAT_TRELLIS_CCSDS_RS,
}

#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct ViterbiWavaParams(sys::bobcat_viterbi_wava_params_t);

impl ViterbiWavaParams {
    pub const fn new(
        constraint: u32,
        data_bits: u32,
        g0: u32,
        g1: u32,
        termination: Termination,
    ) -> Self {
        Self(sys::bobcat_viterbi_wava_params_t {
            struct_bytes: core::mem::size_of::<sys::bobcat_viterbi_wava_params_t>() as u32,
            abi_version: BOBCAT_ABI_VERSION,
            constraint,
            data_bits,
            g0,
            g1,
            invert: 0,
            termination: termination as u32,
            puncture: 1,
            period: 1,
            list: 1,
            profile: TrellisProfile::Raw as u32,
            interleave: 0,
            start_state: 0,
            reserved: 0,
        })
    }

    /// HF control `K=9`, 64-bit tail-biting WAVA preset (`g0=0x1AF`, `g1=0x11D`).
    pub const fn k9_wava_64() -> Self {
        Self::new(9, 64, 0x1AF, 0x11D, Termination::TailBiting)
    }

    pub const fn with_invert(mut self, invert: u32) -> Self {
        self.0.invert = invert;
        self
    }

    pub const fn with_puncture(mut self, puncture: u64, period: u32) -> Self {
        self.0.puncture = puncture;
        self.0.period = period;
        self
    }

    pub const fn with_list(mut self, list: u32) -> Self {
        self.0.list = list;
        self
    }

    pub const fn with_profile(mut self, profile: TrellisProfile) -> Self {
        self.0.profile = profile as u32;
        self
    }

    pub const fn with_interleave(mut self, interleave: u32) -> Self {
        self.0.interleave = interleave;
        self
    }

    pub const fn with_start_state(mut self, start_state: u32) -> Self {
        self.0.start_state = start_state;
        self
    }

    pub const fn as_raw(&self) -> &sys::bobcat_viterbi_wava_params_t {
        &self.0
    }
}

pub fn viterbi_wava_workspace_bytes(params: &ViterbiWavaParams) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_viterbi_wava_workspace_bytes(params.as_raw(), &mut bytes) })?;
    Ok(bytes)
}

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum LineCode {
    Fm0 = sys::BOBCAT_FM0,
    Miller = sys::BOBCAT_MILLER,
}

#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct MlseParams(sys::bobcat_mlse_params_t);

impl MlseParams {
    pub const fn new(
        line_code: LineCode,
        data_bits: u32,
        m: u32,
        list: u32,
        last_level: u32,
        last_bit: u32,
    ) -> Self {
        Self(sys::bobcat_mlse_params_t {
            struct_bytes: core::mem::size_of::<sys::bobcat_mlse_params_t>() as u32,
            abi_version: BOBCAT_ABI_VERSION,
            line_code: line_code as u32,
            data_bits,
            m,
            list,
            last_level,
            last_bit,
        })
    }

    pub const fn as_raw(&self) -> &sys::bobcat_mlse_params_t {
        &self.0
    }
}

pub fn mlse_workspace_bytes(params: &MlseParams) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_mlse_workspace_bytes(params.as_raw(), &mut bytes) })?;
    Ok(bytes)
}

impl Context {
    pub fn viterbi_wava_encode(
        &self,
        params: &ViterbiWavaParams,
        data: &[u8],
        ws: &mut Workspace,
        coded: &mut [u8],
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_viterbi_wava_encode(
                &self.0,
                params.as_raw(),
                ro_slice(data),
                ws.as_rw(),
                rw_slice(coded),
            )
        })
    }

    pub fn viterbi_wava_decode(
        &self,
        params: &ViterbiWavaParams,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut DecodeResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        check(unsafe {
            sys::bobcat_viterbi_wava_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                ws.as_rw(),
                rw_slice(data),
                &mut report.0,
            )
        })
    }

    pub fn viterbi_wava_decode_ccsds(
        &self,
        params: &ViterbiWavaParams,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut DecodeResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        check(unsafe {
            sys::bobcat_viterbi_wava_decode_ccsds(
                &self.0,
                params.as_raw(),
                &raw_rx,
                ws.as_rw(),
                rw_slice(data),
                &mut report.0,
            )
        })
    }

    pub fn mlse_decode(
        &self,
        params: &MlseParams,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut DecodeResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        check(unsafe {
            sys::bobcat_mlse_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                ws.as_rw(),
                rw_slice(data),
                &mut report.0,
            )
        })
    }
}

// -----------------------------------------------------------------------------
// 28-30. Binary Ordered-Statistics Decoding (OSD)
// -----------------------------------------------------------------------------

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum OsdProfile {
    Custom = sys::BOBCAT_OSD_CUSTOM,
    Qr1H = sys::BOBCAT_OSD_QR1H,
    Qr2H = sys::BOBCAT_OSD_QR2H,
    Ebch128 = sys::BOBCAT_OSD_EBCH128,
    Il2p15 = sys::BOBCAT_OSD_IL2P15,
}

#[derive(Clone, Copy, Debug)]
pub struct OsdParams<'a> {
    raw: sys::bobcat_osd_params_t,
    _gen: PhantomData<&'a [u8]>,
}

impl OsdParams<'static> {
    /// Creates an OSD parameter descriptor for a built-in preset profile.
    pub const fn preset(profile: OsdProfile, order: u32, n: u32, k: u32) -> Self {
        Self {
            raw: sys::bobcat_osd_params_t {
                struct_bytes: core::mem::size_of::<sys::bobcat_osd_params_t>() as u32,
                abi_version: BOBCAT_ABI_VERSION,
                profile: profile as u32,
                order,
                n,
                k,
                reserved: [0; 2],
                generator: sys::bobcat_ro_t {
                    data: core::ptr::null(),
                    bytes: 0,
                },
            },
            _gen: PhantomData,
        }
    }

    /// Extended BCH `(128, 64)` preset.
    pub const fn ebch128(order: u32) -> Self {
        Self::preset(OsdProfile::Ebch128, order, 128, 64)
    }

    /// QR Version 1-H binary image `(208, 72)` preset.
    pub const fn qr1h(order: u32) -> Self {
        Self::preset(OsdProfile::Qr1H, order, 208, 72)
    }

    /// QR Version 2-H binary image `(352, 128)` preset.
    pub const fn qr2h(order: u32) -> Self {
        Self::preset(OsdProfile::Qr2H, order, 352, 128)
    }

    /// IL2P `(120, 104)` header preset.
    pub const fn il2p15(order: u32) -> Self {
        Self::preset(OsdProfile::Il2p15, order, 120, 104)
    }
}

impl<'a> OsdParams<'a> {
    /// Creates an OSD parameter descriptor with a caller-borrowed custom binary generator matrix.
    pub fn custom(order: u32, n: u32, k: u32, generator: &'a [u8]) -> Self {
        Self {
            raw: sys::bobcat_osd_params_t {
                struct_bytes: core::mem::size_of::<sys::bobcat_osd_params_t>() as u32,
                abi_version: BOBCAT_ABI_VERSION,
                profile: OsdProfile::Custom as u32,
                order,
                n,
                k,
                reserved: [0; 2],
                generator: ro_slice(generator),
            },
            _gen: PhantomData,
        }
    }

    pub const fn as_raw(&self) -> &sys::bobcat_osd_params_t {
        &self.raw
    }
}

pub fn osd_workspace_bytes(params: &OsdParams<'_>) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_osd_workspace_bytes(params.as_raw(), &mut bytes) })?;
    Ok(bytes)
}

impl Context {
    pub fn osd_encode(
        &self,
        params: &OsdParams<'_>,
        data: &[u8],
        ws: &mut Workspace,
        codeword: &mut [u8],
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_osd_encode(
                &self.0,
                params.as_raw(),
                ro_slice(data),
                ws.as_rw(),
                rw_slice(codeword),
            )
        })
    }

    pub fn osd_decode(
        &self,
        params: &OsdParams<'_>,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut DecodeResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        check(unsafe {
            sys::bobcat_osd_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                ws.as_rw(),
                rw_slice(data),
                &mut report.0,
            )
        })
    }
}

// -----------------------------------------------------------------------------
// 31-33. HF Parity Graphs (LDPC)
// -----------------------------------------------------------------------------

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum LdpcGraph {
    Ft8 = sys::BOBCAT_LDPC_FT8,
    Msk80 = sys::BOBCAT_LDPC_MSK80,
    Msk90 = sys::BOBCAT_LDPC_MSK90,
    Fst101 = sys::BOBCAT_LDPC_FST101,
    Fst74 = sys::BOBCAT_LDPC_FST74,
    Tc128 = sys::BOBCAT_LDPC_TC128,
    Tc256 = sys::BOBCAT_LDPC_TC256,
    Tc512 = sys::BOBCAT_LDPC_TC512,
    Hra56 = sys::BOBCAT_LDPC_HRA56,
    Hra112 = sys::BOBCAT_LDPC_HRA112,
    C2_128_256 = sys::BOBCAT_LDPC_C2_128_256,
    C2_256_512 = sys::BOBCAT_LDPC_C2_256_512,
    Hrab396 = sys::BOBCAT_LDPC_HRAB396,
    H2064_516 = sys::BOBCAT_LDPC_H2064_516,
    C2_1024_2048 = sys::BOBCAT_LDPC_C2_1024_2048,
    C2_4096_8192 = sys::BOBCAT_LDPC_C2_4096_8192,
    Datac0 = sys::BOBCAT_LDPC_DATAC0,
    Datac1 = sys::BOBCAT_LDPC_DATAC1,
    Datac3 = sys::BOBCAT_LDPC_DATAC3,
    Datac4 = sys::BOBCAT_LDPC_DATAC4,
    Datac13 = sys::BOBCAT_LDPC_DATAC13,
    C2_2020 = sys::BOBCAT_LDPC_C2_2020,
}

#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct LdpcHfParams(sys::bobcat_ldpc_hf_params_t);

impl LdpcHfParams {
    pub const fn new(graph: LdpcGraph, iterations: u32, order: u32, fold_crc: u32) -> Self {
        Self(sys::bobcat_ldpc_hf_params_t {
            struct_bytes: core::mem::size_of::<sys::bobcat_ldpc_hf_params_t>() as u32,
            abi_version: BOBCAT_ABI_VERSION,
            graph: graph as u32,
            iterations,
            order,
            fold_crc,
            reserved: [0; 2],
        })
    }

    pub const fn as_raw(&self) -> &sys::bobcat_ldpc_hf_params_t {
        &self.0
    }
}

pub fn ldpc_hf_workspace_bytes(params: &LdpcHfParams) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_ldpc_hf_workspace_bytes(params.as_raw(), &mut bytes) })?;
    Ok(bytes)
}

impl Context {
    pub fn ldpc_hf_encode(
        &self,
        params: &LdpcHfParams,
        data: &[u8],
        ws: &mut Workspace,
        codeword: &mut [u8],
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_ldpc_hf_encode(
                &self.0,
                params.as_raw(),
                ro_slice(data),
                ws.as_rw(),
                rw_slice(codeword),
            )
        })
    }

    pub fn ldpc_hf_decode(
        &self,
        params: &LdpcHfParams,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut DecodeResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        check(unsafe {
            sys::bobcat_ldpc_hf_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                ws.as_rw(),
                rw_slice(data),
                &mut report.0,
            )
        })
    }
}

// -----------------------------------------------------------------------------
// 38-47. Open HF Control & Incremental Redundancy (VARA-HF)
// -----------------------------------------------------------------------------

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum VaraControl {
    Wava = sys::BOBCAT_CONTROL_WAVA,
    Ebch = sys::BOBCAT_CONTROL_EBCH,
}

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum VaraRate {
    R7_8 = sys::BOBCAT_RATE_7_8,
    R3_4 = sys::BOBCAT_RATE_3_4,
    R1_2 = sys::BOBCAT_RATE_1_2,
    R1_3 = sys::BOBCAT_RATE_1_3,
    R1_4 = sys::BOBCAT_RATE_1_4,
}

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum VaraFrameKind {
    Data = sys::BOBCAT_HF_DATA,
    Nak = sys::BOBCAT_HF_NAK,
    Ack = sys::BOBCAT_HF_ACK,
}

#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct VaraHfParams(sys::bobcat_vara_hf_params_t);

impl VaraHfParams {
    pub const fn new(
        k: u32,
        rate: VaraRate,
        control: VaraControl,
        session: u32,
        sequence: u32,
    ) -> Self {
        Self(sys::bobcat_vara_hf_params_t {
            struct_bytes: core::mem::size_of::<sys::bobcat_vara_hf_params_t>() as u32,
            abi_version: BOBCAT_ABI_VERSION,
            k,
            rate: rate as u32,
            control: control as u32,
            session,
            sequence,
            reserved: 0,
        })
    }

    pub const fn as_raw(&self) -> &sys::bobcat_vara_hf_params_t {
        &self.0
    }
}

#[repr(transparent)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Round(sys::bobcat_round_t);

impl Round {
    pub const fn new(
        kind: VaraFrameKind,
        rv: u32,
        repeat: u32,
        session: u32,
        sequence: u32,
        k: u32,
        rate: VaraRate,
    ) -> Self {
        Self(sys::bobcat_round_t {
            kind: kind as u32,
            rv,
            repeat,
            reserved: 0,
            session,
            sequence,
            k,
            rate: rate as u32,
        })
    }

    pub const fn as_raw(&self) -> &sys::bobcat_round_t {
        &self.0
    }
}

#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct QrnParams(sys::bobcat_qrn_params_t);

impl QrnParams {
    pub const fn new(
        symbols: u32,
        tones: u32,
        pilots: u32,
        floor_q24: u32,
        nominal_q24: u32,
    ) -> Self {
        Self(sys::bobcat_qrn_params_t {
            struct_bytes: core::mem::size_of::<sys::bobcat_qrn_params_t>() as u32,
            abi_version: BOBCAT_ABI_VERSION,
            symbols,
            tones,
            pilots,
            floor_q24,
            nominal_q24,
            reserved: 0,
        })
    }

    pub const fn as_raw(&self) -> &sys::bobcat_qrn_params_t {
        &self.0
    }
}

pub fn vara_hf_workspace_bytes(params: &VaraHfParams) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_vara_hf_workspace_bytes(params.as_raw(), &mut bytes) })?;
    Ok(bytes)
}

pub fn vara_hf_state_bytes(params: &VaraHfParams) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_vara_hf_state_bytes(params.as_raw(), &mut bytes) })?;
    Ok(bytes)
}

/// Owned 64-byte-aligned non-moving HF combining state (`Send`, intentionally `!Sync`).
pub struct VaraState {
    _storage: AlignedBuf,
    ptr: NonNull<sys::bobcat_vara_state_t>,
    _not_sync: PhantomData<*mut u8>,
}

impl fmt::Debug for VaraState {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("VaraState")
            .field("bytes", &self._storage.len())
            .finish()
    }
}

// SAFETY: `VaraState` exclusively owns its heap-pinned aligned storage and state view.
unsafe impl Send for VaraState {}

impl VaraState {
    /// Allocates pinned 64-byte-aligned storage and initializes an HF combining state.
    pub fn new(ctx: &Context, params: &VaraHfParams) -> Result<Self> {
        let need = vara_hf_state_bytes(params)?;
        let mut storage = AlignedBuf::new(need, workspace_alignment())?;
        let mut out: *mut sys::bobcat_vara_state_t = core::ptr::null_mut();
        check(unsafe {
            sys::bobcat_vara_hf_init(&ctx.0, params.as_raw(), storage.as_rw(), &mut out)
        })?;
        let ptr = NonNull::new(out).ok_or(Error {
            code: sys::BOBCAT_ERR_BAD_STATE,
        })?;
        Ok(Self {
            _storage: storage,
            ptr,
            _not_sync: PhantomData,
        })
    }
}

impl Context {
    pub fn vara_hf_qrn(
        &self,
        params: &QrnParams,
        residuals_q12: &[i16],
        matched_q12: &[i16],
        variance_q24: &mut [u32],
        llrs_q8: &mut [i16],
    ) -> Result<()> {
        let r = ro_i16_slice(residuals_q12)?;
        let m = ro_i16_slice(matched_q12)?;
        let v = rw_u32_slice(variance_q24)?;
        let l = rw_i16_slice(llrs_q8)?;
        check(unsafe { sys::bobcat_vara_hf_qrn(&self.0, params.as_raw(), r, m, v, l) })
    }

    pub fn vara_hf_control_encode(
        &self,
        params: &VaraHfParams,
        round: &Round,
        ws: &mut Workspace,
        coded: &mut [u8],
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_vara_hf_control_encode(
                &self.0,
                params.as_raw(),
                round.as_raw(),
                ws.as_rw(),
                rw_slice(coded),
            )
        })
    }

    pub fn vara_hf_control_decode(
        &self,
        params: &VaraHfParams,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        round: &mut Round,
        report: &mut DecodeResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        check(unsafe {
            sys::bobcat_vara_hf_control_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                ws.as_rw(),
                &mut round.0,
                &mut report.0,
            )
        })
    }

    pub fn vara_hf_encode(
        &self,
        params: &VaraHfParams,
        round: &Round,
        data: &[u8],
        ws: &mut Workspace,
        transmitted: &mut [u8],
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_vara_hf_encode(
                &self.0,
                params.as_raw(),
                round.as_raw(),
                ro_slice(data),
                ws.as_rw(),
                rw_slice(transmitted),
            )
        })
    }

    pub fn vara_hf_combine(
        &self,
        state: &mut VaraState,
        round: &Round,
        rx: &Rx<'_>,
        ws: &mut Workspace,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        check(unsafe {
            sys::bobcat_vara_hf_combine(
                &self.0,
                state.ptr.as_ptr(),
                round.as_raw(),
                &raw_rx,
                ws.as_rw(),
            )
        })
    }

    pub fn vara_hf_decode(
        &self,
        state: &VaraState,
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut DecodeResult,
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_vara_hf_decode(
                &self.0,
                state.ptr.as_ptr(),
                ws.as_rw(),
                rw_slice(data),
                &mut report.0,
            )
        })
    }

    pub fn vara_hf_ack(
        &self,
        state: &VaraState,
        trusted_payload: &[u8],
        ws: &mut Workspace,
        coded: &mut [u8],
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_vara_hf_ack(
                &self.0,
                state.ptr.as_ptr(),
                ro_slice(trusted_payload),
                ws.as_rw(),
                rw_slice(coded),
            )
        })
    }
}

// -----------------------------------------------------------------------------
// 48-56. Wireless Receiver Adapters (ADS-B, BLE, RFID)
// -----------------------------------------------------------------------------

#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct AdsbParams(sys::bobcat_adsb_params_t);

impl AdsbParams {
    pub const fn new(
        flags: u32,
        known_address: u32,
        track_confirmed: u32,
        burst_start: u32,
        burst_bits: u32,
    ) -> Self {
        Self(sys::bobcat_adsb_params_t {
            struct_bytes: core::mem::size_of::<sys::bobcat_adsb_params_t>() as u32,
            abi_version: BOBCAT_ABI_VERSION,
            flags,
            known_address,
            track_confirmed,
            burst_start,
            burst_bits,
            reserved: 0,
        })
    }

    pub const fn as_raw(&self) -> &sys::bobcat_adsb_params_t {
        &self.0
    }
}

pub fn adsb_workspace_bytes(params: &AdsbParams) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_adsb_workspace_bytes(params.as_raw(), &mut bytes) })?;
    Ok(bytes)
}

#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct BleParams(sys::bobcat_ble_params_t);

impl BleParams {
    pub const fn new(
        spreading: u32,
        pdu_bits: u32,
        access_address: u32,
        crc_init: u32,
        channel: u32,
        list: u32,
    ) -> Self {
        Self(sys::bobcat_ble_params_t {
            struct_bytes: core::mem::size_of::<sys::bobcat_ble_params_t>() as u32,
            abi_version: BOBCAT_ABI_VERSION,
            spreading,
            pdu_bits,
            access_address,
            crc_init,
            channel,
            list,
        })
    }

    pub const fn as_raw(&self) -> &sys::bobcat_ble_params_t {
        &self.0
    }
}

pub fn ble_workspace_bytes(params: &BleParams) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_ble_workspace_bytes(params.as_raw(), &mut bytes) })?;
    Ok(bytes)
}

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum RfidProfile {
    Epc = sys::BOBCAT_RFID_EPC,
    Query = sys::BOBCAT_RFID_QUERY,
}

#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct RfidParams(sys::bobcat_rfid_params_t);

impl RfidParams {
    pub const fn query() -> Self {
        Self(sys::bobcat_rfid_params_t {
            struct_bytes: core::mem::size_of::<sys::bobcat_rfid_params_t>() as u32,
            abi_version: BOBCAT_ABI_VERSION,
            profile: RfidProfile::Query as u32,
            reserved: 0,
            line: sys::bobcat_mlse_params_t {
                struct_bytes: 0,
                abi_version: 0,
                line_code: 0,
                data_bits: 0,
                m: 0,
                list: 0,
                last_level: 0,
                last_bit: 0,
            },
        })
    }

    pub const fn new(profile: RfidProfile, line: MlseParams) -> Self {
        Self(sys::bobcat_rfid_params_t {
            struct_bytes: core::mem::size_of::<sys::bobcat_rfid_params_t>() as u32,
            abi_version: BOBCAT_ABI_VERSION,
            profile: profile as u32,
            reserved: 0,
            line: line.0,
        })
    }

    pub const fn as_raw(&self) -> &sys::bobcat_rfid_params_t {
        &self.0
    }
}

pub fn rfid_workspace_bytes(params: &RfidParams) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_rfid_workspace_bytes(params.as_raw(), &mut bytes) })?;
    Ok(bytes)
}

impl Context {
    pub fn adsb_encode(
        &self,
        params: &AdsbParams,
        payload: &[u8],
        ws: &mut Workspace,
        frame: &mut [u8],
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_adsb_encode(
                &self.0,
                params.as_raw(),
                ro_slice(payload),
                ws.as_rw(),
                rw_slice(frame),
            )
        })
    }

    pub fn adsb_decode(
        &self,
        params: &AdsbParams,
        rx: &Rx<'_>,
        sums_q12: &[i16],
        ws: &mut Workspace,
        frame: &mut [u8],
        report: &mut DecodeResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        let sums = ro_i16_slice(sums_q12)?;
        check(unsafe {
            sys::bobcat_adsb_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                sums,
                ws.as_rw(),
                rw_slice(frame),
                &mut report.0,
            )
        })
    }

    pub fn ble_encode(
        &self,
        params: &BleParams,
        pdu: &[u8],
        ws: &mut Workspace,
        chips: &mut [u8],
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_ble_encode(
                &self.0,
                params.as_raw(),
                ro_slice(pdu),
                ws.as_rw(),
                rw_slice(chips),
            )
        })
    }

    pub fn ble_decode(
        &self,
        params: &BleParams,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        pdu: &mut [u8],
        report: &mut DecodeResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        check(unsafe {
            sys::bobcat_ble_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                ws.as_rw(),
                rw_slice(pdu),
                &mut report.0,
            )
        })
    }

    pub fn rfid_encode(
        &self,
        params: &RfidParams,
        payload: &[u8],
        ws: &mut Workspace,
        coded: &mut [u8],
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_rfid_encode(
                &self.0,
                params.as_raw(),
                ro_slice(payload),
                ws.as_rw(),
                rw_slice(coded),
            )
        })
    }

    pub fn rfid_decode(
        &self,
        params: &RfidParams,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut DecodeResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        check(unsafe {
            sys::bobcat_rfid_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                ws.as_rw(),
                rw_slice(data),
                &mut report.0,
            )
        })
    }
}

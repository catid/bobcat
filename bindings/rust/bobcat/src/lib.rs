//! Safe, zero-allocation Rust bindings for `catid/bobcat` (`BOBCAT_2.0`).
//!
//! Covers all 67 `BOBCAT_2.0` C99 ABI functions with:
//! - Immutable [`Context`] and compiled [`Plan`] (`Send + Sync`) across all 8 concrete ISA tiers + `Auto`.
//! - Reusable 64-byte-aligned [`Workspace`] (`Send`, intentionally `!Sync`) with lazy RS1B batch
//!   descriptor allocation and post-rejection diagnostic queries (`soft_diag`, `hard_diag`).
//! - Exact preservation of `bobcat_verify` verify-then-commit (VTC) non-mutation semantics:
//!   on any error or rejection, caller output buffers and result records remain untouched.

#![deny(missing_debug_implementations)]

use purrfec_bobcat_sys as sys;
use core::ffi::{c_void, CStr};
use core::fmt;
use core::marker::PhantomData;
use core::ptr::NonNull;
use std::alloc::{alloc_zeroed, dealloc, Layout};

pub use sys::{
    BOBCAT_ABI_VERSION, BOBCAT_CHECK_CRC, BOBCAT_CHECK_PARITY, BOBCAT_CHECK_REENCODE,
    BOBCAT_CHECK_SESSION, BOBCAT_CHECK_SYNC, BOBCAT_CHECK_SYNDROME, BOBCAT_CHECK_SYNTAX,
    BOBCAT_CHECK_TRACK, BOBCAT_EXPERIMENTAL_ADSB, BOBCAT_GOLAY24_COSET_BALANCED, BOBCAT_LOG_ZERO,
    BOBCAT_MAX_CANDIDATES, BOBCAT_MAX_OBSERVATIONS, BOBCAT_MAX_WORDS, BOBCAT_MODEL_REFERENCE,
    BOBCAT_MODEL_SIGN, BOBCAT_NO_INDEX, BOBCAT_OSD_FLAG_DMIN_TAIL,
    BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE, BOBCAT_SHORT_FLAG_POLARITY_INVARIANT,
    BOBCAT_QR_FLAG_AUTO_FORMAT, BOBCAT_QR_MAX_DATA_BYTES, BOBCAT_QR_MAX_WORKSPACE_BYTES,
    BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER, BOBCAT_TAIL_ANALYTIC, BOBCAT_TAIL_CELL,
    BOBCAT_VERSION_MAJOR, BOBCAT_VERSION_MINOR, BOBCAT_VERSION_PATCH,
    BOBCAT_V_CALIBRATED, BOBCAT_V_CHECKS_PASS, BOBCAT_V_CLAMPED, BOBCAT_V_COMPLETE,
    BOBCAT_V_ERASURE, BOBCAT_V_EXPERIMENTAL, BOBCAT_V_FOLDED, BOBCAT_V_FORNEY_PASS, BOBCAT_V_H0,
    BOBCAT_V_NP_PASS, BOBCAT_V_POLARITY_FLIPPED, BOBCAT_V_TAIL_BOUND, BOBCAT_V_TIE,
    BOBCAT_WORKSPACE_ALIGN,
};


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

/// CPU ISA selector mirroring `bobcat_isa_t` (8 concrete ISA tiers + `Auto` runtime dispatch).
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

/// Codec family identifier mirroring `bobcat_codec_t`.
#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum Codec {
    Rs1b = sys::BOBCAT_CODEC_RS1B,
    GolayShort = sys::BOBCAT_CODEC_GOLAY_SHORT,
    ViterbiWava = sys::BOBCAT_CODEC_VITERBI_WAVA,
    Mlse = sys::BOBCAT_CODEC_MLSE,
    Osd = sys::BOBCAT_CODEC_OSD,
    LdpcHf = sys::BOBCAT_CODEC_LDPC_HF,
    VaraHf = sys::BOBCAT_CODEC_VARA_HF,
    Adsb = sys::BOBCAT_CODEC_ADSB,
    Ble = sys::BOBCAT_CODEC_BLE,
    Rfid = sys::BOBCAT_CODEC_RFID,
    Tpc = sys::BOBCAT_CODEC_TPC,
    QrModel2 = sys::BOBCAT_CODEC_QR_MODEL2,
}

impl Codec {
    /// Converts a raw `bobcat_codec_t` into a [`Codec`] if recognized.
    pub fn from_raw(raw: u32) -> Option<Self> {
        match raw {
            sys::BOBCAT_CODEC_RS1B => Some(Self::Rs1b),
            sys::BOBCAT_CODEC_GOLAY_SHORT => Some(Self::GolayShort),
            sys::BOBCAT_CODEC_VITERBI_WAVA => Some(Self::ViterbiWava),
            sys::BOBCAT_CODEC_MLSE => Some(Self::Mlse),
            sys::BOBCAT_CODEC_OSD => Some(Self::Osd),
            sys::BOBCAT_CODEC_LDPC_HF => Some(Self::LdpcHf),
            sys::BOBCAT_CODEC_VARA_HF => Some(Self::VaraHf),
            sys::BOBCAT_CODEC_ADSB => Some(Self::Adsb),
            sys::BOBCAT_CODEC_BLE => Some(Self::Ble),
            sys::BOBCAT_CODEC_RFID => Some(Self::Rfid),
            sys::BOBCAT_CODEC_TPC => Some(Self::Tpc),
            sys::BOBCAT_CODEC_QR_MODEL2 => Some(Self::QrModel2),
            _ => None,
        }
    }
}

/// Returns the Bobcat library version string (`"2.0.1"`).
pub fn version_string() -> &'static str {
    sys::enforce_abi_link_guard();
    let ptr = unsafe { sys::bobcat_version_string() };
    if ptr.is_null() {
        ""
    } else {
        unsafe { CStr::from_ptr(ptr) }.to_str().unwrap_or("")
    }
}

/// Returns the compiled C99 ABI version (`BOBCAT_ABI_VERSION`).
pub fn abi_version() -> u32 {
    sys::enforce_abi_link_guard();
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
    fn as_ro(&self) -> sys::bobcat_ro_t {
        sys::bobcat_ro_t {
            data: self.ptr.as_ptr().cast::<c_void>(),
            bytes: self.len,
        }
    }

    #[inline]
    fn as_rw(&mut self) -> sys::bobcat_rw_t {
        sys::bobcat_rw_t {
            data: self.ptr.as_ptr().cast::<c_void>(),
            bytes: self.len,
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
    },
    reference: sys::bobcat_llr_t {
        data: core::ptr::null(),
        count: 0,
        width: 0,
    },
};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum DiagKind {
    None,
    Soft,
    Hard,
}

/// Reusable 64-byte-aligned disposable workspace for zero-allocation steady-state calls.
///
/// Implements [`Send`] and intentionally does **not** implement [`Sync`]; use distinct
/// workspaces per concurrent thread. RS1B multi-word soft descriptor staging is allocated
/// lazily on first multi-word RS1B soft decode or explicitly via [`Workspace::reserve_rs1b_rx`].
pub struct Workspace {
    buf: AlignedBuf,
    rx_scratch: Option<Box<[sys::bobcat_rx_t]>>,
    diag_kind: DiagKind,
    _not_sync: PhantomData<*mut u8>,
}

impl fmt::Debug for Workspace {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        let cap = self.rx_scratch.as_ref().map_or(0, |s| s.len());
        f.debug_struct("Workspace")
            .field("buf", &self.buf)
            .field("rx_scratch_cap", &cap)
            .field("diag_kind", &self.diag_kind)
            .finish()
    }
}

// SAFETY: `Workspace` exclusively owns its `AlignedBuf` and optional `rx_scratch` heap allocations.
unsafe impl Send for Workspace {}

impl Workspace {
    /// Allocates a zero-initialized 64-byte-aligned workspace of `bytes` bytes.
    ///
    /// Does not preallocate the `BOBCAT_MAX_WORDS * size_of::<bobcat_rx_t>()` multi-word RS1B
    /// soft descriptor buffer (`224 KiB` on LP64, `112 KiB` on ILP32) until needed; call
    /// [`Workspace::reserve_rs1b_rx`] up front if strict zero-allocation RS1B batch soft
    /// decoding is required on the very first call.
    pub fn new(bytes: usize) -> Result<Self> {
        let align = workspace_alignment();
        Ok(Self {
            buf: AlignedBuf::new(bytes, align)?,
            rx_scratch: None,
            diag_kind: DiagKind::None,
            _not_sync: PhantomData,
        })
    }

    /// Preallocates the `BOBCAT_MAX_WORDS` RS1B soft descriptor staging buffer once so
    /// subsequent multi-word `rs1b_decode_soft` / `Plan::decode_soft` calls perform zero allocations.
    pub fn reserve_rs1b_rx(&mut self) -> Result<()> {
        if self.rx_scratch.is_none() {
            self.rx_scratch = Some(vec![EMPTY_RAW_RX; BOBCAT_MAX_WORDS as usize].into_boxed_slice());
        }
        Ok(())
    }

    /// Returns `true` if the RS1B soft descriptor staging slice has been allocated.
    #[inline]
    pub fn has_rs1b_rx_scratch(&self) -> bool {
        self.rx_scratch.is_some()
    }

    /// Ensures the workspace holds at least `min_bytes` bytes (zero allocations when already large enough).
    pub fn ensure_len(&mut self, min_bytes: usize) -> Result<()> {
        if self.buf.len() < min_bytes {
            let align = workspace_alignment();
            self.buf = AlignedBuf::new(min_bytes, align)?;
            self.diag_kind = DiagKind::None;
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

    /// Reads post-rejection soft-decoder diagnostics staged in this workspace.
    ///
    /// Returns `Err` (`Status::BadState`) when the most recent workspace operation succeeded,
    /// failed early validation, encoded data, ran standalone verification, or staged no soft rejection.
    pub fn soft_diag(&self) -> Result<SoftResult> {
        if self.diag_kind != DiagKind::Soft {
            return Err(Error {
                code: sys::BOBCAT_ERR_BAD_STATE,
            });
        }
        let mut out = SoftResult::default();
        check(unsafe { sys::bobcat_workspace_soft_diag(self.buf.as_ro(), &mut out.0) })?;
        Ok(out)
    }

    /// Queries the number of post-failure hard-decoder diagnostic records staged in this workspace.
    pub fn hard_diag_count(&self) -> Result<usize> {
        if self.diag_kind != DiagKind::Hard {
            return Err(Error {
                code: sys::BOBCAT_ERR_BAD_STATE,
            });
        }
        let mut count = 0usize;
        check(unsafe {
            sys::bobcat_workspace_hard_diag(self.buf.as_ro(), core::ptr::null_mut(), 0, &mut count)
        })?;
        Ok(count)
    }

    /// Copies post-failure hard-decoder diagnostic records staged in this workspace into `out`,
    /// returning the total number of staged records.
    pub fn hard_diag(&self, out: &mut [HardResult]) -> Result<usize> {
        if self.diag_kind != DiagKind::Hard {
            return Err(Error {
                code: sys::BOBCAT_ERR_BAD_STATE,
            });
        }
        let mut count = 0usize;
        let ptr = if out.is_empty() {
            core::ptr::null_mut()
        } else {
            out.as_mut_ptr().cast::<sys::bobcat_hard_result_t>()
        };
        check(unsafe {
            sys::bobcat_workspace_hard_diag(self.buf.as_ro(), ptr, out.len(), &mut count)
        })?;
        Ok(count)
    }

    #[inline]
    fn invalidate_diag(&mut self) {
        self.diag_kind = DiagKind::None;
        if self.buf.len() >= core::mem::size_of::<u64>() {
            // SAFETY: `self.buf.ptr` points to at least `self.buf.len()` valid writable bytes.
            unsafe {
                core::ptr::write_bytes(self.buf.ptr.as_ptr(), 0, core::mem::size_of::<u64>());
            }
        }
    }

    #[inline]
    fn record_soft_status(&mut self, st: sys::bobcat_status_t) -> Result<()> {
        if st == sys::BOBCAT_ERR_REJECTED_UNVERIFIED || st == sys::BOBCAT_ERR_UNCORRECTABLE {
            self.diag_kind = DiagKind::Soft;
        } else {
            self.diag_kind = DiagKind::None;
        }
        check(st)
    }

    #[inline]
    fn record_hard_status(&mut self, st: sys::bobcat_status_t) -> Result<()> {
        if st == sys::BOBCAT_ERR_UNCORRECTABLE {
            self.diag_kind = DiagKind::Hard;
        } else {
            self.diag_kind = DiagKind::None;
        }
        check(st)
    }

    #[inline]
    fn as_rw(&mut self) -> sys::bobcat_rw_t {
        self.invalidate_diag();
        self.buf.as_rw()
    }

    #[inline]
    fn as_rw_and_rx_scratch(
        &mut self,
        words: usize,
    ) -> Result<(sys::bobcat_rw_t, &mut [sys::bobcat_rx_t])> {
        self.invalidate_diag();
        self.reserve_rs1b_rx()?;
        let rw = self.buf.as_rw();
        let slice = self.rx_scratch.as_mut().ok_or(Error {
            code: sys::BOBCAT_ERR_INTERNAL,
        })?;
        Ok((rw, &mut slice[..words]))
    }
}

/// Immutable Bobcat dispatch context (`Send + Sync`, `16 B`).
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
        let mut raw = sys::bobcat_context_t::default();
        check(unsafe {
            sys::bobcat_context_init(&mut raw, requested as sys::bobcat_isa_t, flags)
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

/// Channel noise variance model (`sigma^2` in Q20) for matched-filter quantization (`bobcat_quantize`).
#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct ChannelModel(sys::bobcat_channel_model_t);

impl Default for ChannelModel {
    fn default() -> Self {
        // Default 0 dB Es/N0 -> sigma^2 = 0.5 = 524,288 in Q20.
        Self::new(524_288)
    }
}

impl ChannelModel {
    /// Creates a channel model with explicit noise variance `sigma2_q20` (`sigma^2 * 2^20`).
    pub const fn new(sigma2_q20: u32) -> Self {
        Self(sys::bobcat_channel_model_t { sigma2_q20 })
    }

    pub const fn sigma2_q20(&self) -> u32 {
        self.0.sigma2_q20
    }

    pub const fn with_sigma2_q20(mut self, sigma2_q20: u32) -> Self {
        self.0.sigma2_q20 = sigma2_q20;
        self
    }

    pub const fn as_raw(&self) -> &sys::bobcat_channel_model_t {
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
            Self::I8(s) => {
                if s.is_empty() {
                    Self::empty_raw()
                } else {
                    sys::bobcat_llr_t {
                        data: s.as_ptr().cast::<c_void>(),
                        count: s.len(),
                        width: 8,
                    }
                }
            }
            Self::I16(s) => {
                if s.is_empty() {
                    Self::empty_raw()
                } else {
                    sys::bobcat_llr_t {
                        data: s.as_ptr().cast::<c_void>(),
                        count: s.len(),
                        width: 16,
                    }
                }
            }
        }
    }

    #[inline]
    fn empty_raw() -> sys::bobcat_llr_t {
        sys::bobcat_llr_t {
            data: core::ptr::null(),
            count: 0,
            width: 0,
        }
    }
}

/// Verification policy mirroring `bobcat_verify_policy_t` (`40 B`).
#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct VerifyPolicy(sys::bobcat_verify_policy_t);

impl VerifyPolicy {
    /// Initializes a canonical default policy via `bobcat_verify_policy_init`.
    pub fn new() -> Result<Self> {
        sys::enforce_abi_link_guard();
        let mut raw = sys::bobcat_verify_policy_t::default();
        check(unsafe { sys::bobcat_verify_policy_init(&mut raw) })?;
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
    policy: Option<&'a VerifyPolicy>,
    data: LlrSlice<'a>,
    reference: Option<LlrSlice<'a>>,
}

impl<'a> Rx<'a> {
    /// Creates an observation without an independent reference channel.
    pub const fn new(policy: &'a VerifyPolicy, data: LlrSlice<'a>) -> Self {
        Self {
            policy: Some(policy),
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
            policy: Some(policy),
            data,
            reference: Some(reference),
        }
    }

    /// Creates an observation with `policy = NULL` (for `vara_hf_combine`, which uses the
    /// session policy pinned at `VaraState::new`).
    pub const fn unpolicied(data: LlrSlice<'a>) -> Self {
        Self {
            policy: None,
            data,
            reference: None,
        }
    }

    /// Creates an observation with `policy = NULL` and known reference/sync LLRs
    /// (for `vara_hf_combine`).
    pub const fn unpolicied_with_reference(data: LlrSlice<'a>, reference: LlrSlice<'a>) -> Self {
        Self {
            policy: None,
            data,
            reference: Some(reference),
        }
    }

    #[inline]
    fn to_raw(self) -> sys::bobcat_rx_t {
        sys::bobcat_rx_t {
            policy: match self.policy {
                Some(p) => p.as_raw(),
                None => core::ptr::null(),
            },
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

/// Standalone verifier evidence envelope (`bobcat_evidence_t`, `24 B` on LP64, `20 B` on i386 ILP32).
#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Evidence(sys::bobcat_evidence_t);

impl Evidence {
    pub const fn new(flags: u32, omitted_hi: i64, reference_lo: i64) -> Self {
        Self(sys::bobcat_evidence_t {
            flags,
            omitted_hi,
            reference_lo,
        })
    }

    pub const fn as_raw(&self) -> &sys::bobcat_evidence_t {
        &self.0
    }
}

/// Output of standalone [`Context::verify`] or embedded inside [`SoftResult`].
///
/// A standalone `bobcat_verify` call returns `Ok` for a completed evaluation; always
/// inspect [`VerifyResult::is_accepted`] before committing a candidate.
#[repr(transparent)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct VerifyResult(sys::bobcat_verify_result_t);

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

/// Hard bounded-distance / erasure decoder report mirroring `bobcat_hard_result_t` (`20 B`).
///
/// Carries no soft posterior claim (`#[repr(transparent)]`, zero-copy in batch slices).
#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct HardResult(sys::bobcat_hard_result_t);

impl Default for HardResult {
    fn default() -> Self {
        Self(sys::bobcat_hard_result_t {
            status: 0,
            kind: 0,
            corrected: 0,
            erased_used: 0,
            failing_word_index: BOBCAT_NO_INDEX,
        })
    }
}

impl HardResult {
    #[inline]
    pub const fn raw_status(&self) -> i32 {
        self.0.status
    }

    #[inline]
    pub fn status(&self) -> Option<Status> {
        Status::from_raw(self.0.status)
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
    pub const fn erased_used(&self) -> u32 {
        self.0.erased_used
    }

    #[inline]
    pub const fn failing_word_index(&self) -> Option<u32> {
        if self.0.failing_word_index == BOBCAT_NO_INDEX {
            None
        } else {
            Some(self.0.failing_word_index)
        }
    }

    #[inline]
    pub const fn as_raw(&self) -> &sys::bobcat_hard_result_t {
        &self.0
    }
}

/// Verified soft-decision decoder report mirroring `bobcat_soft_result_t` (`64 B`).
///
/// Layout-identical (`#[repr(transparent)]`) so `&mut [SoftResult]` passes zero-copy
/// to batch RS1B soft decoders without any heap allocation.
#[repr(transparent)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SoftResult(sys::bobcat_soft_result_t);

/// Type alias preserving `DecodeResult` ergonomics for verified soft-decision results.
pub type DecodeResult = SoftResult;

impl SoftResult {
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
    pub const fn as_raw(&self) -> &sys::bobcat_soft_result_t {
        &self.0
    }
}

// -----------------------------------------------------------------------------
// 10-15. Compiled Immutable Codec Plan & Geometry
// -----------------------------------------------------------------------------

/// Codec geometry metadata mirroring `bobcat_geometry_t` (`64 B` on LP64).
#[repr(transparent)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Geometry(sys::bobcat_geometry_t);

impl Geometry {
    #[inline]
    pub fn codec(&self) -> Option<Codec> {
        Codec::from_raw(self.0.codec)
    }

    #[inline]
    pub const fn raw_codec(&self) -> u32 {
        self.0.codec
    }

    #[inline]
    pub const fn min_looks(&self) -> u32 {
        self.0.min_looks
    }

    #[inline]
    pub const fn mandatory_checks(&self) -> u32 {
        self.0.mandatory_checks
    }

    #[inline]
    pub const fn max_batch(&self) -> u32 {
        self.0.max_batch
    }

    #[inline]
    pub const fn data_bits(&self) -> usize {
        self.0.data_bits
    }

    #[inline]
    pub const fn wire_bits(&self) -> usize {
        self.0.wire_bits
    }

    #[inline]
    pub const fn data_bytes(&self) -> usize {
        self.0.data_bytes
    }

    #[inline]
    pub const fn wire_bytes(&self) -> usize {
        self.0.wire_bytes
    }

    /// Expected decoded output span size (`wire_bytes` for `Codec::Rs1b` and `Codec::Adsb`,
    /// `data_bytes` otherwise).
    #[inline]
    pub const fn decoded_bytes(&self) -> usize {
        if self.0.codec == sys::BOBCAT_CODEC_RS1B || self.0.codec == sys::BOBCAT_CODEC_ADSB {
            self.0.wire_bytes
        } else {
            self.0.data_bytes
        }
    }

    #[inline]
    pub const fn workspace_bytes(&self) -> usize {
        self.0.workspace_bytes
    }

    #[inline]
    pub const fn plan_bytes(&self) -> usize {
        self.0.plan_bytes
    }

    #[inline]
    pub const fn as_raw(&self) -> &sys::bobcat_geometry_t {
        &self.0
    }
}

/// Borrowed descriptor for compiling an immutable [`Plan`] (`bobcat_plan_spec_t`).
#[derive(Clone, Copy, Debug)]
pub struct PlanSpec<'a> {
    raw: sys::bobcat_plan_spec_t,
    _lt: PhantomData<&'a ()>,
}

impl<'a> PlanSpec<'a> {
    pub const fn rs1b(params: &'a Rs1bParams, words: usize) -> Self {
        Self {
            raw: sys::bobcat_plan_spec_t {
                codec: sys::BOBCAT_CODEC_RS1B,
                flags: 0,
                batch: words,
                params: (params as *const Rs1bParams).cast::<c_void>(),
            },
            _lt: PhantomData,
        }
    }

    pub const fn golay_short(params: &'a GolayShortParams) -> Self {
        Self {
            raw: sys::bobcat_plan_spec_t {
                codec: sys::BOBCAT_CODEC_GOLAY_SHORT,
                flags: 0,
                batch: 1,
                params: (params as *const GolayShortParams).cast::<c_void>(),
            },
            _lt: PhantomData,
        }
    }

    pub const fn viterbi_wava(params: &'a ViterbiWavaParams) -> Self {
        Self {
            raw: sys::bobcat_plan_spec_t {
                codec: sys::BOBCAT_CODEC_VITERBI_WAVA,
                flags: 0,
                batch: 1,
                params: (params as *const ViterbiWavaParams).cast::<c_void>(),
            },
            _lt: PhantomData,
        }
    }

    pub const fn mlse(params: &'a MlseParams) -> Self {
        Self {
            raw: sys::bobcat_plan_spec_t {
                codec: sys::BOBCAT_CODEC_MLSE,
                flags: 0,
                batch: 1,
                params: (params as *const MlseParams).cast::<c_void>(),
            },
            _lt: PhantomData,
        }
    }

    pub const fn osd(params: &'a OsdParams<'a>) -> Self {
        Self {
            raw: sys::bobcat_plan_spec_t {
                codec: sys::BOBCAT_CODEC_OSD,
                flags: 0,
                batch: 1,
                params: (&params.raw as *const sys::bobcat_osd_params_t).cast::<c_void>(),
            },
            _lt: PhantomData,
        }
    }

    pub const fn ldpc_hf(params: &'a LdpcHfParams) -> Self {
        Self {
            raw: sys::bobcat_plan_spec_t {
                codec: sys::BOBCAT_CODEC_LDPC_HF,
                flags: 0,
                batch: 1,
                params: (params as *const LdpcHfParams).cast::<c_void>(),
            },
            _lt: PhantomData,
        }
    }

    pub const fn vara_hf(params: &'a VaraHfParams) -> Self {
        Self {
            raw: sys::bobcat_plan_spec_t {
                codec: sys::BOBCAT_CODEC_VARA_HF,
                flags: 0,
                batch: 1,
                params: (params as *const VaraHfParams).cast::<c_void>(),
            },
            _lt: PhantomData,
        }
    }

    pub const fn adsb(params: &'a AdsbParams) -> Self {
        Self {
            raw: sys::bobcat_plan_spec_t {
                codec: sys::BOBCAT_CODEC_ADSB,
                flags: 0,
                batch: 1,
                params: (params as *const AdsbParams).cast::<c_void>(),
            },
            _lt: PhantomData,
        }
    }

    pub const fn ble(params: &'a BleParams) -> Self {
        Self {
            raw: sys::bobcat_plan_spec_t {
                codec: sys::BOBCAT_CODEC_BLE,
                flags: 0,
                batch: 1,
                params: (params as *const BleParams).cast::<c_void>(),
            },
            _lt: PhantomData,
        }
    }

    pub const fn rfid(params: &'a RfidParams) -> Self {
        Self {
            raw: sys::bobcat_plan_spec_t {
                codec: sys::BOBCAT_CODEC_RFID,
                flags: 0,
                batch: 1,
                params: (params as *const RfidParams).cast::<c_void>(),
            },
            _lt: PhantomData,
        }
    }

    pub const fn tpc(params: &'a TpcParams) -> Self {
        Self {
            raw: sys::bobcat_plan_spec_t {
                codec: sys::BOBCAT_CODEC_TPC,
                flags: 0,
                batch: 1,
                params: (params as *const TpcParams).cast::<c_void>(),
            },
            _lt: PhantomData,
        }
    }

    pub const fn qr_model2(params: &'a QrModel2Params) -> Self {
        Self {
            raw: sys::bobcat_plan_spec_t {
                codec: sys::BOBCAT_CODEC_QR_MODEL2,
                flags: 0,
                batch: 1,
                params: (params as *const QrModel2Params).cast::<c_void>(),
            },
            _lt: PhantomData,
        }
    }

    pub const fn as_raw(&self) -> &sys::bobcat_plan_spec_t {
        &self.raw
    }
}

/// Queries required 64-byte-aligned storage bytes for [`Plan::new`].
pub fn plan_storage_bytes(spec: &PlanSpec<'_>) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_plan_storage_bytes(spec.as_raw(), &mut bytes) })?;
    Ok(bytes)
}

/// Immutable precompiled codec plan (`Send + Sync`).
///
/// Owns its heap-pinned 64-byte-aligned arena (`bobcat_plan_init` deep-copies the context,
/// parameters, and any custom OSD generator matrix), so a `Plan` can be shared freely across
/// threads while each thread supplies its own reusable [`Workspace`].
pub struct Plan {
    _storage: AlignedBuf,
    ptr: NonNull<sys::bobcat_plan_t>,
    geom: Geometry,
    batch: usize,
}

impl fmt::Debug for Plan {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("Plan")
            .field("codec", &self.geom.codec())
            .field("batch", &self.batch)
            .field("geometry", &self.geom)
            .finish()
    }
}

// SAFETY: `bobcat_plan_t` is strictly read-only after `bobcat_plan_init` and self-contained
// inside `_storage` (which never moves on the heap until `Drop`).
unsafe impl Send for Plan {}
unsafe impl Sync for Plan {}

impl Plan {
    /// Compiles an immutable codec plan into heap-pinned 64-byte-aligned storage.
    pub fn new(ctx: &Context, spec: &PlanSpec<'_>) -> Result<Self> {
        let need = plan_storage_bytes(spec)?;
        let mut storage = AlignedBuf::new(need, workspace_alignment())?;
        let mut out_ptr: *const sys::bobcat_plan_t = core::ptr::null();
        check(unsafe {
            sys::bobcat_plan_init(&ctx.0, spec.as_raw(), storage.as_rw(), &mut out_ptr)
        })?;
        let ptr = NonNull::new(out_ptr.cast_mut()).ok_or(Error {
            code: sys::BOBCAT_ERR_BAD_STATE,
        })?;
        let mut geom = Geometry::default();
        check(unsafe { sys::bobcat_plan_geometry(ptr.as_ptr(), &mut geom.0) })?;
        Ok(Self {
            _storage: storage,
            ptr,
            geom,
            batch: spec.raw.batch,
        })
    }

    /// Codec family configured for this plan.
    #[inline]
    pub fn codec(&self) -> Option<Codec> {
        self.geom.codec()
    }

    /// Cached codec geometry (`data_bits`, `wire_bits`, `workspace_bytes`, `min_looks`, etc.).
    #[inline]
    pub const fn geometry(&self) -> Geometry {
        self.geom
    }

    /// Configured batch word count (`1` for non-RS1B codecs, `1..=BOBCAT_MAX_WORDS` for RS1B).
    #[inline]
    pub const fn batch(&self) -> usize {
        self.batch
    }

    /// Allocates a workspace sized for this plan (pre-reserving RS1B soft descriptors when `batch > 1`).
    pub fn new_workspace(&self) -> Result<Workspace> {
        let mut ws = Workspace::new(self.geom.workspace_bytes())?;
        if self.geom.raw_codec() == sys::BOBCAT_CODEC_RS1B && self.batch > 1 {
            ws.reserve_rs1b_rx()?;
        }
        Ok(ws)
    }

    /// Zero-allocation encode via `bobcat_plan_encode` using a prepared [`Workspace`].
    pub fn encode(&self, data: &[u8], ws: &mut Workspace, coded: &mut [u8]) -> Result<()> {
        let rw_ws = ws.as_rw();
        check(unsafe {
            sys::bobcat_plan_encode(
                self.ptr.as_ptr(),
                ro_slice(data),
                rw_ws,
                rw_slice(coded),
            )
        })
    }

    /// Zero-allocation hard bounded-distance / erasure decode via `bobcat_plan_decode`.
    ///
    /// Preserves trailing `reports` elements beyond the decoded frame/batch count.
    pub fn decode(
        &self,
        received: &[u8],
        erased: Option<&[u8]>,
        ws: &mut Workspace,
        decoded: &mut [u8],
        reports: &mut [HardResult],
    ) -> Result<()> {
        let rw_ws = ws.as_rw();
        let (rep_ptr, rep_cnt) = if reports.is_empty() {
            (core::ptr::null_mut(), 0usize)
        } else {
            let cnt = if self.geom.raw_codec() == sys::BOBCAT_CODEC_RS1B {
                reports.len()
            } else {
                1usize
            };
            (reports.as_mut_ptr().cast::<sys::bobcat_hard_result_t>(), cnt)
        };
        let st = unsafe {
            sys::bobcat_plan_decode(
                self.ptr.as_ptr(),
                ro_slice(received),
                ro_opt_slice(erased),
                rw_ws,
                rw_slice(decoded),
                rep_ptr,
                rep_cnt,
            )
        };
        ws.record_hard_status(st)
    }

    /// Zero-allocation single-frame soft decode via `bobcat_plan_decode_soft`.
    pub fn decode_soft_one(
        &self,
        rx: &Rx<'_>,
        aux: Option<&[u8]>,
        ws: &mut Workspace,
        decoded: &mut [u8],
        report: &mut SoftResult,
    ) -> Result<()> {
        ws.invalidate_diag();
        if self.batch != 1 {
            return Err(Error {
                code: sys::BOBCAT_ERR_INVALID_ARG,
            });
        }
        let rw_ws = ws.as_rw();
        let raw_rx = rx.to_raw();
        let st = unsafe {
            sys::bobcat_plan_decode_soft(
                self.ptr.as_ptr(),
                &raw_rx,
                ro_opt_slice(aux),
                rw_ws,
                rw_slice(decoded),
                &mut report.0,
                1,
            )
        };
        ws.record_soft_status(st)
    }

    /// Batch or single-frame soft decode via `bobcat_plan_decode_soft`.
    ///
    /// Performs zero heap allocations on single-frame (`batch == 1`) calls even with a fresh
    /// [`Workspace`], and zero heap allocations in steady state on multi-word RS1B (`batch > 1`)
    /// calls when `ws` was created via [`Plan::new_workspace`] or pre-reserved with
    /// [`Workspace::reserve_rs1b_rx`] (an unreserved [`Workspace::new`] lazily allocates its
    /// `BOBCAT_MAX_WORDS * size_of::<bobcat_rx_t>()` RS1B descriptor buffer on the first multi-word call — `224 KiB` on LP64, `112 KiB` on ILP32).
    ///
    /// For `Codec::Adsb`, pass the 112 `i16` pulse-pair sums via [`Plan::decode_adsb`] or as native
    /// byte slice in `aux`; for `Codec::Rs1b`, `aux` is the optional erasure byte/bit mask.
    pub fn decode_soft(
        &self,
        rx: &[Rx<'_>],
        aux: Option<&[u8]>,
        ws: &mut Workspace,
        decoded: &mut [u8],
        reports: &mut [SoftResult],
    ) -> Result<()> {
        ws.invalidate_diag();
        let words = rx.len();
        if words == 0 || words != self.batch || reports.is_empty() {
            return Err(Error {
                code: sys::BOBCAT_ERR_INVALID_ARG,
            });
        }
        if reports.len() < words {
            return Err(Error {
                code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
            });
        }
        let rep_ptr = reports.as_mut_ptr().cast::<sys::bobcat_soft_result_t>();
        if words == 1 {
            let rw_ws = ws.as_rw();
            let raw_rx = rx[0].to_raw();
            let st = unsafe {
                sys::bobcat_plan_decode_soft(
                    self.ptr.as_ptr(),
                    &raw_rx,
                    ro_opt_slice(aux),
                    rw_ws,
                    rw_slice(decoded),
                    rep_ptr,
                    1,
                )
            };
            return ws.record_soft_status(st);
        }
        let (rw_ws, rx_scratch) = ws.as_rw_and_rx_scratch(words)?;
        for (dst, src) in rx_scratch.iter_mut().zip(rx.iter()) {
            *dst = src.to_raw();
        }
        let rx_ptr = rx_scratch.as_ptr();
        let st = unsafe {
            sys::bobcat_plan_decode_soft(
                self.ptr.as_ptr(),
                rx_ptr,
                ro_opt_slice(aux),
                rw_ws,
                rw_slice(decoded),
                rep_ptr,
                reports.len(),
            )
        };
        rx_scratch.fill(EMPTY_RAW_RX);
        ws.record_soft_status(st)
    }

    /// Zero-allocation ADS-B Mode-S soft decode via `bobcat_plan_decode_soft` with typed `sums_q12`.
    ///
    /// Returns `Err` (`Status::InvalidArg`) if `self.codec() != Some(Codec::Adsb)`.
    pub fn decode_adsb(
        &self,
        rx: &Rx<'_>,
        sums_q12: &[i16],
        ws: &mut Workspace,
        frame: &mut [u8],
        report: &mut SoftResult,
    ) -> Result<()> {
        ws.invalidate_diag();
        if self.codec() != Some(Codec::Adsb) {
            return Err(Error {
                code: sys::BOBCAT_ERR_INVALID_ARG,
            });
        }
        let raw_rx = rx.to_raw();
        let sums = ro_i16_slice(sums_q12)?;
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_plan_decode_soft(
                self.ptr.as_ptr(),
                &raw_rx,
                sums,
                rw_ws,
                rw_slice(frame),
                &mut report.0,
                1,
            )
        };
        ws.record_soft_status(st)
    }
}

// -----------------------------------------------------------------------------
// 16-21. Calibration, Quantization, LLR Stacking & Common Acceptance
// -----------------------------------------------------------------------------

/// Queries required workspace bytes for standalone [`Context::verify`].
pub fn verify_workspace_bytes(candidate_count: usize) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_verify_workspace_bytes(candidate_count, &mut bytes) })?;
    Ok(bytes)
}

impl Context {
    /// Quantizes signed Q12 channel observations into signed 8-bit Q3 LLRs using `channel` (`sigma2_q20`).
    pub fn quantize_i8(
        &self,
        channel: &ChannelModel,
        samples_q12: &[i16],
        llrs_q3: &mut [i8],
    ) -> Result<()> {
        let src = ro_i16_slice(samples_q12)?;
        let dst = rw_i8_slice(llrs_q3);
        check(unsafe { sys::bobcat_quantize(&self.0, channel.as_raw(), src, 8, dst) })
    }

    /// Quantizes signed Q12 channel observations into signed 16-bit Q8 LLRs using `channel` (`sigma2_q20`).
    pub fn quantize_i16(
        &self,
        channel: &ChannelModel,
        samples_q12: &[i16],
        llrs_q8: &mut [i16],
    ) -> Result<()> {
        let src = ro_i16_slice(samples_q12)?;
        let dst = rw_i16_slice(llrs_q8)?;
        check(unsafe { sys::bobcat_quantize(&self.0, channel.as_raw(), src, 16, dst) })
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
// 22-25. Cyclic Byte RS (RS1B)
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
    GmdChase = sys::BOBCAT_RS_GMD_CHASE,
    BitErasures = sys::BOBCAT_RS_BIT_ERASURES,
    GrayChase2 = sys::BOBCAT_RS_GRAY_CHASE2,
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
            n,
            k,
            polynomial,
            fcr,
            prim,
            basis: basis as u32,
            soft_mode: sys::BOBCAT_RS_GMD_CHASE,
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
        reports: &mut [HardResult],
    ) -> Result<()> {
        let rep_ptr = if reports.is_empty() {
            core::ptr::null_mut()
        } else {
            reports.as_mut_ptr().cast::<sys::bobcat_hard_result_t>()
        };
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_rs1b_decode(
                &self.0,
                params.as_raw(),
                words,
                ro_slice(received),
                ro_opt_slice(erased),
                rw_ws,
                rw_slice(corrected_words),
                rep_ptr,
                reports.len(),
            )
        };
        ws.record_hard_status(st)
    }

    /// Soft-decision RS1B batch decoder (`1..=BOBCAT_MAX_WORDS` words).
    ///
    /// Accepts `reports.len() >= words` (`Err(BufferTooSmall)` when `1 <= reports.len() < words`).
    /// Single-word calls stage `rx` on the stack with zero heap allocations even on a fresh
    /// `Workspace`; multi-word calls use `ws`'s lazy RS1B descriptor array (call
    /// [`Workspace::reserve_rs1b_rx`] once up front for zero first-call allocations).
    pub fn rs1b_decode_soft(
        &self,
        params: &Rs1bParams,
        rx: &[Rx<'_>],
        erased: Option<&[u8]>,
        ws: &mut Workspace,
        corrected_words: &mut [u8],
        reports: &mut [SoftResult],
    ) -> Result<()> {
        ws.invalidate_diag();
        let words = rx.len();
        if words == 0 || words > (BOBCAT_MAX_WORDS as usize) || reports.is_empty() {
            return Err(Error {
                code: sys::BOBCAT_ERR_INVALID_ARG,
            });
        }
        if reports.len() < words {
            return Err(Error {
                code: sys::BOBCAT_ERR_BUFFER_TOO_SMALL,
            });
        }
        let rep_ptr = reports.as_mut_ptr().cast::<sys::bobcat_soft_result_t>();
        if words == 1 {
            let raw_rx = rx[0].to_raw();
            let rw_ws = ws.as_rw();
            let st = unsafe {
                sys::bobcat_rs1b_decode_soft(
                    &self.0,
                    params.as_raw(),
                    &raw_rx,
                    1,
                    ro_opt_slice(erased),
                    rw_ws,
                    rw_slice(corrected_words),
                    rep_ptr,
                    reports.len(),
                )
            };
            return ws.record_soft_status(st);
        }
        let (rw_ws, rx_scratch) = ws.as_rw_and_rx_scratch(words)?;
        for (dst, src) in rx_scratch.iter_mut().zip(rx.iter()) {
            *dst = src.to_raw();
        }
        let rx_ptr = rx_scratch.as_ptr();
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
        ws.record_soft_status(st)
    }
}

// -----------------------------------------------------------------------------
// 26-30. Short Block & QR Header Codes (Turyn Golay / BCH / QR16 / QR Format & Version)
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
            profile: profile as u32,
            algorithm: algorithm as u32,
            uap: 0,
            flags: 0,
            copies: 0,
            coset_mask: 0,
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

    /// Configures physical copy count (`0` or `1` -> 1 copy; `2` -> 2 copies on
    /// `ShortProfile::QrFormat` and `ShortProfile::QrVersion`).
    pub const fn with_copies(mut self, copies: u32) -> Self {
        self.0.copies = copies;
        self
    }

    pub const fn copies(&self) -> u32 {
        self.0.copies
    }

    pub const fn with_coset_mask(mut self, coset_mask: u64) -> Self {
        self.0.coset_mask = coset_mask;
        self
    }

    pub const fn coset_mask(&self) -> u64 {
        self.0.coset_mask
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

/// Multi-hypothesis short-code batch report mirroring `bobcat_short_batch_result_t` (`80 B` on LP64, `76 B` on i386 ILP32).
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
        report: &mut HardResult,
    ) -> Result<()> {
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_golay_short_decode(
                &self.0,
                params.as_raw(),
                ro_slice(received),
                rw_ws,
                rw_slice(data),
                &mut report.0,
            )
        };
        ws.record_hard_status(st)
    }

    pub fn golay_short_decode_soft(
        &self,
        params: &GolayShortParams,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut SoftResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_golay_short_decode_soft(
                &self.0,
                params.as_raw(),
                &raw_rx,
                rw_ws,
                rw_slice(data),
                &mut report.0,
            )
        };
        ws.record_soft_status(st)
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
        ws.invalidate_diag();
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
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_short_decode_batch(
                &self.0,
                params.as_raw(),
                &raw_rx,
                looks,
                rw_ws,
                rw_slice(data),
                &mut report.0,
                lk_ptr,
                lk_cnt,
            )
        };
        ws.record_soft_status(st)
    }
}

// -----------------------------------------------------------------------------
// 31-35. Convolutional (Viterbi/WAVA), CCSDS Concatenated & Line Codes (MLSE)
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
        })
    }

    /// HF control `K=9`, 64-bit tail-biting WAVA preset (`g0=0x1AF`, `g1=0x11D`).
    pub const fn k9_wava_64() -> Self {
        Self::new(9, 64, 0x1AF, 0x11D, Termination::TailBiting)
    }

    /// Concatenated CCSDS `K=7` + `RS(255,223)` preset (`g0=0x4F`, `g1=0x6D`, `invert=2`, `list=32`).
    ///
    /// Uses checked multiplication so out-of-range `interleave` values never panic or wrap
    /// before native parameter validation (`interleave` must be `1..=5`).
    pub const fn ccsds_rs(interleave: u32, termination: Termination) -> Self {
        let data_bits = match 2040u32.checked_mul(interleave) {
            Some(bits) => bits,
            None => u32::MAX,
        };
        Self::new(7, data_bits, 0x4F, 0x6D, termination)
            .with_invert(2)
            .with_list(32)
            .with_profile(TrellisProfile::CcsdsRs)
            .with_interleave(interleave)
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

    /// Unified trellis / WAVA / concatenated CCSDS-RS soft decoder (`bobcat_viterbi_wava_decode`).
    pub fn viterbi_wava_decode(
        &self,
        params: &ViterbiWavaParams,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut SoftResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_viterbi_wava_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                rw_ws,
                rw_slice(data),
                &mut report.0,
            )
        };
        ws.record_soft_status(st)
    }

    pub fn mlse_decode(
        &self,
        params: &MlseParams,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut SoftResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_mlse_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                rw_ws,
                rw_slice(data),
                &mut report.0,
            )
        };
        ws.record_soft_status(st)
    }
}

// -----------------------------------------------------------------------------
// 36-38. Binary Ordered-Statistics Decoding (OSD)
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
    /// Creates an OSD parameter descriptor for a built-in preset profile (`n = 0, k = 0` infers preset dims).
    pub const fn preset(profile: OsdProfile, order: u32, n: u32, k: u32) -> Self {
        Self {
            raw: sys::bobcat_osd_params_t {
                profile: profile as u32,
                order,
                n,
                k,
                flags: 0,
                generator: sys::bobcat_ro_t {
                    data: core::ptr::null(),
                    bytes: 0,
                },
            },
            _gen: PhantomData,
        }
    }

    /// Creates an OSD preset descriptor inferring `(n, k)` automatically from `profile`.
    pub const fn preset_auto(profile: OsdProfile, order: u32) -> Self {
        Self::preset(profile, order, 0, 0)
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
                profile: OsdProfile::Custom as u32,
                order,
                n,
                k,
                flags: 0,
                generator: ro_slice(generator),
            },
            _gen: PhantomData,
        }
    }

    /// Configures OSD flags (e.g. [`BOBCAT_OSD_FLAG_DMIN_TAIL`]).
    pub const fn with_flags(mut self, flags: u32) -> Self {
        self.raw.flags = flags;
        self
    }

    pub const fn flags(&self) -> u32 {
        self.raw.flags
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
        report: &mut SoftResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_osd_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                rw_ws,
                rw_slice(data),
                &mut report.0,
            )
        };
        ws.record_soft_status(st)
    }
}

// -----------------------------------------------------------------------------
// 39-41. HF Parity Graphs (LDPC)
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
            graph: graph as u32,
            iterations,
            order,
            fold_crc,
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
        report: &mut SoftResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_ldpc_hf_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                rw_ws,
                rw_slice(data),
                &mut report.0,
            )
        };
        ws.record_soft_status(st)
    }
}

// -----------------------------------------------------------------------------
// 42-51. Open HF Control & Incremental Redundancy (VARA-HF)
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
            k,
            rate: rate as u32,
            control: control as u32,
            session,
            sequence,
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
            symbols,
            tones,
            pilots,
            floor_q24,
            nominal_q24,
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
    /// Allocates pinned 64-byte-aligned storage and initializes an HF combining state
    /// with an immutable session [`VerifyPolicy`].
    pub fn new(ctx: &Context, params: &VaraHfParams, policy: &VerifyPolicy) -> Result<Self> {
        let need = vara_hf_state_bytes(params)?;
        let mut storage = AlignedBuf::new(need, workspace_alignment())?;
        let mut out: *mut sys::bobcat_vara_state_t = core::ptr::null_mut();
        check(unsafe {
            sys::bobcat_vara_hf_init(
                &ctx.0,
                params.as_raw(),
                policy.as_raw(),
                storage.as_rw(),
                &mut out,
            )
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
        report: &mut SoftResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_vara_hf_control_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                rw_ws,
                &mut round.0,
                &mut report.0,
            )
        };
        ws.record_soft_status(st)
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
        report: &mut SoftResult,
    ) -> Result<()> {
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_vara_hf_decode(
                &self.0,
                state.ptr.as_ptr(),
                rw_ws,
                rw_slice(data),
                &mut report.0,
            )
        };
        ws.record_soft_status(st)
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
// 52-60. Wireless Receiver Adapters (ADS-B, BLE, RFID)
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
            flags,
            known_address,
            track_confirmed,
            burst_start,
            burst_bits,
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
            profile: RfidProfile::Query as u32,
            line: sys::bobcat_mlse_params_t {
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
            profile: profile as u32,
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
        report: &mut SoftResult,
    ) -> Result<()> {
        ws.invalidate_diag();
        let raw_rx = rx.to_raw();
        let sums = ro_i16_slice(sums_q12)?;
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_adsb_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                sums,
                rw_ws,
                rw_slice(frame),
                &mut report.0,
            )
        };
        ws.record_soft_status(st)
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
        report: &mut SoftResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_ble_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                rw_ws,
                rw_slice(pdu),
                &mut report.0,
            )
        };
        ws.record_soft_status(st)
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
        report: &mut SoftResult,
    ) -> Result<()> {
        let raw_rx = rx.to_raw();
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_rfid_decode(
                &self.0,
                params.as_raw(),
                &raw_rx,
                rw_ws,
                rw_slice(data),
                &mut report.0,
            )
        };
        ws.record_soft_status(st)
    }
}


// ============================================================================
// Rectangular Extended-BCH Turbo Product Codes (TPC) & QR Model 2 Soft Helper
// ============================================================================

/// Rectangular `t = 2` Extended-BCH (`d_min = 6` -> 2D `d_min = 36`) Turbo Product Code profile.
#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum TpcProfile {
    /// `eBCH(128,113,6)^2` (`12,769-bit (1,597 B)` payload -> `2,048 B` `16,384`-bit 2D codeword).
    Tpc128x128 = sys::BOBCAT_TPC_128X128,
    /// `eBCH(128,113,6)^2` with internal `CRC-32C` (`12,737-bit (1,593 B)` payload -> `2,048 B` codeword).
    Tpc128x128Crc32c = sys::BOBCAT_TPC_128X128_CRC32C,
    /// `eBCH(256,239,6)^2` (`57,121-bit (7,141 B)` payload -> `8,192 B` `65,536`-bit 2D codeword).
    Tpc256x256 = sys::BOBCAT_TPC_256X256,
    /// `eBCH(256,239,6)^2` with internal `CRC-32C` (`57,089-bit (7,137 B)` payload -> `8,192 B` codeword).
    Tpc256x256Crc32c = sys::BOBCAT_TPC_256X256_CRC32C,
}

/// Parameters for [`Context::tpc_encode`], [`Context::tpc_decode`], and [`Context::tpc_decode_soft`].
#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct TpcParams(sys::bobcat_tpc_params_t);

impl TpcParams {
    /// Constructs TPC parameters (`half_iterations = 0` defaults to `8`, `chase_bits = 0` defaults to `4`).
    pub const fn new(profile: TpcProfile, half_iterations: u32, chase_bits: u32) -> Self {
        Self(sys::bobcat_tpc_params_t {
            profile: profile as u32,
            half_iterations,
            chase_bits,
            flags: 0,
        })
    }

    /// Default configuration (`8` half-iterations, `p = 4` Gray-code Chase patterns per row/col).
    pub const fn default_for(profile: TpcProfile) -> Self {
        Self::new(profile, 0, 0)
    }

    pub const fn with_flags(mut self, flags: u32) -> Self {
        self.0.flags = flags;
        self
    }

    pub const fn as_raw(&self) -> &sys::bobcat_tpc_params_t {
        &self.0
    }
}

/// Queries required 64-byte-aligned workspace size for `TPC` operations.
pub fn tpc_workspace_bytes(params: &TpcParams) -> Result<usize> {
    let mut bytes = 0usize;
    check(unsafe { sys::bobcat_tpc_workspace_bytes(params.as_raw(), &mut bytes) })?;
    Ok(bytes)
}

/// ISO/IEC 18004 QR Model 2 Error Correction Level (`L`, `M`, `Q`, `H`).
#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum QrEcLevel {
    L = sys::BOBCAT_QR_EC_L,
    M = sys::BOBCAT_QR_EC_M,
    Q = sys::BOBCAT_QR_EC_Q,
    H = sys::BOBCAT_QR_EC_H,
}

/// Soft LLR input layout for [`Context::qr_model2_decode_soft`].
#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum QrInputKind {
    /// Interleaved codeword-stream LLRs (`total_codewords * 8 + remainder_bits`, unmasked).
    CodewordLlrs = sys::BOBCAT_QR_INPUT_CODEWORD_LLRS,
    /// Full `dimension * dimension` row-major masked QR module grid LLRs (`+LLR -> white 0`, `-LLR -> dark 1`).
    GridLlrs = sys::BOBCAT_QR_INPUT_GRID_LLRS,
}

/// Parameters for [`qr_model2_geometry`], [`Context::qr_model2_encode`], and [`Context::qr_model2_decode_soft`].
#[repr(transparent)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct QrModel2Params(sys::bobcat_qr_model2_params_t);

impl QrModel2Params {
    /// Constructs QR Model 2 parameters (`version` in `1..=40`, `mask_pattern` in `0..=7`).
    pub const fn new(
        version: u32,
        ec_level: QrEcLevel,
        mask_pattern: u32,
        input_kind: QrInputKind,
        soft_mode: Rs1bSoftMode,
    ) -> Self {
        Self(sys::bobcat_qr_model2_params_t {
            version,
            ec_level: ec_level as u32,
            mask_pattern,
            input_kind: input_kind as u32,
            soft_mode: soft_mode as u32,
            flags: 0,
        })
    }

    /// Masked `dimension * dimension` QR module grid configuration using `GmdChase` soft RS decoding.
    pub const fn masked_grid(version: u32, ec_level: QrEcLevel, mask_pattern: u32) -> Self {
        Self::new(
            version,
            ec_level,
            mask_pattern,
            QrInputKind::GridLlrs,
            Rs1bSoftMode::GmdChase,
        )
    }

    /// Interleaved codeword-stream LLR configuration using `GmdChase` soft RS decoding.
    pub const fn codeword_llrs(version: u32, ec_level: QrEcLevel) -> Self {
        Self::new(
            version,
            ec_level,
            0,
            QrInputKind::CodewordLlrs,
            Rs1bSoftMode::GmdChase,
        )
    }

    /// Self-describing QR Model 2 module-grid configuration (`version = 0` inferred from grid
    /// dimension and soft-verified against `BCH(18,6)` for `V >= 7`, plus `BOBCAT_QR_FLAG_AUTO_FORMAT`
    /// soft-ML recovery of `(ec_level, mask_pattern)` from dual `BCH(15,5)` format strips).
    pub const fn auto_grid() -> Self {
        Self(sys::bobcat_qr_model2_params_t {
            version: 0,
            ec_level: 0,
            mask_pattern: 0,
            input_kind: QrInputKind::GridLlrs as u32,
            soft_mode: Rs1bSoftMode::GmdChase as u32,
            flags: sys::BOBCAT_QR_FLAG_AUTO_FORMAT,
        })
    }

    pub const fn with_flags(mut self, flags: u32) -> Self {
        self.0.flags = flags;
        self
    }

    pub const fn as_raw(&self) -> &sys::bobcat_qr_model2_params_t {
        &self.0
    }
}

/// ISO/IEC 18004 Table 9 + Table E.1 geometry for a QR Model 2 `(version, ec_level)` configuration.
#[repr(transparent)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct QrModel2Geometry(sys::bobcat_qr_model2_geometry_t);

impl QrModel2Geometry {
    pub const fn dimension(&self) -> u32 { self.0.dimension }
    pub const fn total_blocks(&self) -> u32 { self.0.total_blocks }
    pub const fn group1_blocks(&self) -> u32 { self.0.group1_blocks }
    pub const fn group2_blocks(&self) -> u32 { self.0.group2_blocks }
    pub const fn group1_n(&self) -> u32 { self.0.group1_n }
    pub const fn group1_k(&self) -> u32 { self.0.group1_k }
    pub const fn group2_n(&self) -> u32 { self.0.group2_n }
    pub const fn group2_k(&self) -> u32 { self.0.group2_k }
    pub const fn parity_bytes(&self) -> u32 { self.0.parity_bytes }
    pub const fn remainder_bits(&self) -> u32 { self.0.remainder_bits }
    pub const fn total_codewords(&self) -> usize { self.0.total_codewords }
    pub const fn data_bytes(&self) -> usize { self.0.data_bytes }
    pub const fn expected_llr_count(&self) -> usize { self.0.expected_llr_count }
    pub const fn workspace_bytes(&self) -> usize { self.0.workspace_bytes }
}

/// Queries exact ISO/IEC 18004 QR Model 2 geometry and workspace requirements (`Versions 1..=40`).
pub fn qr_model2_geometry(params: &QrModel2Params) -> Result<QrModel2Geometry> {
    let mut geom = QrModel2Geometry::default();
    check(unsafe { sys::bobcat_qr_model2_geometry(params.as_raw(), &mut geom.0) })?;
    Ok(geom)
}

impl Context {
    /// Encodes a Rectangular eBCH Turbo Product Code frame (`128x128` or `256x256`, optional `CRC-32C`).
    pub fn tpc_encode(
        &self,
        params: &TpcParams,
        data: &[u8],
        ws: &mut Workspace,
        codeword: &mut [u8],
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_tpc_encode(
                &self.0,
                params.as_raw(),
                ro_slice(data),
                ws.as_rw(),
                rw_slice(codeword),
            )
        })
    }

    /// Iterative bounded-distance row/column hard ping-pong TPC decode.
    pub fn tpc_decode(
        &self,
        params: &TpcParams,
        received: &[u8],
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut HardResult,
    ) -> Result<()> {
        ws.invalidate_diag();
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_tpc_decode(
                &self.0,
                params.as_raw(),
                ro_slice(received),
                rw_ws,
                rw_slice(data),
                &mut report.0,
            )
        };
        ws.record_hard_status(st)
    }

    /// Verified Chase-Pyndiah turbo soft-decision TPC decode with 2D `d_min = 36` analytic VTC gate.
    pub fn tpc_decode_soft(
        &self,
        params: &TpcParams,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        data: &mut [u8],
        report: &mut SoftResult,
    ) -> Result<()> {
        ws.invalidate_diag();
        let raw_rx = rx.to_raw();
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_tpc_decode_soft(
                &self.0,
                params.as_raw(),
                &raw_rx,
                rw_ws,
                rw_slice(data),
                &mut report.0,
            )
        };
        ws.record_soft_status(st)
    }

    /// Encodes a QR Model 2 payload into either an interleaved codeword stream or a full masked module grid.
    pub fn qr_model2_encode(
        &self,
        params: &QrModel2Params,
        data: &[u8],
        ws: &mut Workspace,
        output: &mut [u8],
    ) -> Result<()> {
        check(unsafe {
            sys::bobcat_qr_model2_encode(
                &self.0,
                params.as_raw(),
                ro_slice(data),
                ws.as_rw(),
                rw_slice(output),
            )
        })
    }

    /// Verified soft-decision QR Model 2 multi-block RS decode (`looks >= total_blocks`, atomic 2-phase commit).
    pub fn qr_model2_decode_soft(
        &self,
        params: &QrModel2Params,
        rx: &Rx<'_>,
        ws: &mut Workspace,
        data: &mut [u8],
        aggregate_report: &mut SoftResult,
    ) -> Result<()> {
        ws.invalidate_diag();
        let raw_rx = rx.to_raw();
        let rw_ws = ws.as_rw();
        let st = unsafe {
            sys::bobcat_qr_model2_decode_soft(
                &self.0,
                params.as_raw(),
                &raw_rx,
                rw_ws,
                rw_slice(data),
                &mut aggregate_report.0,
            )
        };
        ws.record_soft_status(st)
    }
}

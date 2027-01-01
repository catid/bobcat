#!/usr/bin/env python3
"""Strict Per-TU 7-ISA Isolation, GFNI, ARM64 v8.0 NEON, .su Stack Ceiling,
-fno-lto, Hooks-OFF, Zero-Alloc, Linked-ELF & Dual-Library BOBCAT_2.0 ABI Auditor."""

from __future__ import annotations

import argparse
import json
import re
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any, Dict, FrozenSet, Iterable, List, Optional, Sequence, Set, Tuple

# ============================================================================
# 1. Frozen Dual-Library BOBCAT_2.0 FEC (26) and Soft Decision (67) C99 ABI Manifests
# ============================================================================

EXPECTED_ELF_VERSION_NODE = "BOBCAT_2.0"
EXPECTED_DEFAULT_VERSION_SUFFIX = f"@@{EXPECTED_ELF_VERSION_NODE}"

FROZEN_BOBCAT_FEC_EXPORTS: FrozenSet[str] = frozenset({
    "bobcat_abi_version",
    "bobcat_boxplus_q4_array",
    "bobcat_boxplus_q4_i8",
    "bobcat_combine_xor_q4",
    "bobcat_decode_hard",
    "bobcat_decode_soft",
    "bobcat_detected_isa",
    "bobcat_encode",
    "bobcat_wire_fingerprint",
    "bobcat_plan_bytes",
    "bobcat_fec_plan_init",
    "bobcat_encode_with_plan",
    "bobcat_decode_soft_with_plan",
    "bobcat_decode_soft_q8",
    "bobcat_decode_soft_q8_with_plan",
    "bobcat_plan_info",
    "bobcat_glare_filter_q4",
    "bobcat_glare_filter_quads224_q4",
    "bobcat_isa_name",
    "bobcat_params_valid",
    "bobcat_scratch_bytes",
    "bobcat_sip40_open",
    "bobcat_sip40_seal",
    "bobcat_status_string",
    "bobcat_version_string",
    "bobcat_workspace_alignment",
})

FROZEN_BOBCAT_SOFT_DECISION_EXPORTS: FrozenSet[str] = frozenset({
    "bobcat_adsb_decode",
    "bobcat_adsb_encode",
    "bobcat_adsb_workspace_bytes",
    "bobcat_ble_decode",
    "bobcat_ble_encode",
    "bobcat_ble_workspace_bytes",
    "bobcat_context_init_abi",
    "bobcat_golay_short_decode",
    "bobcat_golay_short_decode_soft",
    "bobcat_golay_short_encode",
    "bobcat_golay_short_workspace_bytes",
    "bobcat_ldpc_hf_decode",
    "bobcat_ldpc_hf_encode",
    "bobcat_ldpc_hf_workspace_bytes",
    "bobcat_llr_accumulate",
    "bobcat_llr_finalize_i8",
    "bobcat_mlse_decode",
    "bobcat_mlse_workspace_bytes",
    "bobcat_osd_decode",
    "bobcat_osd_encode",
    "bobcat_osd_workspace_bytes",
    "bobcat_plan_decode",
    "bobcat_plan_decode_soft",
    "bobcat_plan_encode",
    "bobcat_plan_geometry",
    "bobcat_plan_init",
    "bobcat_plan_storage_bytes",
    "bobcat_qr_model2_decode_soft",
    "bobcat_qr_model2_encode",
    "bobcat_qr_model2_geometry",
    "bobcat_quantize",
    "bobcat_rfid_decode",
    "bobcat_rfid_encode",
    "bobcat_rfid_workspace_bytes",
    "bobcat_rs1b_decode",
    "bobcat_rs1b_decode_soft",
    "bobcat_rs1b_encode",
    "bobcat_rs1b_workspace_bytes",
    "bobcat_sd_abi_version",
    "bobcat_sd_detected_isa",
    "bobcat_sd_isa_name",
    "bobcat_sd_status_string",
    "bobcat_sd_version_string",
    "bobcat_sd_workspace_alignment",
    "bobcat_short_decode_batch",
    "bobcat_tpc_decode",
    "bobcat_tpc_decode_soft",
    "bobcat_tpc_encode",
    "bobcat_tpc_workspace_bytes",
    "bobcat_vara_hf_ack",
    "bobcat_vara_hf_combine",
    "bobcat_vara_hf_control_decode",
    "bobcat_vara_hf_control_encode",
    "bobcat_vara_hf_decode",
    "bobcat_vara_hf_encode",
    "bobcat_vara_hf_init",
    "bobcat_vara_hf_qrn",
    "bobcat_vara_hf_state_bytes",
    "bobcat_vara_hf_workspace_bytes",
    "bobcat_verify",
    "bobcat_verify_policy_init",
    "bobcat_verify_workspace_bytes",
    "bobcat_viterbi_wava_decode",
    "bobcat_viterbi_wava_encode",
    "bobcat_viterbi_wava_workspace_bytes",
    "bobcat_workspace_hard_diag",
    "bobcat_workspace_soft_diag",
})

if len(FROZEN_BOBCAT_FEC_EXPORTS) != 26:
    raise RuntimeError(f"Corrupted FROZEN_BOBCAT_FEC_EXPORTS count: {len(FROZEN_BOBCAT_FEC_EXPORTS)}")
if len(FROZEN_BOBCAT_SOFT_DECISION_EXPORTS) != 67:
    raise RuntimeError(f"Corrupted FROZEN_BOBCAT_SOFT_DECISION_EXPORTS count: {len(FROZEN_BOBCAT_SOFT_DECISION_EXPORTS)}")
if FROZEN_BOBCAT_FEC_EXPORTS & FROZEN_BOBCAT_SOFT_DECISION_EXPORTS:
    raise RuntimeError("Bit-FEC and Soft Decision symbol sets overlap!")

# ============================================================================
# 2. Per-ISA Disassembly Patterns (x86-64, ARM64 v8.0 & PMULL, WASM SIMD128)
# ============================================================================

# Standalone AVX-512 opmask instructions (forbidden in AVX2_GFNI, AVX2, SSSE3, SCALAR, BASELINE)
FORBIDDEN_AVX512_OPMASK_MNEM = re.compile(
    r"^(?:kmov[bwdq]|kandn?[bwdq]|kor[bwdq]|kxor[bwdq]|kxnor[bwdq]|knot[bwdq]|"
    r"kshift[lr][bwdq]|kadd[bwdq]|ktest[bwdq]|kortest[bwdq]|kunpck(?:bw|wd|dq))$"
)

# AVX-512VL / EVEX-exclusive mnemonics that can run unmasked on %xmm/%ymm without %zmm or {%k}
FORBIDDEN_AVX512VL_MNEM = re.compile(
    r"^(?:vpternlog[dq]|vpxor[dq]|vpandn?[dq]|vpor[dq]|"
    r"vmovdqa(?:32|64)|vmovdqu(?:8|16|32|64)|"
    r"vprolv?[dq]|vprorv?[dq]|valign[dq]|vdbpsadbw|"
    r"vpermb|vperm[ti]2[bwdq]|vperm[ti]2p[sd]|vpmultishiftqb|vpshufbitqmb|"
    r"vpcompress[bwdq]|vpexpand[bwdq]|vpconflict[dq]|vplzcnt[dq]|vpopcnt[bwdq]|"
    r"vpshldv?[wdq]|vpshrdv?[wdq]|"
    r"vpmov(?:s|us)?[qd][bw]|vpmov[bwdq]2m|vpmovm2[bwdq]|vpcmpu?[bwdq]|"
    r"vpbroadcastm(?:b2q|w2d)|vscatter[dq][a-z0-9]*)$"
)

# Baseline / scalar x86-64 (strict -mno-mmx -mno-sse -mno-sse2) forbids ALL MMX/SSE/SSE2/
# SSE3/SSSE3/SSE4/AVX/AVX2/AVX-512/GFNI/PCLMUL/AES/VAES/SHA/BMI/BMI2/POPCNT/LZCNT/TZCNT/MOVBE/ADX/opmasks
FORBIDDEN_BASELINE_MNEMONIC_X86 = re.compile(
    r"^(?:v[a-z0-9]+|gf2p8[a-z0-9]*|pclmul[a-z0-9]*|aes[a-z0-9]*|sha(?:1|256|512)[a-z0-9]*|"
    r"pshufb|palignr|pabs[bwd]|pmaddubsw|phadd[wd]|phaddsw|phsub[wd]|phsubsw|psign[bwd]|pmulhrsw|"
    r"lddqu|movddup|movshdup|movsldup|addsubp[sd]|haddp[sd]|hsubp[sd]|"
    r"pinsr[bdq]|pextr[bdq]|pblend[a-z0-9]*|blendv?p[sd]|ptest|pmuldq|pmulld|"
    r"pmin(?:s[bd]|u[wd])|pmax(?:s[bd]|u[wd])|movntdqa|pcmp[ie]str[im]|"
    r"insertps|extractps|dpps|dppd|mpsadbw|phminposuw|round[ps][sd]|pcmpeqq|pcmpgtq|"
    r"pmovsxb[wdq]|pmovsxw[dq]|pmovsxdq|pmovzxb[wdq]|pmovzxw[dq]|pmovzxdq|packusdw|"
    r"popcnt[wlq]?|tzcnt[wlq]?|lzcnt[wlq]?|crc32[bwlq]?|movbe[wlq]?|"
    r"adcx[lq]?|adox[lq]?|mulx[lq]?|rorx[lq]?|sarx[lq]?|shlx[lq]?|shrx[lq]?|"
    r"bextr[lq]?|blsi[lq]?|blsmsk[lq]?|blsr[lq]?|andn[lq]?|pdep[lq]?|pext[lq]?|"
    r"kmov[bwdq]|kandn?[bwdq]|kor[bwdq]|kxor[bwdq]|kxnor[bwdq]|knot[bwdq]|"
    r"kshift[lr][bwdq]|kadd[bwdq]|ktest[bwdq]|kortest[bwdq]|kunpck(?:bw|wd|dq))$"
)

# Forbidden in SSSE3 (allows SSSE3 + 128-bit pclmulqdq; forbids SSE4/AES/SHA/BMI/POPCNT/LZCNT/TZCNT/AVX/GFNI/opmasks)
FORBIDDEN_SSSE3_EXTRA_MNEM = re.compile(
    r"^(?:v[a-z0-9]+|gf2p8[a-z0-9]*|pclmul[a-z0-9]*|aes[a-z0-9]*|sha(?:1|256|512)[a-z0-9]*|"
    r"pinsr[bdq]|pextr[bdq]|pblend[a-z0-9]*|blendv?p[sd]|ptest|pmuldq|pmulld|"
    r"pmin(?:s[bd]|u[wd])|pmax(?:s[bd]|u[wd])|movntdqa|pcmp[ie]str[im]|"
    r"insertps|extractps|dpps|dppd|mpsadbw|phminposuw|round[ps][sd]|pcmpeqq|pcmpgtq|"
    r"pmovsxb[wdq]|pmovsxw[dq]|pmovsxdq|pmovzxb[wdq]|pmovzxw[dq]|pmovzxdq|packusdw|"
    r"popcnt[wlq]?|tzcnt[wlq]?|lzcnt[wlq]?|crc32[bwlq]?|movbe[wlq]?|"
    r"adcx[lq]?|adox[lq]?|mulx[lq]?|rorx[lq]?|sarx[lq]?|shlx[lq]?|shrx[lq]?|"
    r"bextr[lq]?|blsi[lq]?|blsmsk[lq]?|blsr[lq]?|andn[lq]?|pdep[lq]?|pext[lq]?|"
    r"kmov[bwdq]|kandn?[bwdq]|kor[bwdq]|kxor[bwdq]|kxnor[bwdq]|knot[bwdq]|"
    r"kshift[lr][bwdq]|kadd[bwdq]|ktest[bwdq]|kortest[bwdq]|kunpck(?:bw|wd|dq))$"
)

FORBIDDEN_GFNI_MNEMONIC = re.compile(r"^v?gf2p8[a-z0-9]*$")
# Pure-binary Bobcat uses ONLY vgf2p8affineqb (for H_AS 8x8 GF(2) bit-panels) — ZERO GF(2^8) mul/inv!
FORBIDDEN_GF8_GFNI_MNEMONIC = re.compile(r"^v?gf2p8(?:mulb|affineinvqb)$")
FORBIDDEN_AES_ANY_MNEM = re.compile(r"^v?aes[a-z0-9]*$")
FORBIDDEN_FMA_MNEM = re.compile(r"^vfn?m(?:add|sub)(?:add|sub)?(?:132|213|231)?[ps][sd]$")
FORBIDDEN_F16C_MNEM = re.compile(r"^vcvt(?:ph2ps|ps2ph)$")
FORBIDDEN_VNNI_MNEM = re.compile(r"^vpdp(?:busd|wssd|buud|bsud|bstd|wuud|wsud|wstd)s?$")
FORBIDDEN_SHA_MNEM = re.compile(r"^v?sha(?:1|256|512)[a-z0-9]*$")
X86_XMM_OR_MM_REG_RE = re.compile(r"%(?:xmm[0-9]+|mm[0-7])\b")
FORBIDDEN_VAES_256_512_RE = re.compile(r"^vaes[a-z0-9]*\s+.*%(ymm|zmm)")
FORBIDDEN_VPCLMUL_256_512_RE = re.compile(r"^vpclmul[a-z0-9]*\s+.*%(ymm|zmm)")
FORBIDDEN_VPCLMUL_512_RE = re.compile(r"^vpclmul[a-z0-9]*\s+.*%zmm")
FORBIDDEN_VAES_512_RE = re.compile(r"^vaes[a-z0-9]*\s+.*%zmm")

# Post-IceLake / post-Zen4 AVX-512 extensions forbidden even inside avx512_gfni
FORBIDDEN_POST_ICELAKE_AVX512 = re.compile(
    r"^(?:vp2intersect[qd]|vcvtne[a-z0-9]*|vdpbf16ps|vbcstne[a-z0-9]*|vpmadd52[hl]uq|"
    r"vexp2p[sd]|vrcp28[ps][sd]|vrsqrt28[ps][sd]|"
    r"vpermb|vperm[ti]2b|vpmultishiftqb|vpshufbitqmb|vpcompress[bw]|vpexpand[bw]|"
    r"vpshld[wdq]?|vpshrd[wdq]?|vpshldv[wdq]|vpshrdv[wdq]|vpopcnt[bwdq]|"
    r"v4fmadd[ps]s|v4fnmadd[ps]s|vp4dpwssd(?:s)?)$"
)
# AVX-512CD instructions (allowed ONLY when -mavx512cd is explicitly configured)
AVX512CD_MNEM = re.compile(r"^(?:vplzcnt[dq]|vpconflict[dq])$")

# ARM64 non-v8.0 mnemonics forbidden on ALL ARM64 TUs (even neon_sha3)
FORBIDDEN_ARM_COMMON_MNEMONIC = re.compile(
    r"^(?:"
    r"sha1[a-z0-9]*|sha256[a-z0-9]*|"
    r"sha512[a-z0-9]*|sm3[a-z0-9]*|sm4[a-z0-9]*|crc32[a-z0-9]*|"
    r"ldapr[bh]?|ldapur(?:s?[bh]|sw)?|stlur[bh]?|"
    r"sqrdmlah|sqrdmlsh|fjcvtzs|fcmla|fcadd|fmlal2?|fmlsl2?|"
    r"cfinv|rmif|setf8|setf16|axflag|xaflag|"
    r"usdot|sudot|bfdot|bfmmla|bfmlal[bt]|bfcvtn?2?|smmla|ummla|usmmla|"
    r"(?:ld|st)(?:add|clr|eor|set|smax|smin|umax|umin)[a-z]*|swp[a-z]*|cas[a-z]*|"
    r"whilel[teos]|whilewr|whilerw|ptrue|pfalse|"
    r"cnt[bhwdp]|inc[bhwdp]|dec[bhwdp]|sqinc[bhwdp]|uqinc[bhwdp]|sqdec[bhwdp]|uqdec[bhwdp]|"
    r"rdvl|addvl|addpl|rdsvl|addsvl|rdspl|addspl|smstart|smstop|ctermeq|ctermne|"
    r"frint32[xz]|frint64[xz]|wfet|wfit|sb|ld64b|st64b|st64bv0?|cpyfp[a-z]*|cpyp[a-z]*|setgp[a-z]*"
    r")$"
)
# ARM64 AES crypto instructions (forbidden on baseline ARMv8.0-A; permitted on runtime-gated neon_pmull/dotprod/sha3)
ARM_AES_CRYPTO_MNEMONIC = re.compile(r"^(?:aese|aesd|aesmc|aesimc)$")
# ARM64 DotProd instructions (permitted strictly on runtime-gated neon_dotprod & neon_sha3)
ARM_DOTPROD_MNEMONIC = re.compile(r"^(?:sdot|udot)$")
# ARM64 FEAT_SHA3 instructions (permitted strictly on runtime-gated neon_sha3)
ARM_SHA3_MNEMONIC = re.compile(r"^(?:eor3|bcax|rax1|xar)$")

ARM_FP16_MNEM_RE = re.compile(
    r"^(?:"
    r"f(?:mov|add|sub|mul|mla|mls|mulx|nmul|madd|msub|nmadd|nmsub|div|abs|neg|sqrt|abd|"
    r"max(?:nm)?(?:p|v)?|min(?:nm)?(?:p|v)?|addp|recp[esx]|rsqrt[es]|"
    r"cmp|cmpe|ccmp|ccmpe|csel|cmeq|cmge|cmgt|cmle|cmlt|acge|acgt|"
    r"rint[aimnpxz]|cvt[amnpsz][su])|"
    r"[su]cvtf"
    r")$"
)
ARM_FP16_OPERAND_RE = re.compile(r"(?:\.(?:4|8)?h\b|\bh(?:[0-9]|[12][0-9]|3[01])\b)")
FORBIDDEN_ARM_SVE_REG_RE = re.compile(
    r"\b(?:z(?:[0-9]|[12][0-9]|3[01])(?:\.[bhsdq])?|p(?:[0-9]|1[0-5])(?:/[mz])?|za(?:\d+)?|zt0|ffr)\b"
)
# 128-bit NEON Q-register stack spills (str/stp/stnp/stur/ldr/ldp/ldnp/ldur q* or st/ld[1-4][.fmt] {v*} on sp/x29/fp)
ARM_Q_STACK_SPILL_RE = re.compile(
    r"^(?:(?:str|stp|stnp|stur|ldr|ldp|ldnp|ldur)\s+q[0-9]+\b|"
    r"(?:st|ld)[1-4](?:\.[0-9]*[bhsdq])?\s+\{\s*v[0-9]+).*\[(?:sp|x29|fp)\b"
)
# Any NEON/FP vector register operand (forbidden on -mgeneral-regs-only ARM64 baseline/scalar TUs)
ARM_SIMD_FP_REG_RE = re.compile(
    r"(?<![0-9a-zA-Z_.#<])[vqdsbh](?:[0-9]|[12][0-9]|3[01])(?:\.(?:16b|8b|8h|4h|4s|2s|2d|1d|1q|[bhsd]))?(?![0-9a-zA-Z_])"
)

# WASM SIMD128 integer vector opcodes & forbidden WASM floating-point opcodes
WASM_SIMD128_OP_RE = re.compile(
    r"^(?:v128\.|i8x16\.|i16x8\.|i32x4\.|i64x2\.|u8x16\.|u16x8\.|u32x4\.|u64x2\.|f32x4\.|f64x2\.)[a-z0-9_]+$"
)
# Note: WebAssembly Core 1.0 opcode 0x1B is untyped polymorphic `select`, which llvm-objdump-20
# disassembles via its tablegen alias `f32.select` even for pure i32/i64 code.
FORBIDDEN_WASM_FLOAT_OP_RE = re.compile(
    r"^(?!f32\.select$)(?:f32\.|f64\.|f32x4\.|f64x2\.)[a-z0-9_]+$"
    r"|^(?:i32|i64|u32|u64|i32x4|u32x4)\.(?:trunc|convert|demote|promote|reinterpret)[a-z0-9_]*f(?:32|64)[a-z0-9_]*$"
)
WASM_RELAXED_SIMD_OP_RE = re.compile(
    r"^(?:v128\.|i8x16\.|i16x8\.|i32x4\.|i64x2\.|u8x16\.|u16x8\.|u32x4\.|u64x2\.)relaxed_[a-z0-9_]+$"
)

ZMM_MOVE_MNEM_RE = re.compile(r"^vmov(?:dqa(?:32|64)|dqu(?:8|16|32|64)|ap[sd]|up[sd]|ntdq[a]?)\b")
ZMM_SUBVEC_MEM_MNEM_RE = re.compile(
    r"^(?:vpbroadcast|vbroadcast[isf](?:32x[24]|64x2)|vpmov[sz]x|vmovddup|vinsert|vextract)"
)
RSP_STACK_OPERAND_RE = re.compile(r"\([^)]*%rsp[^)]*\)")
RBP_STACK_OPERAND_RE = re.compile(r"\([^)]*%rbp[^)]*\)")
FIXED_RSP_SLOT_RE = re.compile(r"(?:^|[,\s])(-?(?:0x[0-9a-fA-F]+|\d+))?\(\s*%rsp\s*\)")
FIXED_RBP_SLOT_RE = re.compile(r"(?:^|[,\s])(-?(?:0x[0-9a-fA-F]+|\d+))?\(\s*%rbp\s*\)")
FIXED_NEG_RBP_SLOT_RE = re.compile(r"(?:^|[,\s])(-(?:0x[0-9a-fA-F]+|\d+))\(\s*%rbp\s*\)")
REDZONE_RSP_SLOT_RE = re.compile(r"(?:^|[,\s])-(?:0x[0-9a-fA-F]+|\d+)\(\s*%rsp\s*\)")
AVX512_OPMASK_RE = re.compile(r"(?:\{%k[0-7]\}|\{z\}|\{1to\d+\}|\{(?:rn|rd|ru|rz)?-?sae\})")

# Greedy <(.+)> so C++ demangled templates never truncate!
X86_SYM_HDR_RE = re.compile(r"^(?:[0-9a-fA-F]+\s+)?<(.+)>:\s*$")
X86_SEC_HDR_RE = re.compile(r"^Disassembly of section\s+([^\s:]+):\s*$")
X86_INSN_GNU_RE = re.compile(r"^\s*([0-9a-fA-F]+):\t([0-9a-fA-F]{2}(?:\s+[0-9a-fA-F]{2})*)\s*\t(.*)$")
X86_INSN_LLVM_RE = re.compile(r"^\s*([0-9a-fA-F]+):\s+([0-9a-fA-F]{2}(?:\s+[0-9a-fA-F]{2})*)\s*\t(.*)$")
X86_BRANCH_TARGET_RE = re.compile(r"^j[a-z0-9]+\s+(?:0x)?([0-9a-fA-F]+)(?:\s+<|$)")
X86_CALL_TARGET_RE = re.compile(r"^callq?\s+(?:0x)?[0-9a-fA-F]+\s+<(.+)>(?:\s|$)")

# Hooks-OFF forbidden test/fault-injection symbol pattern
HOOK_SYMBOL_RE = re.compile(r"\b(?:bobcat_test_hook|bobcat_inject_|bobcat_fault_hook|BOBCAT_TEST_HOOK|BOBCAT_ENABLE_TEST_HOOKS)", re.IGNORECASE)

# ELF dynamic symbol & GNU symbol version parsers (readelf --dyn-syms -W and readelf -V -W)
READELF_DYNSYM_RE = re.compile(
    r"^\s*(\d+):\s+[0-9a-fA-F]+\s+\d+\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s*(.*)$"
)
READELF_VERDEF_RE = re.compile(
    r"Rev:\s+\d+\s+Flags:\s+(\S+)\s+Index:\s+(\d+)\s+Cnt:\s+(\d+)\s+Name:\s+(\S+)"
)
READELF_VERSYM_ROW_RE = re.compile(r"^\s*([0-9a-fA-F]+):\s*(.*)$")
READELF_VERSYM_ENTRY_RE = re.compile(r"(\d+)(h?)\s*\(([^)]*)\)")

ALLOWED_CXA_UNDEF = frozenset({"__cxa_finalize", "__cxa_atexit"})
FORBIDDEN_SHARED_UNDEF_EXACT = frozenset({
    "__gxx_personality_v0",
    "__gxx_personality_sj0",
    "_Unwind_Resume",
    "malloc",
    "calloc",
    "realloc",
    "free",
    "aligned_alloc",
    "posix_memalign",
    "memalign",
    "valloc",
    "pvalloc",
    "mmap",
    "mmap64",
    "munmap",
    "mremap",
    "brk",
    "sbrk",
    "exp",
    "expf",
    "exp2",
    "exp2f",
    "log",
    "logf",
    "log2",
    "log2f",
    "pow",
    "powf",
})
FORBIDDEN_SHARED_UNDEF_PREFIXES = ("_Znw", "_Znam", "_Zdl", "_Zda", "_ZTI", "_ZTS", "_ZTV")
FORBIDDEN_SHARED_UNDEF_SUBSTRINGS = ("atomic_wait", "atomic_notify", "__cxa_guard")
IGNORED_LINKER_DATA_DYNSYMS = frozenset({"__bss_start", "_edata", "_end", "_fini", "_init"})
LINKER_DATA_READELF_TYPES = frozenset({"NOTYPE", "OBJECT"})

CRT_TEXT_SKIP_SYMS = frozenset({
    "_start",
    "deregister_tm_clones",
    "register_tm_clones",
    "__do_global_dtors_aux",
    "frame_dummy",
    "__libc_csu_init",
    "__libc_csu_fini",
})

SINGLE_CLONE_SUFFIX_RE = re.compile(
    r"(?:\.(?:cold|warm|unlikely|part|isra|constprop|clone|lto_priv|avx[0-9a-z_]*)(?:\.[0-9]+)*|\.[0-9]+)$"
)

# ============================================================================
# 3. Utility Helpers & Tier Classification
# ============================================================================

def pick_tool(*names: str) -> str:
    for n in names:
        p = shutil.which(n)
        if p:
            return p
    return names[-1]


def check_sve2_disassembly(label: str, asm: str, *, whole_object: bool) -> List[str]:
    """Restrict the optional leaf to its instruction set in objects and linked code."""
    allowed = set((
        "add adds and b b.eq b.ne b.lo b.cc b.hs b.cs b.hi b.le b.lt b.ge b.gt b.ls "
        "cbz cbnz cmp cmplt cset eor eor3 eorv fmov incb inch incd index ld1b ld1h "
        "ld1d ld1rqb ldp ldr ldrb ldrh lsl lsr mov movprfx neg nop orr orv ptest ptrue "
        "ret smin sqsub st1b st1d st2b stp str sub subs sxtb sxtw tbl tbnz tbz trn1 trn2 "
        "whilelo cntb cnth cntd addvl rdvl ubfx uxtb uxth decb sbfiz uzp2 zip1 zip2 bext "
    ).split())
    seen = set()
    for row in asm.splitlines():
        op = row.split()[0]
        if op not in allowed or re.search(r"\b(?:w?sp|fp|x29|za|zt0)\b", row):
            return [f"{label}: forbidden SVE2 leaf instruction or stack access: {row}"]
        seen.add(op)
    if not seen:
        return [f"{label}: no SVE2 leaf instructions decoded"]
    # The three entry points use different subsets of the operations.
    required = set("eor3 ret bext smin".split())
    if whole_object and not required <= seen:
        return [f"{label}: missing SVE2 operations {sorted(required - seen)}"]
    return []


def audit_sve2_leaf(obj: Path) -> List[str]:
    text = subprocess.check_output(["objdump", "-d", str(obj)], text=True)
    if "file format elf64-littleaarch64" not in text:
        return [f"{obj}: expected Linux AArch64 object"]
    _, asm, _ = parse_disassembly_text(text)
    return check_sve2_disassembly(str(obj), asm, whole_object=True)


def classify_tu_tier(tu_name: str) -> str:
    if tu_name in ("bobcat_sve2.cpp", "bobcat_sve2.cpp.o", "bobcat_sve2.cpp.obj"):
        return "SVE2"
    low = tu_name.lower()
    if "wasm_simd128" in low:
        return "WASM_SIMD128"
    if "neon_sha3" in low:
        return "NEON_SHA3"
    if "neon_dotprod" in low:
        return "NEON_DOTPROD"
    if "neon_pmull" in low or "pmull_aes" in low:
        return "NEON_PMULL"
    if "neon_v80" in low or "neon" in low:
        return "NEON_V80"
    if "avx512_gfni" in low:
        return "AVX512_GFNI"
    if "avx512" in low:
        return "AVX512"
    if "avx2_gfni" in low:
        return "AVX2_GFNI"
    if "avx2" in low:
        return "AVX2"
    if "ssse3" in low:
        return "SSSE3"
    if "kernels_scalar" in low or "_scalar." in low:
        return "SCALAR"
    return "BASELINE"


def normalize_clone_name(sym: str) -> str:
    cur = sym
    while True:
        nxt = SINGLE_CLONE_SUFFIX_RE.sub("", cur)
        if nxt == cur:
            return cur
        cur = nxt


def resolve_symbol_tier(
    sym: str,
    sym_to_tier: Dict[str, str],
    norm_to_tier: Dict[str, str],
    ambiguous_norms: Set[str],
    default_tier: str,
) -> str:
    cand = sym
    while True:
        tier = sym_to_tier.get(cand)
        if tier is not None:
            return tier
        ncand = normalize_clone_name(cand)
        if ncand in ambiguous_norms:
            return default_tier
        tier = norm_to_tier.get(ncand)
        if tier is not None:
            return tier
        stripped = SINGLE_CLONE_SUFFIX_RE.sub("", cand)
        if stripped == cand:
            return default_tier
        cand = stripped


def _expand_response_files(tokens: Sequence[str], base_dir: Path) -> Tuple[List[str], List[str]]:
    """Expand @response_file compiler arguments recursively."""
    out: List[str] = []
    errs: List[str] = []
    seen: Set[Path] = set()

    def _walk(toks: Sequence[str]) -> None:
        for tok in toks:
            if tok.startswith("@") and len(tok) > 1:
                rsp_p = Path(tok[1:])
                if not rsp_p.is_absolute():
                    rsp_p = (base_dir / rsp_p).resolve()
                if not rsp_p.is_file():
                    errs.append(f"Missing compiler response file '{tok}' (resolved: {rsp_p})")
                    continue
                if rsp_p in seen:
                    continue
                seen.add(rsp_p)
                _walk(shlex.split(rsp_p.read_text(encoding="utf-8")))
            else:
                out.append(tok)

    _walk(tokens)
    return out, errs


# ============================================================================
# 4. Disassembly Parsing & Per-TU ISA Checking
# ============================================================================

def parse_x86_disassembly_funcs(
    text: str,
) -> List[Tuple[str, List[Tuple[int, str, str, str, str, str]]]]:
    """Parse BOTH GNU objdump -d -C AND llvm-objdump -d -C x86 disassembly into
    per-function instruction tuples: (addr, mnem, code_no_comment, raw_code, orig_line, hex_bytes)."""
    funcs: List[Tuple[str, List[Tuple[int, str, str, str, str, str]]]] = []
    cur_fn: Optional[str] = None
    cur_ins: List[Tuple[int, str, str, str, str, str]] = []
    for raw in text.splitlines():
        ms = X86_SYM_HDR_RE.match(raw.strip())
        if ms and "\t" not in raw:
            if cur_fn is not None:
                funcs.append((cur_fn, cur_ins))
            cur_fn = ms.group(1)
            cur_ins = []
            continue
        mi = X86_INSN_GNU_RE.match(raw) or X86_INSN_LLVM_RE.match(raw)
        if mi and cur_fn is not None:
            addr = int(mi.group(1), 16)
            hex_bytes = mi.group(2).strip().lower()
            raw_code = mi.group(3).strip()
            code = re.split(r"\s*(?:#|//)\s*", raw_code, maxsplit=1)[0].strip()
            code = " ".join(code.split())
            mnem = code.split()[0].lower() if code else ""
            cur_ins.append((addr, mnem, code, raw_code, raw.strip(), hex_bytes))
    if cur_fn is not None:
        funcs.append((cur_fn, cur_ins))
    return funcs


def parse_disassembly_text(text: str) -> Tuple[List[str], str, Dict[str, List[str]]]:
    """Parse both 3-column GNU objdump and 4-column ELF/Mach-O llvm-objdump -d output."""
    mnemonics: List[str] = []
    operands_lines: List[str] = []
    fn_mnemonics: Dict[str, List[str]] = {}
    cur_fn = "<top>"
    fn_hdr_re = re.compile(r"^(?:[0-9a-fA-F]+\s+)?<?([A-Za-z0-9_$.:@~<>(), *&\[\]-]+)>?:\s*$")
    addr_line_re = re.compile(r"^\s*[0-9a-fA-F]+:")
    raw_bytes_re = re.compile(r"^(?:[0-9a-fA-F]{8}|[0-9a-fA-F]{2}(?:\s+[0-9a-fA-F]{2})*)$")

    for raw in text.splitlines():
        stripped = raw.strip()
        if not stripped or stripped.startswith("Disassembly of section"):
            continue
        if not addr_line_re.match(raw):
            m_hdr = fn_hdr_re.match(stripped)
            if m_hdr and "\t" not in raw:
                cur_fn = m_hdr.group(1).strip()
                fn_mnemonics.setdefault(cur_fn, [])
            continue
        if "\t" not in raw:
            continue
        parts = [p.strip() for p in raw.split("\t") if p.strip()]
        has_inline_bytes = not parts[0].endswith(":")
        idx = 1 if has_inline_bytes else (2 if (len(parts) >= 3 and raw_bytes_re.match(parts[1])) else 1)
        if idx >= len(parts):
            continue
        inst = " ".join(" ".join(parts[idx:]).split())
        inst_no_comment = re.split(r"\s+(?://|;)\s*", inst, maxsplit=1)[0].strip()
        if not inst_no_comment:
            continue
        first_tok = inst_no_comment.split()[0]
        first_low = first_tok.lower()
        if first_low in ("<unknown>", "(bad)") or first_low.startswith("."):
            base_mnem = first_low
            inst_clean = inst_no_comment
        else:
            inst_clean = re.sub(r"<[^>]*>", "", inst_no_comment).strip()
            if not inst_clean:
                continue
            toks = inst_clean.split()
            raw_mnem = toks[0]
            base_mnem = raw_mnem.split(".")[0]
        mnemonics.append(base_mnem)
        operands_lines.append(inst_clean)
        fn_mnemonics.setdefault(cur_fn, []).append(base_mnem)
    return mnemonics, "\n".join(operands_lines), fn_mnemonics


def _classify_zmm_fixed_stack_op(
    mnem: str,
    code: str,
    has_rbp_frame: bool,
    *,
    allow_nonneg_rbp: bool = False,
) -> Optional[Tuple[str, bool, bool, bool]]:
    """Classify a full-64-byte %zmm fixed stack-slot instruction.
    Returns (slot_key, is_move, is_store, is_redzone) or None if not a 64B stack-slot op.
    Excludes narrow scalar/sub-vector broadcasts & zero/sign-extending sub-vector loads."""
    if "%zmm" not in code or "{1to" in code or ZMM_SUBVEC_MEM_MNEM_RE.match(mnem):
        return None
    slot_key: Optional[str] = None
    m_rsp = FIXED_RSP_SLOT_RE.search(code)
    if m_rsp:
        disp_s = m_rsp.group(1) or "0"
        slot_key = f"rsp:{int(disp_s, 0)}"
    elif has_rbp_frame:
        m_rbp = (FIXED_RBP_SLOT_RE if allow_nonneg_rbp else FIXED_NEG_RBP_SLOT_RE).search(code)
        if m_rbp:
            disp_s = m_rbp.group(1) or "0"
            slot_key = f"rbp:{int(disp_s, 0)}"
    if slot_key is None:
        return None
    is_move = bool(ZMM_MOVE_MNEM_RE.match(mnem))
    is_store = is_move and bool(re.search(r",\s*-?(?:0x[0-9a-fA-F]+|\d+)?\(\s*%(?:rsp|rbp)\s*\)\s*$", code))
    is_redzone = bool(REDZONE_RSP_SLOT_RE.search(code))
    return (slot_key, is_move, is_store, is_redzone)


def scan_avx512_hot_loop_zmm_spills(
    func_insns: Sequence[Tuple[str, Sequence[Tuple[int, str, str, str, str, str]]]],
) -> List[Tuple[str, str]]:
    """Detect 64-byte %zmm stack spills/reloads (%rsp and frame-pointer %rbp) BOTH:
      1. Inside all natural backward-branch SIMD/call-bearing loops, both innermost and enclosing (0 tolerance for %zmm vmov*
         stack moves OR fused EVEX stack-slot memory operands like `vpaddw 0x40(%rsp), %zmm1, %zmm2`), AND
      2. Across whole AVX-512 functions (catching manually macro-unrolled straight-line kernel blocks):
         flags any redzone `-(%rsp)` %zmm access, any fused non-move EVEX fixed stack-slot reload,
         or > 2 spilled/reloaded 64B stack slots (> 2 64B reloads or > 2 `-(%rbp)` frame spill slots)."""
    spills: List[Tuple[str, str]] = []
    for fn_name, insns in func_insns:
        if not insns:
            continue
        has_rbp_frame = any(
            bool(re.match(r"^(?:movq?\s+%rsp\s*,\s*%rbp|leaq?\s+[^,]*\(%rsp\)[^,]*,\s*%rbp)$", ins[2]))
            for ins in insns[:32]
        )
        seen_addrs: Set[int] = set()
        fn_lo = insns[0][0]
        fn_hi = insns[-1][0]
        addr_set = {ins[0] for ins in insns}

        # 1. Natural backward-branch loop scan across innermost and enclosing loops (0 tolerance for vmov* or fused EVEX %zmm stack ops)
        loops: List[Tuple[int, int]] = []
        for ins in insns:
            addr, mnem, _code, raw_code = ins[0], ins[1], ins[2], ins[3]
            if not mnem.startswith("j"):
                continue
            mb = X86_BRANCH_TARGET_RE.match(raw_code)
            if not mb:
                continue
            tgt = int(mb.group(1), 16)
            if fn_lo <= tgt <= addr <= fn_hi and tgt in addr_set:
                loops.append((tgt, addr))

        if loops:
            max_hi_by_hdr: Dict[int, int] = {}
            for lo, hi in loops:
                if lo not in max_hi_by_hdr or hi > max_hi_by_hdr[lo]:
                    max_hi_by_hdr[lo] = hi
            natural_loops = sorted(max_hi_by_hdr.items())
            for lo, hi in natural_loops:
                body = [ins for ins in insns if lo <= ins[0] <= hi]
                has_call = any(ins[1] in ("call", "callq") for ins in body)
                zmm_compute_ops = sum(
                    1 for ins in body if ("%zmm" in ins[2] and not ZMM_MOVE_MNEM_RE.match(ins[1]))
                )
                loop_stack_hits = [
                    ins for ins in body
                    if _classify_zmm_fixed_stack_op(ins[1], ins[2], has_rbp_frame, allow_nonneg_rbp=True) is not None
                ]
                if zmm_compute_ops < 1 and not (has_call and len(loop_stack_hits) > 0):
                    continue
                for ins in loop_stack_hits:
                    addr, orig = ins[0], ins[4]
                    if addr not in seen_addrs:
                        seen_addrs.add(addr)
                        spills.append((fn_name, orig))

        # 2. Whole-function scan (catches straight-line macro-unrolled ZMM register spills,
        # redzone %zmm spills, and fused EVEX stack-slot arithmetic/shuffle reloads)
        fn_hits: List[Tuple[int, str, str, bool, bool, bool]] = []
        stored_slots: Set[str] = set()
        loaded_slots: Set[str] = set()
        neg_rbp_slots: Set[str] = set()
        n_loads = 0
        has_redzone_or_fused = False

        for ins in insns:
            addr, mnem, code, _raw_code, orig = ins[0], ins[1], ins[2], ins[3], ins[4]
            cls = _classify_zmm_fixed_stack_op(mnem, code, has_rbp_frame, allow_nonneg_rbp=False)
            if cls is None:
                continue
            slot_key, is_move, is_store, is_redzone = cls
            fn_hits.append((addr, orig, slot_key, is_move, is_store, is_redzone))
            if slot_key.startswith("rbp:"):
                neg_rbp_slots.add(slot_key)
            if is_redzone or not is_move:
                has_redzone_or_fused = True
            if is_store:
                stored_slots.add(slot_key)
            else:
                loaded_slots.add(slot_key)
                n_loads += 1

        reloaded_slots = stored_slots & loaded_slots
        whole_fn_spill = (
            has_redzone_or_fused
            or len(reloaded_slots) > 2
            or n_loads > 2
            or len(neg_rbp_slots) > 2
        )
        if whole_fn_spill:
            for addr, orig, slot_key, is_move, _is_store, is_redzone in fn_hits:
                if addr in seen_addrs:
                    continue
                if (
                    is_redzone
                    or not is_move
                    or slot_key in reloaded_slots
                    or slot_key.startswith("rbp:")
                    or n_loads > 2
                ):
                    seen_addrs.add(addr)
                    spills.append((fn_name, orig))

    return spills


def audit_pure_binary_gfni(label: str, fn_mnemonics: Dict[str, List[str]]) -> List[str]:
    """Pure-binary Bobcat forbids GF(2^8) mul/inv GFNI instructions (only vgf2p8affineqb allowed)."""
    errors: List[str] = []
    for fn, mnems in fn_mnemonics.items():
        bad = next((m for m in mnems if FORBIDDEN_GF8_GFNI_MNEMONIC.match(m)), None)
        if bad:
            errors.append(f"{label}:{fn}: forbidden GF(2^8) GFNI instruction '{bad}' in pure-binary Bobcat")
    return errors


def check_x86_single_insn(
    tier: str,
    mnem: str,
    code: str,
    hex_bytes: str,
    *,
    is_x86_64: bool = True,
    allow_avx2_aesni: bool = False,
    allow_avx512_aesni: bool = False,
    allow_avx512_vpclmul: bool = False,
    allow_avx512_cd: bool = False,
    allow_fma: bool = False,
    allow_avx512_vnni: bool = False,
) -> Optional[str]:
    """Check one x86 instruction against its assigned ISA tier."""
    ml = mnem.lower()
    if ml in ("(bad)", "<unknown>", ".byte"):
        return f"invalid/undefined x86 instruction '{mnem}'"

    hb = hex_bytes.split()
    has_evex = is_x86_64 and bool(hb) and hb[0] == "62"
    has_vex = is_x86_64 and bool(hb) and hb[0] in ("c4", "c5")

    if tier in ("AVX512_GFNI", "AVX512", "AVX2_GFNI", "AVX2", "SSSE3"):
        if re.match(r"^(?:v?aes[a-z0-9]*|v?pclmul[a-z0-9]*|popcnt[wlq]?|tzcnt[wlq]?|lzcnt[wlq]?|crc32[bwlq]?|movbe[wlq]?|adcx[lq]?|adox[lq]?|mulx[lq]?|rorx[lq]?|sarx[lq]?|shlx[lq]?|shrx[lq]?|bextr[lq]?|blsi[lq]?|blsmsk[lq]?|blsr[lq]?|bzhi[lq]?|andn[lq]?|pdep[lq]?|pext[lq]?|kmovb|kadd[bw]|ktest[bw]|kortestb|korb|kxorb|kandn?b|knotb|kxnorb|vpmullq|vpmovq2m|vpmovm2q)$", ml):
            return f"forbidden crypto/BMI/POPCNT/AVX512DQ instruction '{ml}' in {tier} TU"

    if tier == "AVX512_GFNI":
        if FORBIDDEN_POST_ICELAKE_AVX512.match(ml):
            return f"post-IceLake/Zen4 instruction '{ml}' in AVX512_GFNI"
        if not allow_avx512_vnni and FORBIDDEN_VNNI_MNEM.match(ml):
            return f"AVX-512VNNI instruction '{ml}' without -mavx512vnni in AVX512_GFNI"
        if not allow_fma and FORBIDDEN_FMA_MNEM.match(ml):
            return f"FMA instruction '{ml}' without -mfma in AVX512_GFNI"
        if FORBIDDEN_F16C_MNEM.match(ml) or FORBIDDEN_SHA_MNEM.match(ml):
            return f"unconfigured F16C/SHA instruction '{ml}' in AVX512_GFNI"
        if not allow_avx512_cd and AVX512CD_MNEM.match(ml):
            return f"AVX-512CD instruction '{ml}' without -mavx512cd in AVX512_GFNI"
        return None

    if tier == "AVX512":
        if FORBIDDEN_GFNI_MNEMONIC.match(ml):
            return f"GFNI leak '{ml}' in AVX512 TU"
        if FORBIDDEN_VAES_256_512_RE.match(code):
            return f"256/512-bit VAES leak '{code}' in AVX512 TU"
        if not allow_avx512_aesni and FORBIDDEN_AES_ANY_MNEM.match(ml):
            return f"AES-NI/VAES leak '{ml}' without -maes in AVX512 TU"
        if FORBIDDEN_POST_ICELAKE_AVX512.match(ml):
            return f"post-IceLake/Zen4 instruction '{ml}' in AVX512 TU"
        if not allow_avx512_vnni and FORBIDDEN_VNNI_MNEM.match(ml):
            return f"AVX-512VNNI instruction '{ml}' without -mavx512vnni in AVX512 TU"
        if not allow_fma and FORBIDDEN_FMA_MNEM.match(ml):
            return f"FMA instruction '{ml}' without -mfma in AVX512 TU"
        if FORBIDDEN_F16C_MNEM.match(ml) or FORBIDDEN_SHA_MNEM.match(ml):
            return f"unconfigured F16C/SHA instruction '{ml}' in AVX512 TU"
        if not allow_avx512_cd and AVX512CD_MNEM.match(ml):
            return f"AVX-512CD instruction '{ml}' without -mavx512cd in AVX512 TU"
        if not allow_avx512_vpclmul and FORBIDDEN_VPCLMUL_256_512_RE.match(code):
            return f"256/512-bit VPCLMULQDQ leak '{code}' without -mvpclmulqdq in AVX512 TU"
        return None

    if tier == "AVX2_GFNI":
        if FORBIDDEN_AVX512VL_MNEM.match(ml) or FORBIDDEN_AVX512_OPMASK_MNEM.match(ml):
            return f"AVX-512/AVX-512VL/opmask leak '{ml}' in AVX2_GFNI"
        if not allow_fma and FORBIDDEN_FMA_MNEM.match(ml):
            return f"FMA leak '{ml}' without -mfma in AVX2_GFNI"
        if FORBIDDEN_VNNI_MNEM.match(ml) or FORBIDDEN_F16C_MNEM.match(ml) or FORBIDDEN_SHA_MNEM.match(ml):
            return f"unconfigured VNNI/F16C/SHA leak '{ml}' in AVX2_GFNI"
        if "%zmm" in code or AVX512_OPMASK_RE.search(code):
            return f"AVX-512 %zmm/opmask leak '{code}' in AVX2_GFNI"
        if has_evex:
            return f"EVEX-encoded (AVX-512) instruction leak '{code}' ({hex_bytes}) in AVX2_GFNI"
        if FORBIDDEN_VPCLMUL_512_RE.match(code) or FORBIDDEN_VAES_512_RE.match(code):
            return f"512-bit VPCLMUL/VAES leak '{code}' in AVX2_GFNI"
        return None

    if tier == "AVX2":
        if FORBIDDEN_GFNI_MNEMONIC.match(ml):
            return f"GFNI leak '{ml}' in AVX2 TU"
        if FORBIDDEN_AVX512VL_MNEM.match(ml) or FORBIDDEN_AVX512_OPMASK_MNEM.match(ml):
            return f"AVX-512/AVX-512VL/opmask leak '{ml}' in AVX2 TU"
        if not allow_fma and FORBIDDEN_FMA_MNEM.match(ml):
            return f"FMA leak '{ml}' without -mfma in AVX2 TU"
        if FORBIDDEN_VNNI_MNEM.match(ml) or FORBIDDEN_F16C_MNEM.match(ml) or FORBIDDEN_SHA_MNEM.match(ml):
            return f"unconfigured VNNI/F16C/SHA leak '{ml}' in AVX2 TU"
        if "%zmm" in code or AVX512_OPMASK_RE.search(code):
            return f"AVX-512 %zmm/opmask leak '{code}' in AVX2 TU"
        if has_evex:
            return f"EVEX-encoded (AVX-512) instruction leak '{code}' ({hex_bytes}) in AVX2 TU"
        if FORBIDDEN_VPCLMUL_256_512_RE.match(code):
            return f"256/512-bit VPCLMULQDQ leak '{code}' in AVX2 TU"
        if FORBIDDEN_VAES_256_512_RE.match(code):
            return f"256/512-bit VAES leak '{code}' in AVX2 TU"
        if not allow_avx2_aesni and FORBIDDEN_AES_ANY_MNEM.match(ml):
            return f"AES-NI/VAES leak '{ml}' without -maes in AVX2 TU"
        return None

    if tier == "SSSE3":
        if FORBIDDEN_SSSE3_EXTRA_MNEM.match(ml):
            return f"non-SSSE3/PCLMUL instruction '{ml}' in SSSE3 TU"
        if "%ymm" in code or "%zmm" in code or AVX512_OPMASK_RE.search(code):
            return f"AVX/AVX-512 register/opmask leak '{code}' in SSSE3 TU"
        if has_vex or has_evex:
            return f"VEX/EVEX instruction leak '{code}' ({hex_bytes}) in SSSE3 TU"
        return None

    if tier == "HOST_BASELINE":
        # Non-library test executable glue (e.g. main() in test binaries)
        return None

    # BASELINE & SCALAR: strict -mno-mmx -mno-sse -mno-sse2 (0 XMM/MMX/YMM/ZMM/opmask/VEX/EVEX)
    if FORBIDDEN_BASELINE_MNEMONIC_X86.match(ml):
        return f"SIMD/ISA leak '{ml}' in {tier} TU"
    if X86_XMM_OR_MM_REG_RE.search(code):
        return f"SSE/MMX register leak '{code}' in {tier} TU"
    if "%ymm" in code or "%zmm" in code or AVX512_OPMASK_RE.search(code):
        return f"SIMD register/opmask leak '{code}' in {tier} TU"
    if has_vex or has_evex:
        return f"VEX/EVEX instruction leak '{code}' ({hex_bytes}) in {tier} TU"
    return None


def check_x86_tu_isa_rules(
    label: str,
    tu_name: str,
    mnemonics: Sequence[str],
    asm: str,
    fn_mnemonics: Dict[str, List[str]],
    parsed_funcs: Optional[Sequence[Tuple[str, Sequence[Tuple[int, str, str, str, str, str]]]]] = None,
    *,
    is_x86_64: bool = True,
    allow_avx2_aesni: bool = False,
    allow_avx512_aesni: bool = False,
    allow_avx512_vpclmul: bool = False,
    allow_avx512_cd: bool = False,
    allow_fma: bool = False,
    allow_avx512_vnni: bool = False,
    check_zmm_spills: bool = True,
) -> List[str]:
    errors: List[str] = []
    if not mnemonics:
        return [f"{label}: disassembly produced 0 instructions"]
    tier = classify_tu_tier(tu_name)

    if parsed_funcs is not None:
        for fn, insns in parsed_funcs:
            for ins in insns:
                reason = check_x86_single_insn(
                    tier,
                    ins[1],
                    ins[2],
                    ins[5],
                    is_x86_64=is_x86_64,
                    allow_avx2_aesni=allow_avx2_aesni,
                    allow_avx512_aesni=allow_avx512_aesni,
                    allow_avx512_vpclmul=allow_avx512_vpclmul,
                    allow_avx512_cd=allow_avx512_cd,
                    allow_fma=allow_fma,
                    allow_avx512_vnni=allow_avx512_vnni,
                )
                if reason is not None:
                    errors.append(f"{label}:{fn}: {reason}")
                    break
            if len(errors) >= 8:
                break
        if check_zmm_spills and tier in ("AVX512", "AVX512_GFNI"):
            for fn_sp, ln_sp in scan_avx512_hot_loop_zmm_spills(parsed_funcs)[:5]:
                errors.append(f"{label}: hot-loop ZMM stack spill in '{fn_sp}': '{ln_sp}'")
    else:
        for line in asm.splitlines():
            toks = line.split()
            if not toks:
                continue
            reason = check_x86_single_insn(
                tier,
                toks[0],
                line,
                "",
                is_x86_64=is_x86_64,
                allow_avx2_aesni=allow_avx2_aesni,
                allow_avx512_aesni=allow_avx512_aesni,
                allow_avx512_vpclmul=allow_avx512_vpclmul,
                allow_avx512_cd=allow_avx512_cd,
                allow_fma=allow_fma,
                allow_avx512_vnni=allow_avx512_vnni,
            )
            if reason is not None:
                errors.append(f"{label}: {reason}")
                break

    # GF(2^8) GFNI (vgf2p8mulb / vgf2p8affineinvqb / vgf2p8affineqb) is legal strictly in AVX2_GFNI & AVX512_GFNI.
    return errors


def check_arm64_disassembly_rules(
    label: str,
    mnemonics: Sequence[str],
    asm: str,
    *,
    allow_crypto_pmull_aes: bool = False,
    allow_dotprod: bool = False,
    allow_sha3: bool = False,
    check_q_spills: bool = True,
    forbid_all_simd: bool = False,
) -> List[str]:
    """Audit ARM64 disassembly for strict baseline ARMv8.0-A (NEON or -mgeneral-regs-only)
    or runtime-gated FEAT_PMULL/AES, FEAT_DotProd, FEAT_SHA3 sub-tiers, plus 0 Q-spills."""
    errors: List[str] = []
    if not mnemonics:
        return [f"{label}: disassembly produced 0 instructions"]
    for m in mnemonics:
        ml = m.lower()
        if ml in ("(bad)", "<unknown>", "udf") or ml.startswith(
            (".inst", ".word", ".byte", ".short", ".long", ".quad", ".2byte", ".4byte", ".8byte")
        ):
            errors.append(f"{label}: invalid/undefined ARM64 instruction '{m}'")
            break
        if FORBIDDEN_ARM_COMMON_MNEMONIC.match(ml):
            errors.append(f"{label}: forbidden post-ARMv8.0-A instruction '{m}'")
            break
        if not allow_crypto_pmull_aes and ARM_AES_CRYPTO_MNEMONIC.match(ml):
            errors.append(f"{label}: forbidden Crypto AES instruction '{m}' in baseline ARMv8.0-A TU")
            break
        if not allow_dotprod and ARM_DOTPROD_MNEMONIC.match(ml):
            errors.append(f"{label}: forbidden DotProd instruction '{m}' without FEAT_DotProd tier")
            break
        if not allow_sha3 and ARM_SHA3_MNEMONIC.match(ml):
            errors.append(f"{label}: forbidden FEAT_SHA3 instruction '{m}' without NEON_SHA3 tier")
            break

    for raw_line in asm.splitlines():
        line = raw_line.lower()
        toks = line.split(None, 1)
        if not toks:
            continue
        raw_m = toks[0]
        base_m = raw_m if raw_m.startswith(".") else raw_m.split(".")[0]
        ops = toks[1] if len(toks) > 1 else ""

        # GNU objdump prints direct branch targets in bare hex, e.g. "cbz x4, d4".
        # Exclude only the address, never the tested register or a memory operand.
        if base_m in ("b", "bl", "cbz", "cbnz", "tbz", "tbnz"):
            ops = re.sub(r"(?:^|,\s*)[0-9a-f]+$", "", ops)
        if forbid_all_simd and ARM_SIMD_FP_REG_RE.search(ops):
            errors.append(f"{label}: forbidden SIMD/FP register in -mgeneral-regs-only ARM64 baseline TU: '{raw_line}'")
            break

        if not allow_crypto_pmull_aes and base_m in ("pmull", "pmull2"):
            if "." in raw_m:
                if not raw_m.endswith(".8h"):
                    errors.append(f"{label}: forbidden 64-bit Crypto PMULL (Mach-O): '{raw_line}'")
                    break
            else:
                expected_src = ".8b" if base_m == "pmull" else ".16b"
                op_parts = [p.strip() for p in ops.split(",")]
                if (
                    len(op_parts) != 3
                    or not op_parts[0].endswith(".8h")
                    or not op_parts[1].endswith(expected_src)
                    or not op_parts[2].endswith(expected_src)
                ):
                    errors.append(f"{label}: forbidden 64-bit Crypto PMULL (.1q/.2d): '{raw_line}'")
                    break

        if ARM_FP16_MNEM_RE.match(base_m) and (
            ARM_FP16_OPERAND_RE.search(ops) or raw_m.endswith((".4h", ".8h"))
        ):
            errors.append(f"{label}: forbidden FP16 instruction: '{raw_line}'")
            break
        if FORBIDDEN_ARM_SVE_REG_RE.search(ops):
            errors.append(f"{label}: forbidden SVE/SME register leak: '{raw_line}'")
            break
        if check_q_spills and ARM_Q_STACK_SPILL_RE.match(line):
            errors.append(f"{label}: 128-bit NEON q-register stack spill detected: '{raw_line}'")
            break
    return errors


def parse_wasm_disassembly(text: str) -> Tuple[List[str], int]:
    """Parse llvm-objdump -d output for wasm32 objects; return (all_opcodes, simd128_count)."""
    ops: List[str] = []
    simd_count = 0
    wasm_insn_re = re.compile(r"^\s*[0-9a-fA-F]+:\s+([0-9a-fA-F]{2}(?:\s+[0-9a-fA-F]{2})*)\s+(<unknown>|[a-z][a-z0-9_.]*)")
    for raw in text.splitlines():
        m = wasm_insn_re.match(raw)
        if not m:
            continue
        hex_b = " ".join(m.group(1).lower().split())
        op = m.group(2).lower()
        # LLVM 20 can lose these mnemonics after --strip-all removes target_features.
        # Decode only the two exact Relaxed SIMD encodings used by the integer kernels.
        if op == "<unknown>":
            if hex_b == "fd 80 02":
                op = "i8x16.relaxed_swizzle"
            elif hex_b == "fd 89 02":
                op = "i8x16.relaxed_laneselect"
        ops.append(op)
        if WASM_SIMD128_OP_RE.match(op):
            simd_count += 1
    return ops, simd_count


def _wasm_read_uleb(buf: bytes, pos: int) -> Tuple[int, int]:
    val = 0
    shift = 0
    n = len(buf)
    while True:
        if pos >= n:
            raise ValueError("truncated LEB128 in WebAssembly binary")
        b = buf[pos]
        pos += 1
        val |= (b & 0x7F) << shift
        if (b & 0x80) == 0:
            return val, pos
        shift += 7
        if shift > 35:
            raise ValueError("overlong LEB128 in WebAssembly binary")


def parse_wasm_binary_metadata(wasm_bytes: bytes) -> Dict[str, Any]:
    """Parse WASM binary sections: imports, exports, has_start, comdats, init_funcs, bad_segments."""
    if len(wasm_bytes) < 8 or wasm_bytes[:8] != b"\x00asm\x01\x00\x00\x00":
        raise ValueError("invalid WebAssembly binary header (expected \\0asm format 1)")
    pos = 8
    n = len(wasm_bytes)
    imports: List[Tuple[str, str, int]] = []
    exports: List[Tuple[str, int]] = []
    has_start = False
    comdats: List[str] = []
    init_funcs: List[int] = []
    bad_segments: List[str] = []
    memories: List[Tuple[int, int, Optional[int]]] = []

    while pos < n:
        sec_id = wasm_bytes[pos]
        pos += 1
        sec_len, pos = _wasm_read_uleb(wasm_bytes, pos)
        sec_end = pos + sec_len
        if sec_end > n:
            raise ValueError("truncated WebAssembly section")
        p = pos
        if sec_id == 0:
            name_len, p = _wasm_read_uleb(wasm_bytes, p)
            sec_name = wasm_bytes[p : p + name_len].decode("utf-8", errors="replace")
            p += name_len
            if sec_name == "linking" and p < sec_end:
                _ver, p = _wasm_read_uleb(wasm_bytes, p)
                while p < sec_end:
                    sub_ty = wasm_bytes[p]
                    p += 1
                    sub_len, p = _wasm_read_uleb(wasm_bytes, p)
                    sub_end = p + sub_len
                    if sub_end > sec_end:
                        raise ValueError("truncated WASM linking subsection")
                    sp = p
                    if sub_ty == 5:  # WASM_SEGMENT_INFO
                        cnt, sp = _wasm_read_uleb(wasm_bytes, sp)
                        for _ in range(cnt):
                            slen, sp = _wasm_read_uleb(wasm_bytes, sp)
                            sname = wasm_bytes[sp : sp + slen].decode("utf-8", errors="replace")
                            sp += slen
                            _align, sp = _wasm_read_uleb(wasm_bytes, sp)
                            _flags, sp = _wasm_read_uleb(wasm_bytes, sp)
                            if any(sname.startswith(pref) for pref in (".init_array", ".preinit_array", ".ctors")):
                                bad_segments.append(sname)
                    elif sub_ty == 6:  # WASM_INIT_FUNCS
                        cnt, sp = _wasm_read_uleb(wasm_bytes, sp)
                        if cnt == 0:
                            init_funcs.append(-1)
                        for _ in range(cnt):
                            _prio, sp = _wasm_read_uleb(wasm_bytes, sp)
                            sym_idx, sp = _wasm_read_uleb(wasm_bytes, sp)
                            init_funcs.append(sym_idx)
                    elif sub_ty == 7:  # WASM_COMDAT_INFO
                        cnt, sp = _wasm_read_uleb(wasm_bytes, sp)
                        if cnt == 0:
                            comdats.append("<empty-WASM_COMDAT_INFO-subsection-7>")
                        for _ in range(cnt):
                            clen, sp = _wasm_read_uleb(wasm_bytes, sp)
                            cname = wasm_bytes[sp : sp + clen].decode("utf-8", errors="replace")
                            sp += clen
                            _flags, sp = _wasm_read_uleb(wasm_bytes, sp)
                            scnt, sp = _wasm_read_uleb(wasm_bytes, sp)
                            for _ in range(scnt):
                                if sp >= sub_end:
                                    raise ValueError("truncated WASM COMDAT sym")
                                sp += 1
                                _idx, sp = _wasm_read_uleb(wasm_bytes, sp)
                            comdats.append(cname or "<unnamed-wasm-comdat>")
                    p = sub_end
        elif sec_id == 2:  # Import section
            cnt, p = _wasm_read_uleb(wasm_bytes, p)
            for _ in range(cnt):
                mlen, p = _wasm_read_uleb(wasm_bytes, p)
                mod_name = wasm_bytes[p : p + mlen].decode("utf-8", errors="replace")
                p += mlen
                flen, p = _wasm_read_uleb(wasm_bytes, p)
                fld_name = wasm_bytes[p : p + flen].decode("utf-8", errors="replace")
                p += flen
                kind = wasm_bytes[p]
                p += 1
                if kind == 0:
                    _, p = _wasm_read_uleb(wasm_bytes, p)
                elif kind == 1:
                    p += 1
                    lim_flags, p = _wasm_read_uleb(wasm_bytes, p)
                    _, p = _wasm_read_uleb(wasm_bytes, p)
                    if lim_flags & 1:
                        _, p = _wasm_read_uleb(wasm_bytes, p)
                elif kind == 2:
                    lim_flags, p = _wasm_read_uleb(wasm_bytes, p)
                    _, p = _wasm_read_uleb(wasm_bytes, p)
                    if lim_flags & 1:
                        _, p = _wasm_read_uleb(wasm_bytes, p)
                elif kind == 3:
                    p += 2
                imports.append((mod_name, fld_name, kind))
        elif sec_id == 5:  # Memory section
            cnt, p = _wasm_read_uleb(wasm_bytes, p)
            for _ in range(cnt):
                lim_flags, p = _wasm_read_uleb(wasm_bytes, p)
                mem_init, p = _wasm_read_uleb(wasm_bytes, p)
                mem_max: Optional[int] = None
                if lim_flags & 1:
                    mem_max, p = _wasm_read_uleb(wasm_bytes, p)
                memories.append((lim_flags, mem_init, mem_max))
        elif sec_id == 7:  # Export section
            cnt, p = _wasm_read_uleb(wasm_bytes, p)
            for _ in range(cnt):
                elen, p = _wasm_read_uleb(wasm_bytes, p)
                ename = wasm_bytes[p : p + elen].decode("utf-8", errors="replace")
                p += elen
                ekind = wasm_bytes[p]
                p += 1
                _, p = _wasm_read_uleb(wasm_bytes, p)
                exports.append((ename, ekind))
        elif sec_id == 8:  # Start section
            has_start = True
        pos = sec_end
    return {
        "imports": imports,
        "exports": exports,
        "has_start": has_start,
        "comdats": comdats,
        "init_funcs": init_funcs,
        "bad_segments": bad_segments,
        "memories": memories,
    }


def check_wasm_simd128_disassembly_rules(label: str, text: str, require_simd_ops: bool = True, allow_relaxed_simd: bool = False) -> List[str]:
    ops, simd_count = parse_wasm_disassembly(text)
    if not ops:
        return [f"{label}: WASM disassembly produced 0 instructions"]
    errors: List[str] = []
    bad_unknown = [op for op in ops if op == "<unknown>"]
    if bad_unknown:
        errors.append(f"{label}: WASM disassembly contains {len(bad_unknown)} undecoded <unknown> opcode(s)")
    bad_floats = [op for op in ops if FORBIDDEN_WASM_FLOAT_OP_RE.match(op)]
    if bad_floats:
        errors.append(
            f"{label}: WASM binary contains {len(bad_floats)} forbidden floating-point instruction(s) "
            f"(first: {bad_floats[0]!r})"
        )
    if not allow_relaxed_simd:
        bad_relaxed = [op for op in ops if WASM_RELAXED_SIMD_OP_RE.match(op)]
        if bad_relaxed:
            errors.append(
                f"{label}: WASM binary contains {len(bad_relaxed)} opt-in Relaxed-SIMD instruction(s) "
                f"without --allow-wasm-relaxed-simd / -mrelaxed-simd (first: {bad_relaxed[0]!r})"
            )
    if require_simd_ops and simd_count == 0:
        errors.append(f"{label}: WASM SIMD128 binary contains 0 v128/i*x* SIMD instructions")
    if not require_simd_ops and simd_count > 0:
        errors.append(f"{label}: baseline non-SIMD WASM binary contains {simd_count} forbidden v128/i*x* SIMD instruction(s)")
    return errors


# ============================================================================
# 5. Object Hygiene, Stack Usage (.su), Compile Commands & Hooks-OFF
# ============================================================================

def audit_obj_hygiene(obj_path: Path, use_llvm: bool = False) -> List[str]:
    errors: List[str] = []
    objdump_bin = pick_tool("llvm-objdump-20", "llvm-objdump", "objdump") if use_llvm else "objdump"
    nm_bin = pick_tool("llvm-nm-20", "llvm-nm", "nm") if use_llvm else "nm"

    sec = subprocess.run([objdump_bin, "-h", str(obj_path)], check=True, capture_output=True, text=True)
    if any(s in sec.stdout for s in (".init_array", ".ctors", "__mod_init_func")):
        errors.append(f"{obj_path}: forbidden static constructor section (.init_array/.ctors/__mod_init_func)")
    if any(s in sec.stdout for s in (".gnu.lto_", ".llvm.lto")):
        errors.append(f"{obj_path}: forbidden LTO bitcode section (.gnu.lto_/.llvm.lto)")

    raw_magic = obj_path.read_bytes()[:4]
    if raw_magic == b"\x7fELF":
        readelf_bin = shutil.which("readelf")
        if not readelf_bin:
            errors.append(f"{obj_path}: 'readelf' tool not found; cannot verify ELF COMDAT / weak-FUNC hygiene")
        else:
            grp = subprocess.run([readelf_bin, "-gW", str(obj_path)], check=True, capture_output=True, text=True)
            for line in grp.stdout.splitlines():
                if ".text" in line:
                    errors.append(f"{obj_path}: forbidden executable .text COMDAT group: '{line.strip()}'")
                    break
            syms = subprocess.run([readelf_bin, "-Ws", str(obj_path)], check=True, capture_output=True, text=True)
            for line in syms.stdout.splitlines():
                parts = line.split()
                if len(parts) >= 8 and parts[3] == "FUNC" and parts[4] in ("WEAK", "UNIQUE") and parts[6] != "UND":
                    errors.append(f"{obj_path}: forbidden weak/unique FUNC symbol: '{line.strip()}'")
                    break
    elif raw_magic == b"\x00asm":
        try:
            wmeta = parse_wasm_binary_metadata(obj_path.read_bytes())
        except ValueError as exc:
            errors.append(f"{obj_path}: invalid WebAssembly binary metadata: {exc}")
        else:
            if wmeta["comdats"]:
                errors.append(f"{obj_path}: forbidden WASM COMDAT group(s): {wmeta['comdats'][:4]}")
            if wmeta["init_funcs"] or wmeta["bad_segments"] or wmeta["has_start"]:
                errors.append(
                    f"{obj_path}: forbidden WASM static constructor "
                    f"(init_funcs={wmeta['init_funcs']}, segments={wmeta['bad_segments']}, start={wmeta['has_start']})"
                )

    undef = subprocess.run([nm_bin, "-u", str(obj_path)], check=True, capture_output=True, text=True)
    for line in undef.stdout.splitlines():
        if any(sym in line for sym in ("__cxa_", "__gxx_personality", "_Znw", "_Znam", "_Zdl", "_Zda")):
            errors.append(f"{obj_path}: forbidden C++ runtime symbol dependency '{line.strip()}'")
    return errors


def parse_su_text(
    label: str,
    text: str,
    max_stack_bytes: int = 12288,
    *,
    allow_size_overflow: bool = False,
) -> List[str]:
    """Parse GCC/Clang -fstack-usage (.su) file and fail-closed on empty/unbounded/oversized frames."""
    errors: List[str] = []
    valid_records = 0
    for raw in text.splitlines():
        line = raw.strip()
        if not line:
            continue
        parts = line.split("\t")
        if len(parts) < 3:
            parts = line.rsplit(None, 2)
        if len(parts) < 3:
            errors.append(f"{label}: unparseable .su line '{line}'")
            continue
        fn_desc, sz_s, qual = parts[0].strip(), parts[1].strip(), parts[2].strip().lower()
        try:
            sz = int(sz_s)
        except ValueError:
            errors.append(f"{label}: non-integer stack size '{sz_s}' for '{fn_desc}'")
            continue
        if sz < 0:
            errors.append(f"{label}: negative stack size {sz} B for '{fn_desc}'")
            continue
        valid_records += 1
        qual_toks = {t.strip() for t in qual.split(",") if t.strip()}
        if (
            not qual_toks
            or "unbounded" in qual_toks
            or not (qual_toks == {"static"} or qual_toks == {"dynamic", "bounded"})
        ):
            errors.append(f"{label}: forbidden unbounded/unknown dynamic stack frame ({sz} B {qual}) in '{fn_desc}'")
        elif not allow_size_overflow and sz > max_stack_bytes:
            errors.append(f"{label}: stack frame {sz} B > {max_stack_bytes} B ceiling ({qual}) in '{fn_desc}'")
    if valid_records == 0 and not errors:
        errors.append(f"{label}: empty .su stack-usage file (0 function records)")
    return errors


def audit_su_for_obj(
    obj_path: Path,
    max_stack_bytes: int = 12288,
    *,
    require_su: bool = True,
    allow_size_overflow: bool = False,
) -> List[str]:
    cands = [obj_path.with_suffix(".su"), Path(str(obj_path) + ".su")]
    for c in cands:
        if c.is_file():
            return parse_su_text(
                str(c),
                c.read_text(encoding="utf-8", errors="replace"),
                max_stack_bytes,
                allow_size_overflow=allow_size_overflow,
            )
    if require_su:
        return [f"{obj_path}: missing .su stack-usage file (compile with -fstack-usage)"]
    return []


def audit_arm64_obj(
    obj_path: Path,
    *,
    allow_crypto_pmull_aes: bool = False,
    allow_dotprod: bool = False,
    allow_sha3: bool = False,
    check_q_spills: bool = True,
    forbid_all_simd: bool = False,
    max_stack_bytes: int = 12288,
    require_su: bool = True,
) -> List[str]:
    errors: List[str] = []
    if not obj_path.exists():
        return [f"Missing ARM64 object {obj_path}"]
    objdump_bin = pick_tool("llvm-objdump-20", "llvm-objdump", "objdump")
    hdr = subprocess.run([objdump_bin, "-h", str(obj_path)], check=True, capture_output=True, text=True)
    fmt_m = re.search(r"file format\s+([^\r\n]+)", hdr.stdout, re.IGNORECASE)
    fmt_str = fmt_m.group(1).strip().lower() if fmt_m else ""
    if not any(k in fmt_str for k in ("aarch64", "arm64")):
        return [f"{obj_path}: expected AArch64/arm64 object format, got '{fmt_str or '?'}'"]
    errors.extend(audit_su_for_obj(obj_path, max_stack_bytes=max_stack_bytes, require_su=require_su))
    errors.extend(audit_obj_hygiene(obj_path, use_llvm=True))
    res = subprocess.run([objdump_bin, "-d", str(obj_path)], check=True, capture_output=True, text=True)
    mnemonics, asm, _ = parse_disassembly_text(res.stdout)
    errors.extend(
        check_arm64_disassembly_rules(
            str(obj_path),
            mnemonics,
            asm,
            allow_crypto_pmull_aes=allow_crypto_pmull_aes,
            allow_dotprod=allow_dotprod,
            allow_sha3=allow_sha3,
            check_q_spills=check_q_spills,
            forbid_all_simd=forbid_all_simd,
        )
    )
    return errors


def audit_wasm_obj(
    obj_path: Path,
    require_simd_ops: bool = True,
    *,
    max_stack_bytes: int = 12288,
    require_su: bool = True,
    allow_relaxed_simd: bool = False,
) -> List[str]:
    errors: List[str] = []
    if not obj_path.exists():
        return [f"Missing WASM object {obj_path}"]
    raw_bytes = obj_path.read_bytes()
    if raw_bytes[:8] == b"!<arch>\n":
        pos = 8
        n = len(raw_bytes)
        ext_names = b""
        extracted: List[Tuple[str, bytes]] = []
        while pos + 60 <= n:
            hdr = raw_bytes[pos : pos + 60]
            pos += 60
            name_field = hdr[:16].decode("latin1")
            sz = int(hdr[48:58].decode("latin1").strip() or "0")
            body = raw_bytes[pos : pos + sz]
            pos += sz + (sz & 1)
            s_name = name_field.strip()
            if s_name in ("/", "/SYM64/"):
                continue
            if s_name == "//":
                ext_names = body
                continue
            if s_name.startswith("#1/"):
                nlen = int(s_name[3:])
                mname = body[:nlen].rstrip(b"\x00").decode("utf-8", errors="replace")
                body = body[nlen:]
            elif s_name.startswith("/") and s_name[1:].isdigit():
                off = int(s_name[1:])
                end = ext_names.find(b"/\n", off)
                if end == -1:
                    end = ext_names.find(b"\n", off)
                raw_n = ext_names[off : (end if end != -1 else len(ext_names))]
                mname = raw_n.rstrip(b"/\x00 ").decode("utf-8", errors="replace")
            else:
                mname = s_name.rstrip("/")
            base_m = Path(mname).name
            if base_m.endswith((".o", ".obj")):
                extracted.append((base_m, body))
        if not extracted:
            return [f"{obj_path}: WASM archive contains 0 .o/.obj members"]
        with tempfile.TemporaryDirectory() as td:
            saw_simd_tu = False
            for idx_m, (base_m, body_m) in enumerate(extracted):
                mem_path = Path(td) / f"{idx_m:03d}_{base_m}"
                mem_path.write_bytes(body_m)
                mem_is_simd = require_simd_ops and (classify_tu_tier(base_m) == "WASM_SIMD128")
                if mem_is_simd:
                    saw_simd_tu = True
                errors.extend(
                    audit_wasm_obj(
                        mem_path,
                        require_simd_ops=mem_is_simd,
                        max_stack_bytes=max_stack_bytes,
                        require_su=False,
                        allow_relaxed_simd=allow_relaxed_simd and mem_is_simd,
                    )
                )
            if require_simd_ops and not saw_simd_tu:
                errors.append(f"{obj_path}: expected >= 1 WASM_SIMD128 member in archive, found 0")
        return errors
    raw_magic = raw_bytes[:4]
    if raw_magic != b"\x00asm":
        return [f"{obj_path}: expected WebAssembly magic \\0asm, got {raw_magic!r}"]
    objdump_bin = pick_tool("llvm-objdump-20", "llvm-objdump")
    hdr = subprocess.run([objdump_bin, "-h", str(obj_path)], check=True, capture_output=True, text=True)
    if "wasm" not in hdr.stdout.lower():
        return [f"{obj_path}: expected wasm object format from {objdump_bin} -h"]
    errors.extend(audit_su_for_obj(obj_path, max_stack_bytes=max_stack_bytes, require_su=require_su))
    errors.extend(audit_obj_hygiene(obj_path, use_llvm=True))
    res = subprocess.run([objdump_bin, "--mattr=+simd128,+relaxed-simd", "-d", str(obj_path)], check=True, capture_output=True, text=True)
    errors.extend(check_wasm_simd128_disassembly_rules(str(obj_path), res.stdout, require_simd_ops=require_simd_ops, allow_relaxed_simd=allow_relaxed_simd))
    return errors


def check_wasm_reactor_metadata(
    label: str,
    meta: Dict[str, Any],
    expected_c_exports: FrozenSet[str] = FROZEN_BOBCAT_FEC_EXPORTS,
    *, caller_memory: bool = False,
) -> List[str]:
    errors: List[str] = []
    if meta["imports"]:
        errors.append(
            f"{label}: expected 0 WASM imports (freestanding reactor), found {len(meta['imports'])}: {meta['imports'][:5]}"
        )
    if meta["has_start"] or meta["init_funcs"] or meta["bad_segments"]:
        errors.append(f"{label}: forbidden WASM start/init constructor metadata")
    if meta["comdats"]:
        errors.append(f"{label}: forbidden WASM COMDAT groups: {meta['comdats'][:4]}")
    exports_list: List[Tuple[str, int]] = meta["exports"]
    func_exports = {name for name, kind in exports_list if kind == 0}
    mem_exports = {name for name, kind in exports_list if kind == 2}
    if mem_exports != {"memory"}:
        errors.append(f"{label}: expected single memory export 'memory', got {sorted(mem_exports)}")
    memories_list = meta.get("memories", [])
    if memories_list:
        if len(memories_list) != 1:
            errors.append(f"{label}: expected 1 WASM linear memory definition, found {len(memories_list)}")
        for m_idx, (m_flags, _m_init, _m_max) in enumerate(memories_list):
            if m_flags & 0x02:
                errors.append(f"{label}: memory[{m_idx}] has forbidden shared flag (0x{m_flags:x}); SharedArrayBuffer must not be required")
            if m_flags & 0x04:
                errors.append(f"{label}: memory[{m_idx}] has forbidden memory64 flag (0x{m_flags:x}); expected wasm32")
    if caller_memory:
        required_funcs = set(expected_c_exports)
        allowed_optional_funcs = set()
        non_functions = {(name, kind) for name, kind in exports_list if kind != 0}
        if non_functions != {("memory", 2), ("__heap_base", 3), ("__indirect_function_table", 1)}:
            errors.append(f"{label}: unexpected linear memory or callback interface {non_functions}")
    else:
        required_funcs = set(expected_c_exports) | {"malloc", "free"}
        allowed_optional_funcs = {"_initialize"}
    missing_funcs = sorted(required_funcs - func_exports)
    unexpected_funcs = sorted(func_exports - (required_funcs | allowed_optional_funcs))
    if missing_funcs:
        errors.append(f"{label}: missing required WASM exports: {missing_funcs}")
    if unexpected_funcs:
        errors.append(f"{label}: unexpected leaked WASM exports: {unexpected_funcs}")
    return errors


def audit_wasm_module(wasm_path: Path, expect_simd128: bool = True, allow_relaxed_simd: bool = False, *, caller_memory: bool = False) -> Tuple[int, int, int, List[str]]:
    label = str(wasm_path)
    if not wasm_path.is_file():
        return 0, 0, 0, [f"Missing WASM module {wasm_path}"]
    raw = wasm_path.read_bytes()
    try:
        meta = parse_wasm_binary_metadata(raw)
    except ValueError as exc:
        return 0, 0, 0, [f"{label}: {exc}"]
    exp_set = (
        FROZEN_BOBCAT_SOFT_DECISION_EXPORTS
        if "soft_decision" in wasm_path.name.lower()
        else FROZEN_BOBCAT_FEC_EXPORTS
    )
    errors = check_wasm_reactor_metadata(label, meta, exp_set, caller_memory=caller_memory)
    objdump_bin = pick_tool("llvm-objdump-20", "llvm-objdump")
    res = subprocess.run([objdump_bin, "--mattr=+simd128,+relaxed-simd", "-d", str(wasm_path)], check=True, capture_output=True, text=True)
    ops, simd_cnt = parse_wasm_disassembly(res.stdout)
    errors.extend(check_wasm_simd128_disassembly_rules(label, res.stdout, require_simd_ops=expect_simd128, allow_relaxed_simd=allow_relaxed_simd and expect_simd128))
    return len(ops), simd_cnt, len(exp_set), errors


def audit_compile_commands(
    build_dir: Path,
    repo_root: Optional[Path] = None,
) -> Tuple[List[Path], Dict[Path, Set[str]], List[str]]:
    """Verify compile_commands.json flags across all src/ Bobcat library translation units."""
    errors: List[str] = []
    expected_objs: List[Path] = []
    obj_flags: Dict[Path, Set[str]] = {}
    cc_path = build_dir / "compile_commands.json"
    if not cc_path.exists():
        return [], {}, [f"Missing {cc_path}"]
    entries = json.loads(cc_path.read_text(encoding="utf-8"))
    repo_root_hint = (repo_root if repo_root is not None else Path(__file__).resolve().parent.parent).resolve()
    def _is_lib_src_file(entry_obj: Dict[str, Any]) -> bool:
        raw_path = str(entry_obj.get("file", ""))
        if not raw_path:
            return False
        fp = Path(raw_path)
        if not fp.is_absolute():
            entry_dir = entry_obj.get("directory")
            base_dir = Path(str(entry_dir)) if entry_dir else build_dir
            fp = base_dir / fp
        fp_res = fp.resolve()
        for cand_root in (repo_root_hint, build_dir.resolve()):
            try:
                rel_parts = fp_res.relative_to(cand_root).parts
                if (
                    len(rel_parts) >= 2
                    and rel_parts[0] == "src"
                    and rel_parts[-1].endswith((".c", ".cpp", ".cc", ".cxx"))
                ):
                    return True
            except Exception:
                pass
        return False

    lib_entries = [
        e for e in entries
        if isinstance(e, dict) and _is_lib_src_file(e)
    ]
    if not lib_entries:
        return [], {}, ["No src/ Bobcat library translation units found in compile_commands.json"]

    for entry in lib_entries:
        f = entry["file"]
        bdir = Path(entry.get("directory", str(build_dir)))
        out_field = entry.get("output")
        raw_tokens = entry.get("arguments") or shlex.split(entry.get("command", ""))
        tokens, rsp_errs = _expand_response_files(raw_tokens, bdir)
        errors.extend(f"{f}: {e}" for e in rsp_errs)

        out_tok = None
        for idx, tok in enumerate(tokens):
            if tok == "-o" and idx + 1 < len(tokens):
                out_tok = tokens[idx + 1]
                break
            if tok.startswith("-o") and len(tok) > 2:
                out_tok = tok[2:]
                break
        op: Optional[Path] = None
        if out_tok:
            op = Path(out_tok)
            if not op.is_absolute():
                op = (bdir / op).resolve()
        elif out_field:
            op = Path(out_field)
            if not op.is_absolute():
                cand = (bdir / op).resolve()
                op = cand if cand.exists() else (build_dir / op).resolve()
        else:
            errors.append(f"{f}: missing output object (-o) in compile_commands.json")

        if op is not None:
            expected_objs.append(op)
            obj_flags[op] = set(tokens)

        is_cpp = f.endswith((".cpp", ".cc", ".cxx"))
        if is_cpp:
            exc_flags = [t for t in tokens if t in ("-fexceptions", "-fno-exceptions")]
            rtti_flags = [t for t in tokens if t in ("-frtti", "-fno-rtti")]
            std_flags = [t for t in tokens if t.startswith("-std=") or t.startswith("/std:")]
            if not exc_flags or exc_flags[-1] != "-fno-exceptions":
                errors.append(f"{f}: effective exception flag is not -fno-exceptions ({exc_flags})")
            if not rtti_flags or rtti_flags[-1] != "-fno-rtti":
                errors.append(f"{f}: effective RTTI flag is not -fno-rtti ({rtti_flags})")
            if not std_flags or ("c++20" not in std_flags[-1] and "gnu++20" not in std_flags[-1]):
                errors.append(f"{f}: effective C++ standard flag is not C++20 ({std_flags})")

        lto_flags = [t for t in tokens if t == "-fno-lto" or t.startswith("-flto")]
        if not lto_flags or lto_flags[-1] != "-fno-lto":
            errors.append(f"{f}: effective LTO flag is not -fno-lto ({lto_flags})")

        if "-fstack-usage" not in tokens:
            errors.append(f"{f}: missing required -fstack-usage flag in compile_commands.json")

        native_flags = [t for t in tokens if t.lower() in ("-march=native", "-mcpu=native")]
        if native_flags:
            errors.append(f"{f}: forbidden host-dependent flag {native_flags} (breaks per-TU ISA isolation)")

        tier = classify_tu_tier(Path(f).name)
        if tier == "SVE2":
            march = [t for t in tokens if t.startswith(("-march=", "-mcpu="))]
            if march != ["-march=armv8-a+sve2+sha3+sve2-aes+sve2-bitperm"] or "-msve-vector-bits=scalable" not in tokens:
                errors.append(f"{f}: SVE2 leaf needs exact extension flags and scalable vectors")
        if tier in ("BASELINE", "SCALAR"):
            bad_isa_flags = [
                t for t in tokens
                if t.startswith((
                    "-mavx", "-msse3", "-mssse3", "-msse4", "-mgfni", "-mfma", "-mf16c",
                    "-mpclmul", "-mvpclmul", "-maes", "-mvaes", "-mpopcnt", "-mbmi", "-mlzcnt", "-madx",
                    "-msimd128", "-mrelaxed-simd",
                ))
                or (
                    t.startswith("-march=")
                    and any(ext in t.lower() for ext in ("+sve", "+sha3", "+crypto", "+fp16", "+dotprod", "+lse", "+bf16", "+i8mm"))
                )
            ]
            if bad_isa_flags:
                errors.append(f"{f}: forbidden SIMD compiler flags on {tier} TU: {bad_isa_flags}")
        elif tier in ("NEON_V80", "NEON_PMULL", "NEON_DOTPROD", "NEON_SHA3"):
            forbid_arm_exts = ["+sve", "+fp16", "+lse", "+bf16", "+i8mm"]
            if tier == "NEON_V80":
                forbid_arm_exts.extend(["+crypto", "+dotprod", "+sha3"])
            elif tier == "NEON_PMULL":
                forbid_arm_exts.extend(["+dotprod", "+sha3"])
            elif tier == "NEON_DOTPROD":
                forbid_arm_exts.extend(["+sha3"])
            bad_arm_flags = [
                t for t in tokens
                if t.startswith("-march=") and any(ext in t.lower() for ext in forbid_arm_exts)
            ]
            if bad_arm_flags:
                errors.append(f"{f}: forbidden ARM64 extension compiler flags on {tier} TU: {bad_arm_flags}")

        if "msse2avx" in " ".join(tokens):
            errors.append(f"{f}: forbidden -Wa,-msse2avx flag found")
    return expected_objs, obj_flags, errors


def audit_hooks_off_symbols(artifacts: Iterable[Path]) -> Tuple[int, List[str]]:
    errors: List[str] = []
    checked = 0
    nm_elf = pick_tool("nm", "llvm-nm-20", "llvm-nm")
    nm_llvm = pick_tool("llvm-nm-20", "llvm-nm", "nm")
    for art in artifacts:
        if not art.is_file():
            continue
        checked += 1
        head = art.read_bytes()[:4096]
        nm_bin = nm_llvm if b"\x00asm" in head else nm_elf
        out = subprocess.run([nm_bin, "-C", str(art)], check=True, capture_output=True, text=True).stdout
        if art.suffix == ".so" or ".so." in art.name:
            out += "\n" + subprocess.run([nm_bin, "-D", "-C", str(art)], check=True, capture_output=True, text=True).stdout
        hits = [ln.strip() for ln in out.splitlines() if HOOK_SYMBOL_RE.search(ln)]
        for h in hits[:5]:
            errors.append(f"Hooks-OFF violation in {art.name}: {h}")
    return checked, errors


# ============================================================================
# 6. Dual-Library BOBCAT_2.0 FEC (26) and Soft Decision (67) Shared-Library ABI Verification
# ============================================================================

def parse_expected_map_symbols(
    map_path: Path,
    version_node: str = EXPECTED_ELF_VERSION_NODE,
) -> Tuple[Set[str], List[str]]:
    errors: List[str] = []
    text = map_path.read_text(encoding="utf-8")
    text = re.sub(r"#[^\n]*", "", text)
    blk_m = re.fullmatch(rf"\s*{re.escape(version_node)}\s*\{{([^{{}}]*)\}}\s*;\s*", text, re.S)
    if not blk_m:
        return set(), [f"{map_path}: expected only the {version_node} version block"]
    syms: Set[str] = set()
    in_global = False
    for raw in blk_m.group(1).splitlines():
        s = raw.split("#", 1)[0].strip()
        if not s:
            continue
        if s == "global:":
            in_global = True
            continue
        if s == "local:" or s.startswith("local:"):
            in_global = False
            continue
        if in_global:
            if "*" in s or "?" in s:
                errors.append(f"{map_path}: forbidden wildcard in global section: '{s}'")
                continue
            if s.endswith(";"):
                name = s[:-1].strip()
                if name:
                    if name in syms:
                        errors.append(f"{map_path}: duplicate export '{name}'")
                    syms.add(name)
    if not re.search(r"\blocal:\s*\*\s*;\s*$", blk_m.group(1)):
        errors.append(f"{map_path}: missing local wildcard")
    return syms, errors


def parse_header_c_exports(header_path: Path) -> Set[str]:
    text = header_path.read_text(encoding="utf-8")
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    syms = re.findall(
        r"\bBOBCAT_(?:API|EXPORT)\b[^;{}]*?\b(bobcat_[A-Za-z0-9_]+)\s*\(",
        text,
        flags=re.S,
    )
    return set(syms)


def parse_macho_nm_exports(nm_stdout: str) -> Tuple[Set[str], List[str]]:
    syms: Set[str] = set()
    errs: List[str] = []
    for raw in nm_stdout.splitlines():
        line = raw.strip()
        if not line:
            continue
        parts = line.split()
        if len(parts) < 2:
            continue
        sym_type = parts[-2]
        sym_name = parts[-1]
        if sym_name.startswith("_"):
            sym_name = sym_name[1:]
        if sym_type not in ("T", "I", "S"):
            errs.append(f"Mach-O exported symbol '{sym_name}' has unexpected type '{sym_type}'")
        syms.add(sym_name)
    return syms, errs


def check_soname(dynamic_text: str, expected: str) -> List[str]:
    names = re.findall(r"\(SONAME\)[^\n]*?\[([^\]]+)\]", dynamic_text)
    if names != [expected]:
        return [f"expected DT_SONAME '{expected}', found {names}"]
    return []


def parse_shared_readelf(
    dynsym_text: str,
    version_text: str,
    expected_version_node: str = EXPECTED_ELF_VERSION_NODE,
) -> Tuple[Set[str], List[str], List[str], bool, List[str]]:
    """Fail-closed ELF dynamic export & GNU symbol-version parser using readelf --dyn-syms -W and -V -W."""
    expected_default_suffix = f"@@{expected_version_node}"
    ver_section = ""
    verdefs: Dict[str, List[Tuple[int, str]]] = {}
    versym: Dict[int, Tuple[int, bool, str]] = {}
    saw_verdef = False
    saw_versym = False

    for line in version_text.splitlines():
        if "Version definition section '.gnu.version_d'" in line:
            ver_section = "verdef"
            saw_verdef = True
            continue
        if "Version symbols section '.gnu.version'" in line:
            ver_section = "versym"
            saw_versym = True
            continue
        if "Version needs section" in line:
            ver_section = "verneed"
            continue

        if ver_section == "verdef":
            mv = READELF_VERDEF_RE.search(line)
            if mv:
                flags, idx_s, _, vname = mv.groups()
                verdefs.setdefault(vname, []).append((int(idx_s), flags))
        elif ver_section == "versym":
            mr = READELF_VERSYM_ROW_RE.match(line)
            if mr:
                base_idx = int(mr.group(1), 16)
                for offset, me in enumerate(READELF_VERSYM_ENTRY_RE.finditer(mr.group(2))):
                    versym[base_idx + offset] = (
                        int(me.group(1)),
                        me.group(2) == "h",
                        me.group(3).strip(),
                    )

    version_errors: List[str] = []
    expected_ver_idx: Optional[int] = None
    if not saw_verdef:
        version_errors.append("missing ELF '.gnu.version_d' section")
    if not saw_versym:
        version_errors.append("missing ELF '.gnu.version' section")

    nonbase = [(name, idx) for name, entries in verdefs.items()
               for idx, flags in entries if flags != "BASE"]
    if len(nonbase) != 1:
        version_errors.append(f"expected exactly one non-BASE ELF version definition, found {nonbase}")

    matching_verdefs = [
        (idx, flags)
        for idx, flags in verdefs.get(expected_version_node, [])
        if flags != "BASE" and idx >= 2
    ]
    if len(matching_verdefs) == 1:
        expected_ver_idx = matching_verdefs[0][0]
    else:
        version_errors.append(
            f"expected unique non-BASE '.gnu.version_d' entry for '{expected_version_node}' "
            f"(index >= 2), found {matching_verdefs}"
        )

    defined_ocelot: Set[str] = set()
    non_ocelot: List[str] = []
    bad_undef: List[str] = []

    for line in dynsym_text.splitlines():
        m = READELF_DYNSYM_RE.match(line)
        if not m:
            continue
        sym_num = int(m.group(1))
        sym_type, bind, vis, ndx = m.group(2), m.group(3), m.group(4), m.group(5)
        rest = (m.group(6) or "").strip()
        raw_name = rest.split()[0] if rest else ""

        if sym_num == 0 and ndx == "UND" and not raw_name:
            continue

        if ndx == "UND":
            undef_base = raw_name.split("@")[0]
            if (
                (undef_base.startswith("__cxa_") and undef_base not in ALLOWED_CXA_UNDEF)
                or undef_base in FORBIDDEN_SHARED_UNDEF_EXACT
                or any(undef_base.startswith(pfx) for pfx in FORBIDDEN_SHARED_UNDEF_PREFIXES)
                or any(sub in undef_base for sub in FORBIDDEN_SHARED_UNDEF_SUBSTRINGS)
            ):
                bad_undef.append(undef_base)
            continue

        # AArch64 GNU ld emits local section descriptors in .dynsym.
        if sym_type == "SECTION" and bind == "LOCAL" and ndx.isdecimal():
            continue

        if sym_type in LINKER_DATA_READELF_TYPES and raw_name in IGNORED_LINKER_DATA_DYNSYMS:
            continue

        # Accept the ELF version definition marker symbol ONLY as OBJECT GLOBAL DEFAULT ABS <version_node>
        if (
            ndx == "ABS"
            and sym_type == "OBJECT"
            and bind == "GLOBAL"
            and vis == "DEFAULT"
            and raw_name in (
                expected_version_node,
                f"{expected_version_node}{expected_default_suffix}",
            )
        ):
            vs = versym.get(sym_num)
            if expected_ver_idx is not None and vs is not None:
                if vs[1] or vs[0] not in (1, expected_ver_idx):
                    non_ocelot.append(f"{sym_type} {bind} {vis} {ndx} {raw_name} [versym={vs}]")
            continue

        # Every exported API symbol must be FUNC GLOBAL DEFAULT with numeric section index and @@<version_node>
        if raw_name.endswith(expected_default_suffix):
            base = raw_name[: -len(expected_default_suffix)]
            vs = versym.get(sym_num)
            versym_ok = (
                expected_ver_idx is not None
                and vs is not None
                and vs[0] == expected_ver_idx
                and not vs[1]
                and vs[2] == expected_version_node
            )
            if (
                base.startswith("bobcat_")
                and sym_type == "FUNC"
                and bind == "GLOBAL"
                and vis == "DEFAULT"
                and ndx.isdigit()
                and versym_ok
            ):
                defined_ocelot.add(base)
            else:
                non_ocelot.append(f"{sym_type} {bind} {vis} {ndx} {raw_name} [versym={vs}]")
        else:
            non_ocelot.append(f"{sym_type} {bind} {vis} {ndx} {raw_name}")

    has_valid_verdef = (expected_ver_idx is not None) and not version_errors
    return defined_ocelot, non_ocelot, sorted(set(bad_undef)), has_valid_verdef, version_errors


def discover_shared_libraries(build_dir: Path, required: bool) -> Tuple[List[Path], List[str]]:
    """Select one image of each configured library, including versioned sonames."""
    result: List[Path] = []
    errors: List[str] = []
    cache = build_dir / "CMakeCache.txt"
    config = cache.read_text(encoding="utf-8") if cache.is_file() else ""
    option = re.search(r"^BOBCAT_BUILD_SOFT_DECISION:BOOL=(.*)$", config, flags=re.M)
    value = option[1].strip().upper() if option else ""
    # CMake's if(<variable>) considers an arbitrary non-false value true.
    enabled = value not in {"", "0", "OFF", "NO", "FALSE", "N", "IGNORE", "NOTFOUND"} and not value.endswith("-NOTFOUND")
    for name in ("libbobcat", "libbobcat_soft_decision"):
        images = [path for pattern in (name + ".so*", name + ".dylib", name + ".*.dylib")
                  for path in sorted(build_dir.glob(pattern)) if path.is_file() or path.is_symlink()]
        if images:
            result.append(images[0])
        elif required and option and (name == "libbobcat" or enabled):
            errors.append(f"--require-shared missing configured {name} in {build_dir}")
    return result, errors


def audit_shared_lib(so_path: Path, source_dir: Path) -> Tuple[int, str, List[str]]:
    errors: List[str] = []
    if not so_path.exists():
        return 0, "", [f"Shared library {so_path} does not exist"]

    is_sd = "soft_decision" in so_path.name.lower()
    ver_node = EXPECTED_ELF_VERSION_NODE
    if is_sd:
        frozen_set = FROZEN_BOBCAT_SOFT_DECISION_EXPORTS
        map_path = source_dir / "src" / "soft_decision" / "bobcat_soft_decision.map"
        macho_exp_path = source_dir / "src" / "soft_decision" / "bobcat_soft_decision.exports"
        hdr_path = source_dir / "include" / "bobcat" / "soft_decision.h"
        exp_txt_path = source_dir / "abi" / "soft_decision_exports.txt"
    else:
        frozen_set = FROZEN_BOBCAT_FEC_EXPORTS
        map_path = source_dir / "src" / "fec" / "bobcat.map"
        macho_exp_path = source_dir / "src" / "fec" / "bobcat.exports"
        hdr_path = source_dir / "include" / "bobcat" / "bobcat.h"
        exp_txt_path = source_dir / "abi" / "exports.txt"

    if not map_path.is_file():
        return 0, ver_node, [f"Missing version map {map_path}"]
    if not hdr_path.is_file():
        return 0, ver_node, [f"Missing public header {hdr_path}"]

    exp_map, map_errs = parse_expected_map_symbols(map_path, ver_node)
    errors.extend(map_errs)
    if exp_map != frozen_set:
        errors.append(
            f"{map_path}: {ver_node} manifest drift vs frozen {len(frozen_set)}-symbol ABI! "
            f"missing={sorted(frozen_set - exp_map)}, "
            f"extra={sorted(exp_map - frozen_set)}"
        )

    if not exp_txt_path.is_file():
        errors.append(f"Missing pinned ABI inventory {exp_txt_path}")
    else:
        pinned_syms = {ln.strip() for ln in exp_txt_path.read_text(encoding="utf-8").splitlines() if ln.strip()}
        if pinned_syms != frozen_set:
            errors.append(f"{exp_txt_path}: ABI inventory drift vs frozen {len(frozen_set)}-symbol {ver_node} set")

    if not macho_exp_path.is_file():
        errors.append(f"Missing Mach-O export list {macho_exp_path}")
    else:
        macho_syms = {
            ln.strip()[1:] if ln.strip().startswith("_") else ln.strip()
            for ln in macho_exp_path.read_text(encoding="utf-8").splitlines()
            if ln.strip()
        }
        if macho_syms != frozen_set:
            errors.append(f"{macho_exp_path}: Mach-O exports drift vs frozen {len(frozen_set)}-symbol {ver_node} set")

    manifest_rules = {
        "cargo.toml": ("bindings", "rust"),
        "go.mod": ("bindings", "go"),
        "pyproject.toml": ("bindings", "python"),
        "setup.py": ("bindings", "python"),
    }
    for p in source_dir.rglob("*"):
        if ".git" in p.parts or any(part.startswith("build") for part in p.parts):
            continue
        low_name = p.name.lower()
        if low_name in manifest_rules:
            rel_parts = p.relative_to(source_dir).parts
            req_prefix = manifest_rules[low_name]
            if len(rel_parts) < 3 or rel_parts[:2] != req_prefix:
                errors.append(f"Forbidden package manifest outside bindings/{req_prefix[1]}/: {p}")

    hdr_syms = parse_header_c_exports(hdr_path)
    if hdr_syms != frozen_set:
        errors.append(
            f"{hdr_path}: {ver_node} header drift vs frozen {len(frozen_set)}-symbol ABI! "
            f"missing={sorted(frozen_set - hdr_syms)}, "
            f"extra={sorted(hdr_syms - frozen_set)}"
        )

    raw_magic = so_path.read_bytes()[:4]
    is_macho = raw_magic in (b"\xcf\xfa\xed\xfe", b"\xfe\xed\xfa\xcf", b"\xca\xfe\xba\xbe")
    if is_macho:
        nm_bin = pick_tool("llvm-nm-20", "llvm-nm", "llvm-nm-18", "nm")
        res = subprocess.run([nm_bin, "-gU", str(so_path)], check=True, capture_output=True, text=True)
        got_all, mo_errs = parse_macho_nm_exports(res.stdout)
        errors.extend(f"{so_path}: {e}" for e in mo_errs)
        if got_all != frozen_set:
            errors.append(
                f"{so_path}: Mach-O export mismatch: missing={sorted(frozen_set - got_all)}, "
                f"extra={sorted(got_all - frozen_set)}"
            )
        return len(got_all), f"Mach-O({ver_node})", errors

    readelf_bin = shutil.which("readelf")
    if not readelf_bin:
        return 0, ver_node, [f"{so_path}: 'readelf' tool not found; cannot verify ELF dynamic ABI"]
    dynsym_out = subprocess.run([readelf_bin, "--dyn-syms", "-W", str(so_path)], check=True, capture_output=True, text=True).stdout
    ver_out = subprocess.run([readelf_bin, "-V", "-W", str(so_path)], check=True, capture_output=True, text=True).stdout
    dyn_out = subprocess.run([readelf_bin, "-d", "-W", str(so_path)], check=True, capture_output=True, text=True).stdout
    soname = "libbobcat_soft_decision.so" if is_sd else "libbobcat.so"
    # Android packages require unversioned .so names. Both targets still
    # share the project SOVERSION and the same symbol version.
    cache = so_path.parent / "CMakeCache.txt"
    android = cache.is_file() and re.search(
        r"^(?:CMAKE_SYSTEM_NAME:[^=]+=Android|ANDROID_ABI:[^=]+=.+)$",
        cache.read_text(encoding="utf-8"), flags=re.M)
    if not android:
        soname += ".2"
    errors.extend(f"{so_path}: {err}" for err in check_soname(dyn_out, soname))
    got_syms, non_ocelot, bad_undef, has_verdef, ver_errs = parse_shared_readelf(dynsym_out, ver_out, ver_node)
    for ve in ver_errs:
        errors.append(f"{so_path}: ELF version metadata error: {ve}")
    if not has_verdef and not ver_errs:
        errors.append(f"{so_path}: missing valid {ver_node} version definition")
    if non_ocelot:
        errors.append(f"{so_path}: unexpected/malformed dynamic exports: {non_ocelot[:8]}")
    if bad_undef:
        errors.append(f"{so_path}: forbidden undefined C++ runtime imports: {bad_undef}")
    if got_syms != frozen_set:
        errors.append(
            f"{so_path}: {ver_node} symbol set mismatch: "
            f"missing={sorted(frozen_set - got_syms)}, "
            f"extra={sorted(got_syms - frozen_set)}"
        )
    return len(got_syms), f"@@{ver_node}", errors


# ============================================================================
# 7. Build Object Discovery & Linked-ELF Per-Symbol Tier Verification
# ============================================================================

def audit_objects(
    build_dir: Path,
    expected_objs: Sequence[Path],
    obj_flags: Dict[Path, Set[str]],
    *,
    max_stack_bytes: int = 12288,
    allow_o0_debug: bool = False,
) -> Tuple[int, Dict[str, List[Path]], Dict[str, Set[str]], List[str]]:
    errors: List[str] = []
    discovered: Set[Path] = set()
    for exp in expected_objs:
        if not exp.exists():
            errors.append(f"Missing compiled object {exp} listed in compile_commands.json (partial build?)")
        else:
            discovered.add(exp.resolve())

    if not discovered:
        for p in build_dir.rglob("bobcat*.o"):
            if "CMakeFiles" in p.parts:
                discovered.add(p.resolve())

    objs = sorted(discovered)
    if not objs:
        return 0, {}, {}, [f"No compiled Bobcat object files found under {build_dir}"]

    objdump_hdr_bin = pick_tool("llvm-objdump-20", "llvm-objdump", "objdump")
    objs_by_tier: Dict[str, List[Path]] = {}
    tier_flags: Dict[str, Set[str]] = {}

    for obj in objs:
        name = obj.name
        tier = classify_tu_tier(name)
        objs_by_tier.setdefault(tier, []).append(obj)
        flags = obj_flags.get(obj, set())
        tier_flags.setdefault(tier, set()).update(flags)

        opt_flags = {f for f in flags if f in ("-O1", "-O2", "-O3", "-Os", "-Oz", "-Ofast")}
        if allow_o0_debug and opt_flags:
            errors.append(f"{obj}: --allow-o0-debug cannot be used on optimized build ({sorted(opt_flags)})")
        is_o0_relaxed = allow_o0_debug and not opt_flags

        errors.extend(
            audit_su_for_obj(
                obj,
                max_stack_bytes=max_stack_bytes,
                require_su=True,
                allow_size_overflow=is_o0_relaxed,
            )
        )

        if tier == "SVE2":
            errors.extend(audit_obj_hygiene(obj, use_llvm=True))
            errors.extend(audit_sve2_leaf(obj))
            continue

        raw_magic = obj.read_bytes()[:4]
        if raw_magic == b"\x00asm" or tier == "WASM_SIMD128":
            errors.extend(
                audit_wasm_obj(
                    obj,
                    require_simd_ops=(tier == "WASM_SIMD128"),
                    max_stack_bytes=max_stack_bytes,
                    require_su=False,  # already checked above
                    allow_relaxed_simd=(tier == "WASM_SIMD128" and "-mrelaxed-simd" in flags),
                )
            )
            continue

        obj_hdr = subprocess.run([objdump_hdr_bin, "-h", str(obj)], check=True, capture_output=True, text=True)
        fmt_m = re.search(r"file format\s+([^\r\n]+)", obj_hdr.stdout, re.IGNORECASE)
        fmt_low = fmt_m.group(1).strip().lower() if fmt_m else ""
        if any(k in fmt_low for k in ("aarch64", "arm64")) or tier in ("NEON_V80", "NEON_PMULL", "NEON_DOTPROD", "NEON_SHA3"):
            errors.extend(
                audit_arm64_obj(
                    obj,
                    allow_crypto_pmull_aes=(tier in ("NEON_PMULL", "NEON_DOTPROD", "NEON_SHA3")),
                    allow_dotprod=(tier in ("NEON_DOTPROD", "NEON_SHA3")),
                    allow_sha3=(tier == "NEON_SHA3"),
                    check_q_spills=(not is_o0_relaxed),
                    forbid_all_simd=(tier in ("BASELINE", "SCALAR")),
                    max_stack_bytes=max_stack_bytes,
                    require_su=False,  # already checked above
                )
            )
            continue

        if "littlearm" in fmt_low or "elf32-arm" in fmt_low:
            errors.extend(audit_obj_hygiene(obj, use_llvm=True))
            continue

        is_x86_64 = any(k in fmt_low for k in ("x86-64", "x86_64", "amd64"))
        errors.extend(audit_obj_hygiene(obj))
        objdump_x86 = pick_tool("objdump", "llvm-objdump-20", "llvm-objdump")
        dis_raw = subprocess.run([objdump_x86, "-d", "-C", str(obj)], check=True, capture_output=True, text=True).stdout
        mnemonics, asm, fn_mnemonics = parse_disassembly_text(dis_raw)
        parsed_funcs = parse_x86_disassembly_funcs(dis_raw)
        errors.extend(
            check_x86_tu_isa_rules(
                str(obj),
                name,
                mnemonics,
                asm,
                fn_mnemonics,
                parsed_funcs,
                is_x86_64=is_x86_64,
                allow_avx2_aesni=("-maes" in flags),
                allow_avx512_aesni=("-maes" in flags),
                allow_avx512_vpclmul=("-mvpclmulqdq" in flags),
                allow_avx512_cd=("-mavx512cd" in flags),
                allow_fma=("-mfma" in flags),
                allow_avx512_vnni=("-mavx512vnni" in flags),
                check_zmm_spills=(not is_o0_relaxed),
            )
        )
    return len(objs), objs_by_tier, tier_flags, errors


MACHO64_LE = b"\xcf\xfa\xed\xfe"
ANY_MACHO_MAGICS = (
    b"\xcf\xfa\xed\xfe",
    b"\xfe\xed\xfa\xcf",
    b"\xce\xfa\xed\xfe",
    b"\xfe\xed\xfa\xce",
    b"\xca\xfe\xba\xbe",
    b"\xbe\xba\xfe\xca",
    b"\xca\xfe\xba\xbf",
    b"\xbf\xba\xfe\xca",
)


def build_symbol_tier_map(objs_by_tier: Dict[str, List[Path]], errors: List[str]) -> Dict[str, str]:
    sym_to_tier: Dict[str, str] = {}
    norm_to_tier: Dict[str, str] = {}
    nm_bin = pick_tool("nm", "llvm-nm-20", "llvm-nm")
    for tier, objs in objs_by_tier.items():
        if tier == "WASM_SIMD128":
            continue
        for obj in objs:
            macho = obj.read_bytes()[:4] == MACHO64_LE
            # Match llvm-objdump's raw Mach-O labels, excluding section markers.
            cmd = ([pick_tool("llvm-nm-20", "llvm-nm", "llvm-nm-18", "nm"), "-U"]
                   if macho else [nm_bin, "-C", "--defined-only"])
            nm_out = subprocess.run([*cmd, str(obj)], check=True, capture_output=True, text=True).stdout
            for line in nm_out.splitlines():
                parts = line.split(None, 2)
                if len(parts) == 3 and parts[1] in ("T", "t", "W", "w"):
                    sym = parts[2]
                    if sym.startswith(".L") or (macho and re.fullmatch(r"ltmp\d+", sym)):
                        continue
                    prev = sym_to_tier.get(sym)
                    if prev is not None and prev != tier:
                        errors.append(f"Symbol '{sym}' defined in conflicting ISA tiers: {prev} vs {tier}")
                        continue
                    nsym = normalize_clone_name(sym)
                    nprev = norm_to_tier.get(nsym)
                    if nprev is not None and nprev != tier:
                        errors.append(f"Symbol '{sym}' (canonical '{nsym}') defined in conflicting ISA tiers: {nprev} vs {tier}")
                        continue
                    sym_to_tier[sym] = tier
                    norm_to_tier[nsym] = tier
    return sym_to_tier


def verify_linked_elf(elf_path: Path) -> Optional[str]:
    if not elf_path.is_file():
        return f"linked ELF does not exist: {elf_path}"
    raw = elf_path.read_bytes()[:20]
    if len(raw) < 20 or raw[:4] != b"\x7fELF":
        return f"not an ELF file: {elf_path}"
    if raw[4] != 2 or raw[5] != 1:
        return f"expected 64-bit little-endian ELF: {elf_path}"
    e_type, e_machine = struct.unpack_from("<HH", raw, 16)
    if e_type not in (2, 3):  # ET_EXEC=2, ET_DYN=3
        return f"expected ET_EXEC/ET_DYN linked ELF, got e_type={e_type} (ET_REL rejected)"
    if e_machine not in (62, 183):  # EM_X86_64, EM_AARCH64
        return f"expected x86-64 or AArch64 linked ELF, got e_machine={e_machine}"
    return None


def audit_disassembly_by_symbol_tier(
    label: str,
    dis_text: str,
    sym_to_tier: Dict[str, str],
    errors: List[str],
    *,
    default_unmapped_tier: str = "BASELINE",
    tier_flags: Optional[Dict[str, Set[str]]] = None,
) -> Tuple[int, int]:
    norm_to_tier: Dict[str, str] = {}
    ambiguous_norms: Set[str] = set()
    for k, t in sym_to_tier.items():
        nk = normalize_clone_name(k)
        prev = norm_to_tier.get(nk)
        if prev is not None and prev != t:
            ambiguous_norms.add(nk)
            errors.append(f"{label}: ambiguous canonical symbol ownership for '{nk}': {prev} vs {t}")
        else:
            norm_to_tier[nk] = t

    tf = tier_flags or {}
    allow_avx2_aesni = "-maes" in tf.get("AVX2", set())
    allow_avx512_aesni = "-maes" in tf.get("AVX512", set())
    allow_avx512_vpclmul = "-mvpclmulqdq" in tf.get("AVX512", set())
    allow_avx512_cd = "-mavx512cd" in (tf.get("AVX512", set()) | tf.get("AVX512_GFNI", set()))
    allow_fma_by_tier = {t: ("-mfma" in fl) for t, fl in tf.items()}
    allow_vnni = "-mavx512vnni" in (tf.get("AVX512", set()) | tf.get("AVX512_GFNI", set()))

    cur_sec = ".text"
    cur_sym = ""
    insn_count = 0
    leaks = 0
    for line in dis_text.splitlines():
        ms = X86_SEC_HDR_RE.match(line.strip())
        if ms:
            cur_sec = ms.group(1)
            cur_sym = ""
            continue
        mh = X86_SYM_HDR_RE.match(line.strip())
        if mh and "\t" not in line:
            cur_sym = mh.group(1)
            continue
        if cur_sec.startswith(".plt") and cur_sym.endswith("@plt"):
            continue
        if cur_sym not in sym_to_tier:
            if (cur_sym == "_init" and cur_sec == ".init") or (cur_sym == "_fini" and cur_sec == ".fini"):
                continue
            if cur_sym in CRT_TEXT_SKIP_SYMS and cur_sec == ".text":
                continue
        mi = X86_INSN_GNU_RE.match(line) or X86_INSN_LLVM_RE.match(line)
        if not mi:
            continue
        hex_bytes = mi.group(2).strip().lower()
        raw_code = mi.group(3).strip()
        code = re.split(r"\s*(?:#|//)\s*", raw_code, maxsplit=1)[0].strip()
        code = " ".join(code.split())
        if not code:
            continue
        mnem = code.split()[0].lower()
        insn_count += 1
        tier = resolve_symbol_tier(cur_sym, sym_to_tier, norm_to_tier, ambiguous_norms, default_unmapped_tier)
        reason = check_x86_single_insn(
            tier,
            mnem,
            code,
            hex_bytes,
            is_x86_64=True,
            allow_avx2_aesni=allow_avx2_aesni,
            allow_avx512_aesni=allow_avx512_aesni,
            allow_avx512_vpclmul=allow_avx512_vpclmul,
            allow_avx512_cd=allow_avx512_cd,
            allow_fma=allow_fma_by_tier.get(tier, False),
            allow_avx512_vnni=allow_vnni,
        )
        if reason is not None:
            leaks += 1
            if leaks <= 5:
                errors.append(f"{label}: {reason} in <{cur_sym}>: {line.strip()}")
    return insn_count, leaks


def audit_arm64_linked_disassembly(
    label: str, dis: str, sym_to_tier: Dict[str, str], errors: List[str], *, is_library_so: bool, macho: bool = False,
) -> int:
    """Check linked code with the same ISA rules as the originating objects."""
    normalized = {normalize_clone_name(k): v for k, v in sym_to_tier.items()}
    count = 0
    # Unmapped test harness code may use ordinary ASIMD and save vectors.
    default = "BASELINE" if is_library_so else "HOST_BASELINE"
    parts = re.split(r"(?m)^[0-9a-fA-F]+ <(.+)>:$", dis)
    seen_neon = False
    for sym, body in zip(parts[1::2], parts[2::2]):
        tier = resolve_symbol_tier(sym, sym_to_tier, normalized, set(), default)
        # Apple test harnesses may use host-only instructions. Count only
        # linked Bobcat bodies in them. Audit all unmapped library text.
        if macho and tier == "HOST_BASELINE":
            continue
        mnemonics, asm, _ = parse_disassembly_text(body)
        if tier == "NEON_V80" and mnemonics:
            seen_neon = True
        count += len(mnemonics)
        if tier == "SVE2" and not macho:
            errors.extend(check_sve2_disassembly(f"{label}: <{sym}>", asm, whole_object=False))
            continue
        errors.extend(check_arm64_disassembly_rules(
            f"{label}: <{sym}>", mnemonics, asm,
            allow_crypto_pmull_aes=tier in ("NEON_PMULL", "NEON_DOTPROD", "NEON_SHA3"),
            allow_dotprod=tier in ("NEON_DOTPROD", "NEON_SHA3"),
            allow_sha3=tier == "NEON_SHA3",
            check_q_spills=tier != "HOST_BASELINE",
            forbid_all_simd=tier in ("BASELINE", "SCALAR"),
        ))
    if is_library_so and "NEON_V80" in sym_to_tier.values() and not seen_neon:
        errors.append(f"{label}: missing linked NEON instructions")
    return count


def audit_linked_macho(path: Path, tiers: Dict[str, str], errors: List[str], library: bool) -> int:
    header = path.read_bytes()[:16]
    # Thin little-endian CPU_TYPE_ARM64, MH_DYLIB or MH_EXECUTE.
    if (len(header) != 16 or header[:4] != MACHO64_LE
            or struct.unpack_from("<I", header, 4)[0] != 0x0100000c
            or struct.unpack_from("<I", header, 12)[0] != (6 if library else 2)):
        errors.append(f"{path}: expected a linked arm64 Mach-O {'dylib' if library else 'executable'}")
        return 0
    objdump = pick_tool("llvm-objdump-20", "llvm-objdump", "llvm-objdump-18", "objdump")
    dis = subprocess.run([objdump, "-d", "--section=__text", str(path)],
                         check=True, capture_output=True, text=True).stdout
    count = audit_arm64_linked_disassembly(
        path.name, dis, tiers, errors, is_library_so=library, macho=True)
    # Pure layout tests or dynamic consumers may contain no library bodies.
    if (library and not count) or not re.search(r"(?m)^[0-9a-fA-F]+ <.+>:$", dis):
        errors.append(f"{path}: missing linked Bobcat code or ISA symbols")
    return count


def audit_linked_elf(
    elf_path: Path,
    sym_to_tier: Dict[str, str],
    tier_flags: Dict[str, Set[str]],
    errors: List[str],
    *,
    is_library_so: bool,
) -> int:
    elf_err = verify_linked_elf(elf_path)
    if elf_err is not None:
        errors.append(f"{elf_path.name}: {elf_err}")
        return 0
    objdump_bin = pick_tool("objdump", "llvm-objdump-20", "llvm-objdump")
    dis = subprocess.run(
        [objdump_bin, "-d", "-C", "--show-raw-insn", "--insn-width=16", str(elf_path)],
        check=True,
        capture_output=True,
        text=True,
    ).stdout
    if struct.unpack_from("<H", elf_path.read_bytes(), 18)[0] == 183:
        count = audit_arm64_linked_disassembly(
            elf_path.name, dis, sym_to_tier, errors, is_library_so=is_library_so,
        )
        if not count:
            errors.append(f"{elf_path.name}: decoded 0 AArch64 instructions in linked ELF")
        return count
    default_tier = "BASELINE" if is_library_so else "HOST_BASELINE"
    insn_count, _ = audit_disassembly_by_symbol_tier(
        elf_path.name,
        dis,
        sym_to_tier,
        errors,
        default_unmapped_tier=default_tier,
        tier_flags=tier_flags,
    )
    if insn_count == 0:
        errors.append(f"{elf_path.name}: decoded 0 machine instructions in linked ELF")
    return insn_count


# ============================================================================
# 8. Assert-Free Built-In Self-Test Suite (Runs 100% Under python3 -O!)
# ============================================================================

def run_selftest() -> None:
    failures: List[str] = []

    def expect(cond: bool, msg: str) -> None:
        if not cond:
            failures.append(msg)

    # 1. ARM64 baseline v8.0 vs runtime-gated neon_pmull fixtures
    good_v80 = (
        "0000000000000000 <neon_v80_ok>:\n"
        "       0:\t0e210400\teor\tv0.16b, v0.16b, v5.16b\n"
        "       4:\t0ee1e000\tpmull\tv0.8h, v0.8b, v5.8b\n"
        "       8:\t4ee1e000\tpmull2\tv0.8h, v0.16b, v5.16b\n"
        "       c:\t6dba7bfd\tstp\td8, d9, [sp, #-16]!\n"
        "      10:\td65f03c0\tret\n"
    )
    m_ok, a_ok, _ = parse_disassembly_text(good_v80)
    expect(not check_arm64_disassembly_rules("good_v80", m_ok, a_ok, allow_crypto_pmull_aes=False),
           "good_v80 falsely rejected")

    good_macho_v80 = (
        "_neon_v80_macho_ok:\n"
        "       0:\t0e210400\teor.16b\tv0, v0, v5\n"
        "       4:\t0ee1e000\tpmull.8h\tv0, v0, v5\n"
        "       8:\td65f03c0\tret\n"
    )
    m_mo, a_mo, _ = parse_disassembly_text(good_macho_v80)
    expect(not check_arm64_disassembly_rules("good_macho_v80", m_mo, a_mo, allow_crypto_pmull_aes=False),
           "good_macho_v80 falsely rejected")

    # Crypto PMULL64 + AESE/AESMC must FAIL on neon_v80 and PASS on neon_pmull!
    crypto_pmull_aes = (
        "0000000000000000 <neon_pmull_ok>:\n"
        "       0:\t0ee1e000\tpmull\tv0.1q, v0.1d, v5.1d\n"
        "       4:\t4ee1e000\tpmull2\tv0.1q, v0.2d, v5.2d\n"
        "       8:\t4e284820\taese\tv0.16b, v5.16b\n"
        "       c:\t4e286800\taesmc\tv0.16b, v0.16b\n"
        "      10:\td65f03c0\tret\n"
    )
    m_cr, a_cr, _ = parse_disassembly_text(crypto_pmull_aes)
    expect(bool(check_arm64_disassembly_rules("v80_rejects_crypto", m_cr, a_cr, allow_crypto_pmull_aes=False)),
           "neon_v80 failed to reject Crypto pmull.1q / aese")
    expect(not check_arm64_disassembly_rules("pmull_allows_crypto", m_cr, a_cr, allow_crypto_pmull_aes=True),
           "neon_pmull falsely rejected legitimate Crypto pmull.1q / aese / aesmc")

    expect(classify_tu_tier("osd_kernels_neon_v80.cpp.o") == "NEON_V80", "classify NEON_V80 failed")
    expect(classify_tu_tier("osd_kernels_neon_pmull.cpp.o") == "NEON_PMULL", "classify NEON_PMULL failed")
    expect(classify_tu_tier("osd_kernels_neon_dotprod.cpp.o") == "NEON_DOTPROD", "classify NEON_DOTPROD failed")
    expect(classify_tu_tier("osd_kernels_neon_sha3.cpp.o") == "NEON_SHA3", "classify NEON_SHA3 failed")

    arm_dp_dis = (
        "0000000000000000 <neon_dotprod_ok>:\n"
        "       0:\t4e829420\tsdot\tv0.4s, v5.16b, v6.16b\n"
        "       4:\t6e829420\tudot\tv0.4s, v5.16b, v6.16b\n"
        "       8:\td65f03c0\tret\n"
    )
    m_dp, a_dp, _ = parse_disassembly_text(arm_dp_dis)
    expect(bool(check_arm64_disassembly_rules("v80_rejects_dp", m_dp, a_dp, allow_crypto_pmull_aes=False)),
           "neon_v80 failed to reject sdot/udot")
    expect(bool(check_arm64_disassembly_rules("pmull_rejects_dp", m_dp, a_dp, allow_crypto_pmull_aes=True)),
           "neon_pmull failed to reject sdot/udot")
    expect(not check_arm64_disassembly_rules("dp_allows_dp", m_dp, a_dp, allow_crypto_pmull_aes=True, allow_dotprod=True),
           "neon_dotprod falsely rejected sdot/udot")

    arm_sha3_dis = (
        "0000000000000000 <neon_sha3_ok>:\n"
        "       0:\tce020c20\teor3\tv0.16b, v5.16b, v6.16b, v3.16b\n"
        "       4:\tce220c20\tbcax\tv0.16b, v5.16b, v6.16b, v3.16b\n"
        "       8:\t6e829420\tudot\tv0.4s, v5.16b, v6.16b\n"
        "       c:\td65f03c0\tret\n"
    )
    m_s3, a_s3, _ = parse_disassembly_text(arm_sha3_dis)
    expect(bool(check_arm64_disassembly_rules("dp_rejects_sha3", m_s3, a_s3, allow_crypto_pmull_aes=True, allow_dotprod=True)),
           "neon_dotprod failed to reject eor3/bcax")
    expect(not check_arm64_disassembly_rules("sha3_allows_sha3", m_s3, a_s3, allow_crypto_pmull_aes=True, allow_dotprod=True, allow_sha3=True),
           "neon_sha3 falsely rejected eor3/bcax/udot")
    m_i8, a_i8, _ = parse_disassembly_text("0000000000000000 <f>:\n   0:\t4e82a420\tsmmla\tv0.4s, v5.16b, v6.16b\n")
    expect(bool(check_arm64_disassembly_rules("sha3_rejects_i8mm", m_i8, a_i8, allow_crypto_pmull_aes=True, allow_dotprod=True, allow_sha3=True)),
           "neon_sha3 failed to reject I8MM smmla")

    bad_arm_common = [
        ("q_spill_fp", "0000000000000000 <f>:\n   0:\tadbf6fbc\tstp\tq28, q27, [x29, #-192]\n"),
        ("q_spill_sp", "0000000000000000 <f>:\n   0:\t3d8007e0\tstr\tq0, [sp, #16]\n"),
        ("q_spill_stnp", "0000000000000000 <f>:\n   0:\tac0007e0\tstnp\tq0, q1, [sp]\n"),
        ("q_spill_st1", "0000000000000000 <f>:\n   0:\t4c007fe0\tst1\t{ v0.16b }, [sp]\n"),
        ("q_spill_macho_st1", "_f:\n       0:\t4c007fe0\tst1.16b\t{ v0 }, [sp]\n"),
        ("q_spill_macho_ld1", "_f:\n       0:\t4c407fe1\tld1.16b\t{ v5 }, [sp]\n"),
        ("macho_eor3", "_f:\n       0:\tce020820\teor3.16b\tv0, v5, v6, v3\n"),
        ("sha3_xar", "0000000000000000 <f>:\n   0:\tce821c20\txar\tv0.2d, v5.2d, v6.2d, #7\n"),
        ("fp16_vec", "0000000000000000 <f>:\n   0:\t0e411400\tfadd\tv0.8h, v0.8h, v5.8h\n"),
        ("fp16_scalar_h", "0000000000000000 <f>:\n   0:\t1e612800\tfadd\th0, h1, h2\n"),
        ("sve_zreg", "0000000000000000 <f>:\n   0:\t04a13000\teor\tz0.d, z0.d, z1.d\n"),
        ("sme_addsvl", "0000000000000000 <f>:\n   0:\t04215820\taddsvl\tx0, x1, #1\n"),
        ("lse_cas", "0000000000000000 <f>:\n   0:\t88a17c02\tcas\tw1, w2, [x0]\n"),
        ("llvm_unknown", "0000000000000000 <f>:\n       0: 00000000     \t<unknown>\n"),
        ("gnu_dot_inst", "0000000000000000 <f>:\n   0:\t00000000\t.inst\t0x00000000\n"),
    ]
    for name, txt in bad_arm_common:
        mn, asmt, _ = parse_disassembly_text(txt)
        expect(bool(check_arm64_disassembly_rules(name, mn, asmt, allow_crypto_pmull_aes=False)),
               f"neon_v80 missed forbidden fixture '{name}'")
        expect(bool(check_arm64_disassembly_rules(name, mn, asmt, allow_crypto_pmull_aes=True)),
               f"neon_pmull missed forbidden fixture '{name}'")

    # Baseline -mgeneral-regs-only ARM64 must reject NEON vector arithmetic while accepting GPRs
    arm_base_bad = "0000000000000000 <f>:\n   0:\t0e210400\teor\tv0.16b, v0.16b, v5.16b\n"
    m_ab, a_ab, _ = parse_disassembly_text(arm_base_bad)
    expect(bool(check_arm64_disassembly_rules("arm_base_bad", m_ab, a_ab, forbid_all_simd=True)),
           "ARM64 baseline failed to reject NEON eor v0.16b")
    arm_base_ok = (
        "0000000000000000 <f>:\n"
        "   0:\tca010000\teor\tx0, x0, x1\n"
        "   4:\t14000002\tb\t0xc <f+0xc>\n"
        "   8:\td65f03c0\tret\n"
    )
    m_ao, a_ao, _ = parse_disassembly_text(arm_base_ok)
    expect(not check_arm64_disassembly_rules("arm_base_ok", m_ao, a_ao, forbid_all_simd=True),
           "ARM64 baseline falsely rejected pure GPR eor/b/ret")

    linked = (
        "00000000 <core>:\n   0:\tb40006a4\tcbz\tx4, d4 <core+0xd4>\n"
        "   4:\t54000560\tb.eq\tb0 <core+0xb0>\n" + arm_base_bad
    )
    arm_errors: List[str] = []
    count = audit_arm64_linked_disassembly(
        "linked", linked, {"f": "NEON_V80"}, arm_errors, is_library_so=True)
    expect(count == 3 and not arm_errors, f"bad ARM64 symbol ownership: {arm_errors}")
    audit_arm64_linked_disassembly("linked", linked, {"f": "SCALAR"}, arm_errors, is_library_so=False)
    expect(len(arm_errors) == 1 and "<f>" in arm_errors[0], "linked ARM64 scalar SIMD leak missed")

    sve = "00000000 <leaf>:\n   0:\t04a13000\teor\tz0.d, z0.d, z1.d\n"
    for tier in ("SVE2", "NEON_V80", "SCALAR"):
        arm_errors = []
        audit_arm64_linked_disassembly("linked", sve, {"leaf": tier}, arm_errors, is_library_so=True)
        expect(bool(arm_errors) == (tier != "SVE2"), f"bad linked SVE2 ownership for {tier}")
    for bad in ("str\tq0, [sp]", "bl\t8 <other>", "smstart"):
        arm_errors = []
        audit_arm64_linked_disassembly(
            "linked", sve + f"   4:\t00000000\t{bad}\n", {"leaf": "SVE2"}, arm_errors, is_library_so=True)
        expect(bool(arm_errors), f"missed forbidden linked SVE2 instruction: {bad}")

    # The Mach-O symbol map uses raw names, including the external prefix.
    mo_dis = ("00000000 <_core>:\n  0:\td65f03c0\tret\n"
              "00000004 <_leaf>:\n  4:\t4e221c20\tand.16b\tv0, v5, v6\n")
    mo_errors: List[str] = []
    count = audit_arm64_linked_disassembly(
        "dylib", mo_dis, {"_leaf": "NEON_V80"}, mo_errors, is_library_so=True, macho=True)
    expect(count == 2 and not mo_errors, f"bad Mach-O symbol ownership: {mo_errors}")
    for library in (True, False):
        mo_errors = []
        audit_arm64_linked_disassembly(
            "macho", mo_dis, {"_leaf": "SCALAR"}, mo_errors, is_library_so=library, macho=True)
        expect(any("<_leaf>" in e for e in mo_errors), "linked Mach-O scalar SIMD leak missed")
        mo_errors = []
        audit_arm64_linked_disassembly(
            "macho", mo_dis + "  8:\t3d8003e0\tstr\tq0, [sp]\n",
            {"_leaf": "NEON_V80"}, mo_errors, is_library_so=library, macho=True)
        expect(any("<_leaf>" in e for e in mo_errors), "linked Mach-O stack spill missed")
    with tempfile.TemporaryDirectory() as td:
        for bad_hdr in (
            MACHO64_LE + struct.pack("<III", 0x01000007, 3, 2),
            b"\xca\xfe\xba\xbe" + b"\x00" * 12,
        ):
            bad_p = Path(td) / "test_bad_macho"
            bad_p.write_bytes(bad_hdr)
            bad_e: List[str] = []
            expect(audit_linked_macho(bad_p, {}, bad_e, False) == 0 and bool(bad_e),
                   "non-arm64/universal Mach-O failed to fail closed")

    # 2. x86-64 per-tier isolation (BASELINE, SCALAR, SSSE3, AVX2, AVX2_GFNI, AVX512, AVX512_GFNI)
    expect(check_x86_single_insn("BASELINE", "pxor", "pxor %xmm0, %xmm0", "66 0f ef c0") is not None,
           "BASELINE missed SSE2 pxor leak")
    expect(check_x86_single_insn("SCALAR", "popcnt", "popcnt %rdi, %rax", "f3 48 0f b8 c7") is not None,
           "SCALAR missed popcnt leak")
    expect(check_x86_single_insn("SCALAR", "movq", "movq %rax, %rbx", "48 89 c3") is None,
           "SCALAR falsely rejected movq")
    expect(check_x86_single_insn("SSSE3", "pshufb", "pshufb %xmm1, %xmm0", "66 0f 38 00 c1") is None,
           "SSSE3 falsely rejected pshufb")
    expect(check_x86_single_insn("SSSE3", "pclmulqdq", "pclmulqdq $0x0, %xmm1, %xmm0", "66 0f 3a 44 c1 00") is not None,
           "SSSE3 missed pclmulqdq leak")
    expect(check_x86_single_insn("SSSE3", "pblendvb", "pblendvb %xmm0, %xmm1, %xmm2", "66 0f 38 10 d1") is not None,
           "SSSE3 missed SSE4.1 pblendvb leak")
    expect(check_x86_single_insn("AVX2", "vpshufb", "vpshufb %ymm1, %ymm0, %ymm2", "c4 e2 7d 00 d1") is None,
           "AVX2 falsely rejected 256b vpshufb")
    expect(check_x86_single_insn("AVX2", "vgf2p8affineqb", "vgf2p8affineqb $0x0, %ymm1, %ymm0, %ymm2", "c4 e3 7d ce d1 00") is not None,
           "AVX2 missed vgf2p8affineqb leak")
    expect(check_x86_single_insn("AVX2", "pext", "pext %rsi, %rdi, %rax", "c4 e2 c2 f5 c6") is not None,
           "AVX2 missed BMI2 pext leak")
    expect(check_x86_single_insn("AVX2_GFNI", "vgf2p8affineqb", "vgf2p8affineqb $0x0, %ymm1, %ymm0, %ymm2", "c4 e3 7d ce d1 00") is None,
           "AVX2_GFNI falsely rejected VEX vgf2p8affineqb")
    expect(check_x86_single_insn("AVX2_GFNI", "vgf2p8mulb", "vgf2p8mulb %ymm1, %ymm0, %ymm2", "c4 e2 7d cf d1") is None,
           "AVX2_GFNI falsely rejected VEX vgf2p8mulb")
    expect(check_x86_single_insn("AVX2_GFNI", "vgf2p8affineqb", "vgf2p8affineqb $0x0, %xmm1, %xmm0, %xmm2", "62 f3 7d 08 ce d1 00") is not None,
           "AVX2_GFNI missed EVEX-encoded vgf2p8affineqb leak")
    expect(check_x86_single_insn("AVX512", "vpmaxsq", "vpmaxsq %zmm1, %zmm0, %zmm2", "62 f2 fd 48 3d d1") is None,
           "AVX512 falsely rejected AVX512F vpmaxsq")
    expect(check_x86_single_insn("AVX512", "vgf2p8affineqb", "vgf2p8affineqb $0x0, %zmm1, %zmm0, %zmm2", "62 f3 fd 48 ce d1 00") is not None,
           "AVX512 missed GFNI leak")
    # The word-sized OR test is AVX-512F. Byte OR tests and both
    # byte and word KTEST instructions require AVX-512DQ.
    for tier in ("AVX512", "AVX512_GFNI"):
        expect(check_x86_single_insn(tier, "kortestw", "kortestw %k1, %k0", "c5 f8 98 c1") is None,
               f"{tier} rejected AVX512F kortestw")
        for mnemonic, code in (("kortestb", "c5 f9 98 c1"), ("ktestw", "c5 f8 99 c1")):
            expect(check_x86_single_insn(tier, mnemonic, mnemonic + " %k1, %k0", code) is not None,
                   f"{tier} missed AVX512DQ {mnemonic}")
    for tier in ("SCALAR", "SSSE3", "AVX2", "AVX2_GFNI"):
        expect(check_x86_single_insn(tier, "kortestw", "kortestw %k1, %k0", "c5 f8 98 c1") is not None,
               f"{tier} missed AVX512F kortestw")
    expect(check_x86_single_insn("AVX512", "kmovb", "kmovb %k1, %eax", "c5 f9 93 c1") is not None,
           "AVX512 missed AVX512DQ kmovb leak")
    expect(check_x86_single_insn("AVX512_GFNI", "vgf2p8mulb", "vgf2p8mulb %zmm1, %zmm0, %zmm2", "62 f2 7d 48 cf d1") is None,
           "AVX512_GFNI falsely rejected EVEX vgf2p8mulb")
    expect(check_x86_single_insn("AVX512_GFNI", "vgf2p8affineinvqb", "vgf2p8affineinvqb $0x0, %zmm1, %zmm0, %zmm2", "62 f3 fd 48 cf d1 00") is None,
           "AVX512_GFNI falsely rejected EVEX vgf2p8affineinvqb")
    expect(check_x86_single_insn("AVX512_GFNI", "vaesenc", "vaesenc %zmm1, %zmm0, %zmm0", "62 f2 7d 48 dc c1") is not None,
           "AVX512_GFNI missed VAES leak")
    expect(check_x86_single_insn("AVX512_GFNI", "vpopcntq", "vpopcntq %zmm0, %zmm1", "62 f2 fd 48 55 c8") is not None,
           "AVX512_GFNI missed VPOPCNTDQ leak")

    # 3. Greedy C++ template symbol header + hot-loop ZMM stack spill fixtures
    tmpl_dis = (
        "0000000000000000 <ocelot::detail::gf64_mul_batch<8u>(unsigned long*)>:\n"
        "       0:\t48 89 e5\tmovq %rsp,%rbp\n"
        "      10:\t62 f1 7d 48 ef c1\tvpxorq %zmm1,%zmm2,%zmm0\n"
        "      18:\t62 f1 6d 48 ef eb\tvpxorq %zmm3,%zmm4,%zmm5\n"
        "      20:\t62 f1 fd 48 7f 6c 24 01\tvmovdqa64 %zmm5,0x40(%rsp)\n"
        "      28:\t75 e6\tjne 10 <ocelot::detail::gf64_mul_batch<8u>(unsigned long*)+0x10>\n"
    )
    pf_tmpl = parse_x86_disassembly_funcs(tmpl_dis)
    expect(len(pf_tmpl) == 1 and pf_tmpl[0][0] == "ocelot::detail::gf64_mul_batch<8u>(unsigned long*)",
           f"template header truncated: {pf_tmpl[0][0] if pf_tmpl else None}")
    expect(len(scan_avx512_hot_loop_zmm_spills(pf_tmpl)) == 1, "missed ZMM stack spill in template function")

    enclosing_call_loop_dis = (
        "0000000000000000 <outer_call_loop_spill>:\n"
        "       0:\t48 83 ec 88\tsub $0x88,%rsp\n"
        "      10:\t62 f2 7d 48 78 d8\tvpbroadcastb %eax,%zmm3\n"
        "      20:\t62 f1 7d 48 ef c3\tvpxorq %zmm3,%zmm0,%zmm0\n"
        "      28:\t75 f6\tjne 20 <outer_call_loop_spill+0x20>\n"
        "      30:\t62 f1 fe 48 7f 9c 24 b0 00 00 00\tvmovdqu64 %zmm3,0xb0(%rsp)\n"
        "      40:\te8 00 00 00 00\tcallq 45 <outer_call_loop_spill+0x45>\n"
        "      48:\t62 f1 fe 48 6f 9c 24 b0 00 00 00\tvmovdqu64 0xb0(%rsp),%zmm3\n"
        "      58:\t75 b6\tjne 10 <outer_call_loop_spill+0x10>\n"
    )
    expect(
        len(scan_avx512_hot_loop_zmm_spills(parse_x86_disassembly_funcs(enclosing_call_loop_dis))) == 2,
        "missed ZMM spill/reload inside enclosing call-bearing outer loop",
    )

    non_fp_rbp_dis = (
        "0000000000000000 <clang_rbp_ptr>:\n"
        "       0:\t48 89 6c 24 c8\tmovq %rbp,-0x38(%rsp)\n"
        "       5:\t48 8b 6c 24 38\tmov 0x38(%rsp),%rbp\n"
        "      10:\t62 f1 7d 48 ef c1\tvpxorq %zmm1,%zmm2,%zmm0\n"
        "      18:\t62 f1 6d 48 ef eb\tvpxorq %zmm3,%zmm4,%zmm5\n"
        "      20:\t62 f1 fd 48 7f 45 00\tvmovdqa64 %zmm0,0x0(%rbp)\n"
        "      28:\t75 e6\tjne 10 <clang_rbp_ptr+0x10>\n"
    )
    expect(not scan_avx512_hot_loop_zmm_spills(parse_x86_disassembly_funcs(non_fp_rbp_dis)),
           "callee-save rbp stack-arg pointer store falsely flagged as ZMM spill")

    one_op_zmm_loop = (
        "0000000000000000 <one_op_zmm_spill>:\n"
        "      10:\t62 f1 fe 48 7f 44 24 ff\tvmovdqu64 %zmm0,-0x40(%rsp)\n"
        "      18:\t62 f1 fd 48 d4 c1\tvpaddq %zmm1,%zmm0,%zmm0\n"
        "      20:\t62 f1 fe 48 6f 44 24 ff\tvmovdqu64 -0x40(%rsp),%zmm0\n"
        "      28:\t75 e6\tjne 10 <one_op_zmm_spill+0x10>\n"
    )
    expect(len(scan_avx512_hot_loop_zmm_spills(parse_x86_disassembly_funcs(one_op_zmm_loop))) == 2,
           "missed 1-compute-op ZMM loop spill/reload")

    # 3b. Whole-function macro-unrolled ZMM spills, fused EVEX stack reloads, and redzone spills (P0-B3)
    unrolled_fused_dis = (
        "0000000000000000 <golay_unrolled_fused_spill>:\n"
        "       0:\t48 89 e5\tmovq %rsp,%rbp\n"
        "      10:\t62 f1 fd 48 7f 44 24 10\tvmovdqa64 %zmm0,0x400(%rsp)\n"
        "      18:\t62 f1 05 48 fd 6c 24 10\tvpaddw 0x400(%rsp),%zmm15,%zmm5\n"
        "      20:\tc3\tretq\n"
    )
    expect(len(scan_avx512_hot_loop_zmm_spills(parse_x86_disassembly_funcs(unrolled_fused_dis))) == 2,
           "missed whole-function fused EVEX %rsp spill/reload")

    unrolled_vmov_dis = (
        "0000000000000000 <golay_unrolled_3slot_spill>:\n"
        "      10:\t62 f1 fe 48 7f 44 24 01\tvmovdqu64 %zmm0,0x40(%rsp)\n"
        "      18:\t62 f1 fe 48 7f 4c 24 02\tvmovdqu64 %zmm1,0x80(%rsp)\n"
        "      20:\t62 f1 fe 48 7f 54 24 03\tvmovdqu64 %zmm2,0xc0(%rsp)\n"
        "      28:\t62 f1 7d 48 ef db\tvpxorq %zmm3,%zmm0,%zmm3\n"
        "      30:\t62 f1 fe 48 6f 44 24 01\tvmovdqu64 0x40(%rsp),%zmm0\n"
        "      38:\t62 f1 fe 48 6f 4c 24 02\tvmovdqu64 0x80(%rsp),%zmm1\n"
        "      40:\t62 f1 fe 48 6f 54 24 03\tvmovdqu64 0xc0(%rsp),%zmm2\n"
        "      48:\tc3\tretq\n"
    )
    expect(len(scan_avx512_hot_loop_zmm_spills(parse_x86_disassembly_funcs(unrolled_vmov_dis))) == 6,
           "missed whole-function >2-slot straight-line ZMM register spills")

    clean_lut_and_bcast_dis = (
        "0000000000000000 <clean_lut_and_stack_arg_bcast>:\n"
        "       0:\t48 89 e5\tmovq %rsp,%rbp\n"
        "       8:\t62 f2 fd 48 59 5d 03\tvpbroadcastq 0x18(%rbp),%zmm3\n"
        "      10:\t62 f1 fd 48 7f 04 24\tvmovdqa64 %zmm0,(%rsp)\n"
        "      18:\t62 f1 fd 48 7f 44 24 01\tvmovdqa64 %zmm0,0x40(%rsp)\n"
        "      20:\t62 f2 7d 48 31 34 1c\tvpmovzxbd (%rsp,%rbx),%zmm6\n"
        "      28:\t75 f6\tjne 20 <clean_lut_and_stack_arg_bcast+0x20>\n"
        "      2a:\tc3\tretq\n"
    )
    expect(not scan_avx512_hot_loop_zmm_spills(parse_x86_disassembly_funcs(clean_lut_and_bcast_dis)),
           "write-only aligned prologue LUT + indexed vpmovzxbd + stack-arg vpbroadcastq falsely flagged")

    # 4. WASM SIMD128 & baseline WASM parser fixtures
    good_wasm = (
        "00000001 <wasm_gf64_mul>:\n"
        "       2: 20 00        \tlocal.get\t0\n"
        "       4: fd 00 00 00  \tv128.load\t0\n"
        "       8: fd 16        \ti8x16.swizzle\n"
        "       a: fd 51        \tv128.xor\n"
        "       c: 0b           \tend\n"
    )
    expect(not check_wasm_simd128_disassembly_rules("good_wasm", good_wasm, require_simd_ops=True),
           "good_wasm falsely rejected")
    expect(bool(check_wasm_simd128_disassembly_rules("bad_wasm_base", good_wasm, require_simd_ops=False)),
           "baseline non-SIMD WASM failed to reject v128.xor")
    no_simd_wasm = "00000001 <f>:\n   2: 20 00 \tlocal.get\t0\n   4: 85 \ti64.xor\n   5: 0b \tend\n"
    expect(bool(check_wasm_simd128_disassembly_rules("no_simd_wasm", no_simd_wasm, require_simd_ops=True)),
           "no_simd_wasm not caught for SIMD128 TU")
    expect(not check_wasm_simd128_disassembly_rules("good_wasm_base", no_simd_wasm, require_simd_ops=False),
           "baseline non-SIMD WASM falsely rejected pure scalar i64.xor")
    untyped_select_wasm = "00000001 <f>:\n   2: 20 00 \tlocal.get\t0\n   4: 1b \tf32.select\n   5: 0b \tend\n"
    expect(not check_wasm_simd128_disassembly_rules("untyped_select_wasm", untyped_select_wasm, require_simd_ops=False),
           "WASM untyped 0x1B select falsely rejected as float")
    for bad_fop in ("92 \tf32.add", "a2 \tf64.mul", "fd e4 01 \tf32x4.add", "a8 \ti32.trunc_f32_s", "fd f8 01 \ti32x4.trunc_sat_f32x4_s"):
        bad_float_wasm = f"00000001 <f>:\n   2: fd 51 \tv128.xor\n   4: {bad_fop}\n   8: 0b \tend\n"
        expect(bool(check_wasm_simd128_disassembly_rules("bad_float_wasm", bad_float_wasm, require_simd_ops=True)),
               f"WASM float leak not caught: {bad_fop}")
    wasm_comdat_payload = b"\x07linking\x02\x07\x01\x00"
    wasm_comdat_bin = b"\x00asm\x01\x00\x00\x00\x00" + bytes([len(wasm_comdat_payload)]) + wasm_comdat_payload
    expect(bool(parse_wasm_binary_metadata(wasm_comdat_bin)["comdats"]), "WASM parser missed WASM_COMDAT_INFO subsection 7")
    wasm_ctor_payload = b"\x07linking\x02\x06\x03\x01\x41\x00"
    wasm_ctor_bin = b"\x00asm\x01\x00\x00\x00\x00" + bytes([len(wasm_ctor_payload)]) + wasm_ctor_payload
    expect(bool(parse_wasm_binary_metadata(wasm_ctor_bin)["init_funcs"]), "WASM parser missed WASM_INIT_FUNCS subsection 6")
    good_reactor_meta = {
        "imports": [],
        "exports": [("memory", 2), ("malloc", 0), ("free", 0), ("_initialize", 0)] + [(s, 0) for s in sorted(FROZEN_BOBCAT_FEC_EXPORTS)],
        "has_start": False,
        "comdats": [],
        "init_funcs": [],
        "bad_segments": [],
    }
    caller_meta = {**good_reactor_meta, "exports": [
        ("memory", 2), ("__indirect_function_table", 1), ("__heap_base", 3),
        *[(s, 0) for s in sorted(FROZEN_BOBCAT_FEC_EXPORTS)]]}
    expect(not check_wasm_reactor_metadata("caller.wasm", caller_meta, caller_memory=True),
           "Caller-memory module rejected")
    expect(bool(check_wasm_reactor_metadata("caller.wasm", caller_meta)),
           "Hosted reactor accepted without allocator exports")
    for extra in ("malloc", "free", "_initialize"):
        bad = {**caller_meta, "exports": caller_meta["exports"] + [(extra, 0)]}
        expect(bool(check_wasm_reactor_metadata("caller.wasm", bad, caller_memory=True)),
               "Unexpected runtime export accepted in caller-memory module")
    expect(not check_wasm_reactor_metadata("good.wasm", good_reactor_meta), "good WASM reactor falsely rejected")
    expect(bool(check_wasm_reactor_metadata("imp.wasm", {**good_reactor_meta, "imports": [("wasi_snapshot_preview1", "fd_write", 0)]})),
           "WASM import leak not rejected")
    expect(bool(check_wasm_reactor_metadata("miss.wasm", {**good_reactor_meta, "exports": good_reactor_meta["exports"][:-1]})),
           "WASM missing ABI export not rejected")
    expect(bool(check_wasm_reactor_metadata("extra.wasm", {**good_reactor_meta, "exports": good_reactor_meta["exports"] + [("rogue_fn", 0)]})),
           "WASM leaked extra export not rejected")
    expect(bool(check_wasm_reactor_metadata("shared_mem.wasm", {**good_reactor_meta, "memories": [(3, 2, 16)]})),
           "WASM shared memory flag (SharedArrayBuffer) not rejected")
    expect(bool(check_wasm_reactor_metadata("mem64.wasm", {**good_reactor_meta, "memories": [(4, 2, None)]})),
           "WASM memory64 flag not rejected")
    relaxed_wasm = "00000001 <f>:\n   2: fd 00 01 \ti8x16.relaxed_swizzle\n   8: 0b \tend\n"
    expect(bool(check_wasm_simd128_disassembly_rules("relaxed_off", relaxed_wasm, require_simd_ops=True, allow_relaxed_simd=False)),
           "WASM relaxed_swizzle not rejected when allow_relaxed_simd=False")
    expect(not check_wasm_simd128_disassembly_rules("relaxed_on", relaxed_wasm, require_simd_ops=True, allow_relaxed_simd=True),
           "WASM relaxed_swizzle falsely rejected when allow_relaxed_simd=True")
    unk_wasm = "00000001 <f>:\n   2: fd 99 02 \t<unknown>\n   8: 0b \tend\n"
    for encoded, name in (("fd 80 02", "i8x16.relaxed_swizzle"), ("fd 89 02", "i8x16.relaxed_laneselect")):
        stripped = unk_wasm.replace("fd 99 02", encoded)
        strict = check_wasm_simd128_disassembly_rules("strict", stripped)
        expect(len(strict) == 1 and name in strict[0], f"stripped {name} escaped strict WASM policy")
        expect(not check_wasm_simd128_disassembly_rules("opt_in", stripped, allow_relaxed_simd=True),
               f"stripped {name} rejected in opt-in WASM")
        expect(bool(check_wasm_simd128_disassembly_rules("scalar", stripped, require_simd_ops=False, allow_relaxed_simd=True)),
               f"stripped {name} accepted in scalar WASM")
    unknown_errors = check_wasm_simd128_disassembly_rules("unknown", unk_wasm, allow_relaxed_simd=True)
    expect(any("undecoded <unknown>" in e for e in unknown_errors), "WASM <unknown> opcode not rejected")

    # 5. Stack-usage (.su) parser fixtures (fail-closed on empty/missing/dynamic,unbounded)
    expect(not parse_su_text("ok.su", "src/a.cpp:10:1:void f()\t4096\tstatic\n", 12288), "4096 B .su falsely rejected")
    expect(not parse_su_text("ok_b.su", "src/a.cpp:10:1:void f()\t512\tdynamic,bounded\n", 12288), "512 B dynamic,bounded .su falsely rejected")
    expect(bool(parse_su_text("big.su", "src/a.cpp:10:1:void f()\t16384\tstatic\n", 12288)), "16384 B .su not caught")
    expect(bool(parse_su_text("big_b.su", "src/a.cpp:10:1:void f()\t16384\tdynamic,bounded\n", 12288)), "16384 B dynamic,bounded .su not caught")
    expect(bool(parse_su_text("dyn.su", "src/a.cpp:10:1:void f()\t128\tdynamic\n", 12288)), "unbounded dynamic .su not caught")
    expect(bool(parse_su_text("dyn_unb.su", "src/a.cpp:10:1:void f()\t128\tdynamic,unbounded\n", 12288)), "dynamic,unbounded .su not caught")
    expect(bool(parse_su_text("empty.su", "   \n\n", 12288)), "empty .su not caught")

    # 6. Frozen 26-export BOBCAT_2.0 & 67-export BOBCAT_2.0 ELF readelf --dyn-syms / -V + Mach-O + .map fixtures
    ver_node = EXPECTED_ELF_VERSION_NODE
    for frozen_set, soname in (
        (FROZEN_BOBCAT_FEC_EXPORTS, "libbobcat.so.2"),
        (FROZEN_BOBCAT_SOFT_DECISION_EXPORTS, "libbobcat_soft_decision.so.2"),
    ):
        sorted_exports = sorted(frozen_set)
        dynsym_lines = ["   0: 0000000000000000     0 NOTYPE  LOCAL  DEFAULT  UND "]
        versym_entries = ["0 (*local*)"]
        for idx, s in enumerate(sorted_exports, start=1):
            dynsym_lines.append(f"   {idx}: 0000000000001000    64 FUNC    GLOBAL DEFAULT   12 {s}@@{ver_node}")
            versym_entries.append(f"2 ({ver_node})")
        init_idx = len(dynsym_lines)
        dynsym_lines.append(f"  {init_idx}: 0000000000001000     0 SECTION LOCAL DEFAULT   10 .init")
        versym_entries.append("0 (*local*)")
        ver_lines = [
            f"Version symbols section '.gnu.version' contains {len(versym_entries)} entries:",
            " Addr: 0x0000000000000500  Offset: 0x000500  Link: 4 (.dynsym)",
        ]
        for off in range(0, len(versym_entries), 4):
            ver_lines.append(f"  {off:03x}:   " + "   ".join(versym_entries[off:off + 4]))
        ver_lines.extend([
            "Version definition section '.gnu.version_d' contains 2 entries:",
            f"  000000: Rev: 1  Flags: BASE  Index: 1  Cnt: 1  Name: {soname}",
            f"  0x001c: Rev: 1  Flags: none  Index: 2  Cnt: 1  Name: {ver_node}",
        ])
        got, non_oc, bad_u, ok_vd, v_errs = parse_shared_readelf("\n".join(dynsym_lines), "\n".join(ver_lines), ver_node)
        expect(got == frozen_set and not non_oc and not bad_u and ok_vd and not v_errs,
               f"valid {len(sorted_exports)}-export {ver_node} ELF fixture failed: non_oc={non_oc}, bad_u={bad_u}, ok_vd={ok_vd}, v_errs={v_errs}")

        dynamic = f" 0x000000000000000e (SONAME)   Library soname: [{soname}]\n"
        expect(not check_soname(dynamic, soname), "valid DT_SONAME rejected")
        for wrong in ("", dynamic + dynamic, dynamic.replace(soname, "libunexpected.so.7")):
            expect(bool(check_soname(wrong, soname)), "missing, duplicate or incorrect DT_SONAME accepted")
        extra_version = "\n".join(ver_lines + [
            "  0x0038: Rev: 1  Flags: none  Index: 3  Cnt: 1  Name: UNEXPECTED"])
        *_, extra_errors = parse_shared_readelf("\n".join(dynsym_lines), extra_version, ver_node)
        expect(any("exactly one" in e for e in extra_errors), "additional ELF version node accepted")

        # Missing verdef must fail
        _, _, _, ok_vd_no, v_errs_no = parse_shared_readelf("\n".join(dynsym_lines), "", ver_node)
        expect(not ok_vd_no and bool(v_errs_no), "missing .gnu.version_d was not rejected")

        # Hidden @<ver_node> + forbidden __cxa_throw must fail
        extra_idx_1 = len(dynsym_lines)
        extra_idx_2 = extra_idx_1 + 1
        bad_dynsym = "\n".join(dynsym_lines) + (
            f"\n  {extra_idx_1}: 0000000000002000    16 FUNC    GLOBAL DEFAULT   12 bobcat_extra@{ver_node}"
            f"\n  {extra_idx_2}: 0000000000000000     0 FUNC    GLOBAL DEFAULT  UND __cxa_throw"
        )
        _, non_oc_b, bad_u_b, _, _ = parse_shared_readelf(bad_dynsym, "\n".join(ver_lines), ver_node)
        expect(bool(non_oc_b) and "__cxa_throw" in bad_u_b, "hidden export / __cxa_throw not rejected")

        # Mach-O nm -gU
        macho_txt = "\n".join(f"0000000000001000 T _{s}" for s in sorted_exports)
        mo_syms, mo_errs = parse_macho_nm_exports(macho_txt)
        expect(not mo_errs and mo_syms == frozen_set, f"Mach-O export parser failed: {mo_errs}")

    # bobcat.map wildcard & drift check + @rsp -march=native check
    with tempfile.TemporaryDirectory() as td:
        td_p = Path(td)
        config = td_p / "CMakeCache.txt"
        config.write_text("BOBCAT_BUILD_SOFT_DECISION:BOOL=ON\n", encoding="utf-8")
        fec, sd = td_p / "libbobcat.so.2", td_p / "libbobcat_soft_decision.dylib"
        fec.touch()
        expect(bool(discover_shared_libraries(td_p, True)[1]), "missing Soft Decision library accepted")
        sd.touch()
        expect(discover_shared_libraries(td_p, True) == ([fec, sd], []), "configured release pair rejected")
        fec.unlink()
        expect(bool(discover_shared_libraries(td_p, True)[1]), "missing FEC library accepted")
        sd.unlink()
        fec.touch()
        for option in ("OFF", "0", "N", "FALSE", "IGNORE", "sd-NOTFOUND", ""):
            config.write_text(f"BOBCAT_BUILD_SOFT_DECISION:BOOL={option}\n", encoding="utf-8")
            expect(discover_shared_libraries(td_p, True) == ([fec], []), f"standalone {option} rejected")
        for option in ("ON", "Y", "1", "2", "true"):
            config.write_text(f"BOBCAT_BUILD_SOFT_DECISION:BOOL={option}\n", encoding="utf-8")
            expect(bool(discover_shared_libraries(td_p, True)[1]), f"missing configured {option} accepted")
        config.unlink()
        expect(discover_shared_libraries(td_p, True) == ([fec], []), "no-cache standalone audit rejected")

        wild_map = td_p / "wild.map"
        wild_map.write_text("BOBCAT_2.0 {\n  global:\n    bobcat_*;\n  local:\n    *;\n};\n", encoding="utf-8")
        _, w_errs = parse_expected_map_symbols(wild_map, EXPECTED_ELF_VERSION_NODE)
        expect(bool(w_errs), "wildcard in bobcat.map global: was not rejected")

        one_map = "BOBCAT_2.0 {\n  global:\n    bobcat_status_string;\n  local: *;\n};\n"
        wild_map.write_text(one_map, encoding="utf-8")
        expect(not parse_expected_map_symbols(wild_map)[1], "valid single version map rejected")
        wild_map.write_text(one_map + "UNEXPECTED {};\n", encoding="utf-8")
        expect(bool(parse_expected_map_symbols(wild_map)[1]), "additional map version node accepted")

        rsp_f = td_p / "flags.rsp"
        rsp_f.write_text("-std=c++20 -fno-exceptions -fno-rtti -fno-lto -march=native\n", encoding="utf-8")
        cc_f = td_p / "compile_commands.json"
        cc_f.write_text(
            json.dumps([{
                "directory": td,
                "file": "/repo/src/bobcat_abi_version.cpp",
                "command": "clang++ @flags.rsp -o bobcat_abi_version.cpp.o -c /repo/src/bobcat_abi_version.cpp",
            }]),
            encoding="utf-8",
        )
        _, _, cc_errs = audit_compile_commands(td_p, repo_root=Path("/repo"))
        expect(any("-march=native" in e for e in cc_errs), f"missed -march=native inside @rsp: {cc_errs}")
        expect(any("-fstack-usage" in e for e in cc_errs), f"missed missing -fstack-usage in compile_commands: {cc_errs}")
        # Verify strict repo containment & entry-directory relative path resolution
        cc_rel = td_p / "compile_commands.json"
        cc_rel.write_text(
            json.dumps([{
                "directory": td,
                "file": "src/bobcat_abi_version.cpp",
                "command": "clang++ @flags.rsp -o bobcat_abi_version.cpp.o -c src/bobcat_abi_version.cpp",
            }, {
                "directory": "/outside/build",
                "file": "../src/fake.cpp",
                "command": "clang++ -march=native -o fake.o -c ../src/fake.cpp",
            }]),
            encoding="utf-8",
        )
        _, _, rel_errs = audit_compile_commands(td_p, repo_root=td_p)
        expect(any("-march=native" in e for e in rel_errs), f"missed relative entry['directory'] resolution: {rel_errs}")
        expect(not any("fake.cpp" in e for e in rel_errs), f"leaked out-of-repo src/ file into audit: {rel_errs}")
        expect(bool(audit_su_for_obj(td_p / "missing_su.o", 12288, require_su=True)),
               "audit_su_for_obj did not fail closed on missing .su")

    # 7. Linked-ELF clone-suffix tier resolution fixture
    dis_linked = (
        "Disassembly of section .text:\n"
        "0000000000001000 <bobcat_abi_version_version>:\n"
        "    1000:\t48 89 c0\tmovq %rax,%rax\n"
        "0000000000001100 <bobcat_avx2_kern.cold>:\n"
        "    1100:\tc5 f9 ef c1\tvpxor %xmm1,%xmm0,%xmm0\n"
        "0000000000001200 <bobcat_abi_version_version.part.0>:\n"
        "    1200:\tc5 f9 ef c1\tvpxor %xmm1,%xmm0,%xmm0\n"
    )
    lnk_errs: List[str] = []
    audit_disassembly_by_symbol_tier(
        "test.so",
        dis_linked,
        {"bobcat_abi_version_version": "BASELINE", "bobcat_avx2_kern": "AVX2"},
        lnk_errs,
        default_unmapped_tier="BASELINE",
    )
    expect(len(lnk_errs) == 1 and "bobcat_abi_version_version.part.0" in lnk_errs[0],
           f"linked-ELF clone resolution unexpected errors: {lnk_errs}")

    # 8. Real encoded EM_AARCH64 ELF negative fixture via llvm-objdump (when installed)
    if shutil.which("llvm-objdump-20") or shutil.which("llvm-objdump"):
        with tempfile.TemporaryDirectory() as td_arm:
            for idx_op, word in enumerate((0x04215820, 0x04BF5820, 0x1EE70000, 0x1E68C020)):
                text_bytes = struct.pack("<I", word)
                shstrtab = b"\x00.text\x00.shstrtab\x00.symtab\x00.strtab\x00"
                shstrtab_pad = shstrtab + (b"\x00" * ((8 - (len(shstrtab) % 8)) % 8))
                strtab = b"\x00bad_post_v80\x00"
                strtab_pad = strtab + (b"\x00" * ((8 - (len(strtab) % 8)) % 8))
                symtab = struct.pack("<IBBHQQ", 0, 0, 0, 0, 0, 0) + struct.pack("<IBBHQQ", 1, 0x12, 0, 1, 0, 4)
                off_text = 64
                off_shstr = off_text + 4
                off_str = off_shstr + len(shstrtab_pad)
                off_sym = off_str + len(strtab_pad)
                off_shdr = off_sym + len(symtab)
                e_ident = b"\x7fELF\x02\x01\x01\x00" + (b"\x00" * 8)
                ehdr = e_ident + struct.pack("<HHIQQQIHHHHHH", 1, 183, 1, 0, 0, off_shdr, 0, 64, 0, 0, 64, 5, 2)

                def shdr(name: int, stype: int, flags: int, addr: int, offset: int, size: int,
                         link: int, info: int, align: int, entsize: int) -> bytes:
                    return struct.pack("<IIQQQQIIQQ", name, stype, flags, addr, offset, size, link, info, align, entsize)

                shdrs = (
                    shdr(0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
                    + shdr(1, 1, 6, 0, off_text, 4, 0, 0, 4, 0)
                    + shdr(7, 3, 0, 0, off_shstr, len(shstrtab), 0, 0, 1, 0)
                    + shdr(25, 3, 0, 0, off_str, len(strtab), 0, 0, 1, 0)
                    + shdr(17, 2, 0, 0, off_sym, len(symtab), 3, 1, 8, 24)
                )
                elf_p = Path(td_arm) / f"post_v80_neg_{idx_op}.o"
                elf_p.write_bytes(ehdr + text_bytes + shstrtab_pad + strtab_pad + symtab + shdrs)
                errs_elf = audit_arm64_obj(elf_p, allow_crypto_pmull_aes=False, require_su=False)
                expect(bool(errs_elf), f"Encoded AArch64 ELF negative fixture #{idx_op} (0x{word:08x}) was NOT caught!")

    # Verify 64-bit universal Mach-O magics (CAFEBABF & BFBAFECA) are discovered and rejected fail-closed
    with tempfile.TemporaryDirectory() as td_fat64:
        for tag, mag in (("be", b"\xca\xfe\xba\xbf"), ("le", b"\xbf\xba\xfe\xca")):
            expect(mag in ANY_MACHO_MAGICS, f"64-bit fat Mach-O magic {mag.hex()} missing from ANY_MACHO_MAGICS")
            fp = Path(td_fat64) / f"test_fat64_{tag}"
            fp.write_bytes(mag + (b"\x00" * 28))
            fp.chmod(0o755)
            fat_errs: List[str] = []
            cnt = audit_linked_macho(fp, {}, fat_errs, False)
            expect(cnt == 0 and bool(fat_errs), f"64-bit fat Mach-O {fp.name} was not rejected fail-closed!")
        disc = [
            c for c in sorted(Path(td_fat64).glob("test_*"))
            if c.is_file() and (c.stat().st_mode & 0o111) and c.read_bytes()[:4] in (b"\x7fELF", *ANY_MACHO_MAGICS)
        ]
        expect(len(disc) == 2, f"Expected both CAFEBABF and BFBAFECA executables to be discovered, got {len(disc)}")

    if failures:
        raise RuntimeError("audit_isa.py selftest failed:\n  - " + "\n  - ".join(failures))


# ============================================================================
# 9. CLI Entrypoint
# ============================================================================

def main(argv: Optional[Sequence[str]] = None) -> int:
    run_selftest()

    ap = argparse.ArgumentParser(
        description="Audit Bobcat 7-ISA per-TU isolation, .su stack ceiling, Hooks-OFF, linked ELFs & BOBCAT_2.0 ABIs."
    )
    ap.add_argument("build_dir_pos", nargs="?", type=Path, help="Optional positional CMake build directory.")
    ap.add_argument("--build-dir", default=None, type=Path, help="CMake build directory.")
    ap.add_argument(
        "--source-dir",
        default=Path(__file__).resolve().parent.parent,
        type=Path,
        help="Bobcat repository root (default: parent of script directory).",
    )
    ap.add_argument("--shared-lib", default=None, type=Path, help="Explicit libbobcat.so / .dylib path.")
    ap.add_argument("--require-shared", action="store_true", help="Fail if shared library is missing.")
    ap.add_argument("--hooks-off", action="store_true", help="Fail if any test-hook symbol exists in library artifacts.")
    ap.add_argument("--check-linked-elfs", action="store_true", help="Audit library and test symbols in x86-64/AArch64 ELF or arm64 Mach-O.")
    ap.add_argument("--linked-elf", action="append", default=[], type=Path, help="Extra linked ELF to audit (implies --check-linked-elfs).")
    ap.add_argument("--arm64-obj", action="append", default=[], type=Path, help="Baseline ARMv8.0-A NEON .o to audit.")
    ap.add_argument("--arm64-baseline-obj", action="append", default=[], type=Path, help="Baseline ARMv8.0-A core/scalar .o to audit.")
    ap.add_argument("--arm64-pmull-obj", action="append", default=[], type=Path, help="Runtime-gated ARM64 +crypto PMULL/AES .o to audit.")
    ap.add_argument("--arm64-dotprod-obj", action="append", default=[], type=Path, help="Runtime-gated ARM64 +crypto+dotprod .o to audit.")
    ap.add_argument("--arm64-sha3-obj", action="append", default=[], type=Path, help="Runtime-gated ARM64 +crypto+dotprod+sha3 .o to audit.")
    ap.add_argument("--wasm-obj", action="append", default=[], type=Path, help="Cross-compiled wasm32 SIMD128 .o/.a to audit.")
    ap.add_argument("--wasm-baseline-obj", action="append", default=[], type=Path, help="Cross-compiled baseline non-SIMD wasm32 .o/.a to audit.")
    ap.add_argument("--wasm-caller-memory", action="store_true", help="Require the allocator-free ABI with a callback table and heap base for both scalar and SIMD128 modules.")
    ap.add_argument("--wasm-module", action="append", default=[], type=Path, help="Linked freestanding wasm32 SIMD128 reactor .wasm module to audit.")
    ap.add_argument("--wasm-scalar-module", action="append", default=[], type=Path, help="Linked freestanding wasm32 scalar reactor .wasm module to audit.")
    ap.add_argument("--allow-wasm-relaxed-simd", action="store_true", help="Allow opt-in WebAssembly Relaxed-SIMD opcodes in SIMD128 binaries.")
    ap.add_argument("--max-stack-bytes", default=12288, type=int, help="Maximum allowed .su stack frame bytes (default 12288).")
    ap.add_argument(
        "--allow-o0-debug",
        action="store_true",
        help="Allow -O0 Debug register-allocation stack/ZMM-spill relaxation (rejected if -O1/-O2/-O3/-Os/-Oz present; still enforces all ISA/COMDAT/ABI/non-empty-.su gates).",
    )
    ap.add_argument("--selftest-only", "--self-test", dest="selftest_only", action="store_true", help="Run built-in self-tests only.")
    args = ap.parse_args(argv)

    if args.selftest_only:
        print(
            "PASS: audit_isa.py 7-ISA (x86-64/ARMv8.0-A/ARM64-PMULL/WASM-SIMD128), EVEX/VEX/opmask, "
            "ZMM/Q-spill, pure-binary GFNI, .su stack ceiling, linked-ELF, @rsp/-march=native & "
            f"frozen {len(FROZEN_BOBCAT_FEC_EXPORTS)}+{len(FROZEN_BOBCAT_SOFT_DECISION_EXPORTS)}-export "
            "BOBCAT_2.0 ELF/Mach-O ABI self-tests passed."
        )
        return 0

    build_dir = args.build_dir or args.build_dir_pos
    if (
        build_dir is None
        and not args.arm64_obj
        and not args.arm64_baseline_obj
        and not args.arm64_pmull_obj
        and not args.arm64_dotprod_obj
        and not args.arm64_sha3_obj
        and not args.wasm_obj
        and not args.wasm_baseline_obj
        and not args.wasm_module
        and not args.wasm_scalar_module
        and args.shared_lib is None
    ):
        ap.error("must specify --build-dir (or positional build_dir), --shared-lib, --arm64-obj, --arm64-pmull-obj, and/or --wasm-obj")

    errs: List[str] = []
    n_objs = 0
    verified_cc = False
    verified_shared_summaries: List[str] = []
    verified_hooks = 0
    verified_linked = 0
    objs_by_tier: Dict[str, List[Path]] = {}
    tier_flags: Dict[str, Set[str]] = {}
    so_paths: List[Path] = [args.shared_lib] if args.shared_lib is not None else []

    if build_dir is not None:
        exp_objs, obj_flags, cc_errs = audit_compile_commands(build_dir, repo_root=args.source_dir)
        errs.extend(cc_errs)
        verified_cc = not cc_errs
        n_b, objs_by_tier, tier_flags, obj_errs = audit_objects(
            build_dir,
            exp_objs,
            obj_flags,
            max_stack_bytes=args.max_stack_bytes,
            allow_o0_debug=args.allow_o0_debug,
        )
        n_objs += n_b
        errs.extend(obj_errs)

        if not so_paths:
            so_paths, discovery_errors = discover_shared_libraries(build_dir, args.require_shared)
            errs.extend(discovery_errors)

        if args.hooks_off:
            hook_arts: List[Path] = []
            for p in list(sorted(build_dir.glob("libbobcat*.a"))) + list(so_paths):
                if p and p.exists():
                    hook_arts.append(p)
            n_h, h_errs = audit_hooks_off_symbols(hook_arts)
            verified_hooks += n_h
            errs.extend(h_errs)

    if so_paths:
        for sp in so_paths:
            if not sp.exists():
                errs.append(f"Shared library {sp} does not exist")
            else:
                n_exp, abi_tag, s_errs = audit_shared_lib(sp, args.source_dir)
                errs.extend(s_errs)
                exp_tot = (
                    len(FROZEN_BOBCAT_SOFT_DECISION_EXPORTS)
                    if "soft_decision" in sp.name.lower()
                    else len(FROZEN_BOBCAT_FEC_EXPORTS)
                )
                verified_shared_summaries.append(f"{n_exp}/{exp_tot} {abi_tag}")
    elif args.require_shared:
        errs.append(f"--require-shared specified, but no libbobcat*.so* / .dylib found in {build_dir}")

    if args.check_linked_elfs or args.linked_elf:
        sym_to_tier = build_symbol_tier_map(objs_by_tier, errs)
        linked_targets: List[Tuple[Path, bool]] = []
        for sp in so_paths:
            if sp.exists() and sp.read_bytes()[:4] in (b"\x7fELF", *ANY_MACHO_MAGICS):
                linked_targets.append((sp, True))
        if build_dir is not None:
            for cand in sorted(build_dir.glob("test_*")):
                if cand.is_file() and cand.stat().st_mode & 0o111 and cand.read_bytes()[:4] in (b"\x7fELF", *ANY_MACHO_MAGICS):
                    linked_targets.append((cand, False))
        for extra in args.linked_elf:
            linked_targets.append((extra, extra.suffix in (".so", ".dylib") or ".so." in extra.name))
        if not linked_targets:
            errs.append("--check-linked-elfs specified, but 0 linked ELF or Mach-O binaries were discovered")
        else:
            seen_lnk: Set[Path] = set()
            for lp, is_so in linked_targets:
                rlp = lp.resolve()
                if rlp in seen_lnk:
                    continue
                seen_lnk.add(rlp)
                if lp.is_file() and lp.read_bytes()[:4] in ANY_MACHO_MAGICS:
                    if not audit_linked_macho(lp, sym_to_tier, errs, is_so):
                        continue
                else:
                    if not audit_linked_elf(lp, sym_to_tier, tier_flags, errs, is_library_so=is_so):
                        continue
                verified_linked += 1
            if not verified_linked:
                errs.append("No linked Bobcat instructions verified")

    for arm_obj in args.arm64_obj:
        n_objs += 1
        errs.extend(
            audit_arm64_obj(
                arm_obj,
                allow_crypto_pmull_aes=False,
                check_q_spills=True,
                forbid_all_simd=False,
                max_stack_bytes=args.max_stack_bytes,
                require_su=True,
            )
        )
    for arm_base in args.arm64_baseline_obj:
        n_objs += 1
        errs.extend(
            audit_arm64_obj(
                arm_base,
                allow_crypto_pmull_aes=False,
                check_q_spills=True,
                forbid_all_simd=True,
                max_stack_bytes=args.max_stack_bytes,
                require_su=True,
            )
        )
    for arm_pmull in args.arm64_pmull_obj:
        n_objs += 1
        errs.extend(
            audit_arm64_obj(
                arm_pmull,
                allow_crypto_pmull_aes=True,
                check_q_spills=True,
                forbid_all_simd=False,
                max_stack_bytes=args.max_stack_bytes,
                require_su=True,
            )
        )
    for arm_dp in args.arm64_dotprod_obj:
        n_objs += 1
        errs.extend(
            audit_arm64_obj(
                arm_dp,
                allow_crypto_pmull_aes=True,
                allow_dotprod=True,
                check_q_spills=True,
                forbid_all_simd=False,
                max_stack_bytes=args.max_stack_bytes,
                require_su=True,
            )
        )
    for arm_sha3 in args.arm64_sha3_obj:
        n_objs += 1
        errs.extend(
            audit_arm64_obj(
                arm_sha3,
                allow_crypto_pmull_aes=True,
                allow_dotprod=True,
                allow_sha3=True,
                check_q_spills=True,
                forbid_all_simd=False,
                max_stack_bytes=args.max_stack_bytes,
                require_su=True,
            )
        )
    for wasm_obj in args.wasm_obj:
        n_objs += 1
        errs.extend(
            audit_wasm_obj(
                wasm_obj,
                require_simd_ops=True,
                max_stack_bytes=args.max_stack_bytes,
                require_su=(wasm_obj.read_bytes()[:8] != b"!<arch>\n") if wasm_obj.is_file() else True,
                allow_relaxed_simd=args.allow_wasm_relaxed_simd,
            )
        )
    for wasm_base in args.wasm_baseline_obj:
        n_objs += 1
        errs.extend(
            audit_wasm_obj(
                wasm_base,
                require_simd_ops=False,
                max_stack_bytes=args.max_stack_bytes,
                require_su=(wasm_base.read_bytes()[:8] != b"!<arch>\n") if wasm_base.is_file() else True,
            )
        )
    wasm_mod_summaries: List[str] = []
    for wm in args.wasm_module:
        tot_i, simd_i, n_exp_w, wm_errs = audit_wasm_module(wm, expect_simd128=True, allow_relaxed_simd=args.allow_wasm_relaxed_simd, caller_memory=args.wasm_caller_memory)
        errs.extend(wm_errs)
        if not wm_errs:
            runtime = "caller memory" if args.wasm_caller_memory else "malloc/free"
            wasm_mod_summaries.append(f"{wm.name} (0 imports, {n_exp_w}/{n_exp_w} ABI, {runtime}, {simd_i}/{tot_i} v128 insns, 0 float)")
    for wsm in args.wasm_scalar_module:
        tot_i, simd_i, n_exp_w, wm_errs = audit_wasm_module(wsm, expect_simd128=False, caller_memory=args.wasm_caller_memory)
        errs.extend(wm_errs)
        if not wm_errs:
            runtime = "caller memory" if args.wasm_caller_memory else "malloc/free"
            wasm_mod_summaries.append(f"{wsm.name} (0 imports, {n_exp_w}/{n_exp_w} ABI, {runtime}, {simd_i}/{tot_i} v128 insns, 0 float)")

    if args.require_shared and not verified_shared_summaries:
        errs.append("--require-shared specified, but no shared library was audited")

    if errs:
        for e in errs:
            print(f"ERROR: {e}", file=sys.stderr)
        return 1

    parts: List[str] = []
    if n_objs > 0:
        parts.append(f"audited {n_objs} object(s) (0 ISA/VEX/EVEX/opmask leaks, 0 ZMM/Q spills, 0 .init_array/COMDAT/weak-FUNC, .su <= {args.max_stack_bytes} B)")
    if verified_cc:
        parts.append("compile_commands verified (-fno-exceptions -fno-rtti -fno-lto, 0 -march=native)")
    if verified_hooks > 0:
        parts.append(f"hooks-off verified ({verified_hooks} artifact(s))")
    if verified_shared_summaries:
        parts.append("shared-lib ABI verified (" + ", ".join(verified_shared_summaries) + " exports)")
    if verified_linked > 0:
        parts.append(f"linked per-symbol ISA verified ({verified_linked} binary/binaries)")
    if wasm_mod_summaries:
        parts.append("WASM reactor modules verified: " + ", ".join(wasm_mod_summaries))

    print("PASS: " + "; ".join(parts) + ".")
    return 0


if __name__ == "__main__":
    sys.exit(main())

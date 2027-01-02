# Bobcat 2.0.0 source inventory

The [build definition](CMakeLists.txt) selects the core, optional standards library and independent companion targets. The inventory below lists **569 tracked files** across the build, implementation, bindings, tests, benchmarks, tools and proof sources. It includes checked-in generated code, manifests and calibration inputs. Documentation, benchmark records in `results/`, research controls, artwork and build outputs are outside the source count.

## Find the implementation

| Contract | Start here | Follow the call |
| --- | --- | --- |
| Bit frames | [C99](include/bobcat/bobcat.h) and [C++20](include/bobcat/bobcat.hpp) | [Validation, plans and dispatch](src/fec/api.cpp) → [wire classification](src/fec/detail/fec_wire_v2.hpp) → [kernel bodies](src/fec/detail/fec_tu_body.inl) |
| Short messages and trellises | [Shape selection](src/fec/detail/fec_v2_short.hpp) | [Short decoder](src/fec/detail/fec_v2_short.inl) and the transform, algebraic, parity and trellis files beside it |
| Long blocks | [Wire descriptors](src/fec/detail/fec_ldpc_wire.hpp) | [Rates](src/fec/detail/fec_rate_decode.inl) and [High](src/fec/detail/fec_high_rate.inl) |
| Verification and channel processing | [Candidate handling](src/fec/detail/fec_unified.inl) | [Q8 scaling](src/fec/detail/fec_bf_rescale.inl), [channel readings](src/fec/detail/fec_channel.inl) and [channel kernels](src/fec/detail/fec_layer2_kernels.inl) |
| Standard formats | [C99](include/bobcat/soft_decision.h) and [C++20](include/bobcat/soft_decision.hpp) | [Plan setup](src/soft_decision/core/plan.cpp), [verification](src/soft_decision/verify) and [output commit](src/soft_decision/core/commit.cpp) |
| Batch, retransmission and GPU | [Public headers](companions/include/bobcat) | [Shared host wire descriptions](companions/wire.cpp), [CUDA](companions/cuda) and [outer RS](companions/kvrs) |

[Common types](include/bobcat/common.h) define the statuses, selectors and workspace alignment. Both libraries use `BOBCAT_ABI_VERSION = 0x00020000`, ELF node `BOBCAT_2.0` and `VERSION 2.0.0 SOVERSION 2`. The [core symbol list](abi/exports.txt) contains 26 functions and the [standards list](abi/soft_decision_exports.txt) contains 67. Compare these lists with the [core map](src/fec/bobcat.map) and [standards map](src/soft_decision/bobcat_soft_decision.map). Inline C helpers and C++ methods add no C exports.

## Files by directory

Read each unindented path from the repository root. The indented names belong directly to that directory. To reproduce the inventory, run

```sh
git ls-files -- .github CMakeLists.txt Package.swift abi bench bindings cmake companions data fuzz include proofs scripts src tests tools | grep -v '\.md\>'
```

### Interface and build · 20 files

```text
.github/workflows/
  ci.yml
./
  CMakeLists.txt Package.swift
abi/
  exports.txt layout.json soft_decision_exports.txt
cmake/
  BobcatConfig.cmake.in BobcatFuzz.cmake BobcatISA.cmake BobcatTests.cmake
  bobcat.pc.in bobcat_soft_decision.pc.in ios.toolchain.cmake wasm32.toolchain.cmake
include/bobcat/
  bobcat.h bobcat.hpp common.h soft_decision.h soft_decision.hpp
include/
  module.modulemap
```

### Bit frames and standards · 283 files

```text
src/
  bobcat_sve2.cpp bobcat_sve2.hpp
src/fec/
  api.cpp bobcat.exports bobcat.map bobcat_fec_avx2.cpp bobcat_fec_avx512.cpp
  bobcat_fec_neon_v80.cpp bobcat_fec_scalar.cpp bobcat_fec_ssse3.cpp
  bobcat_fec_wasm_simd128.inl internal.hpp simd.cmake sources.cmake
src/fec/detail/
  fec_bf_rescale.inl fec_channel.inl fec_encoder.inl fec_freestanding.hpp fec_graph_store.hpp
  fec_high_rate.inl fec_high_rate_gmd.inl fec_high_rate_search.inl
  fec_high_rate_tables.inl fec_high_rate_wire.hpp fec_layer2_kernels.inl fec_ldpc.inl
  fec_ldpc_wire.hpp fec_platform.hpp fec_rate_basis.inl fec_rate_decode.inl
  fec_rate_graphs.inl fec_rate_lifts.inl fec_rate_packed.inl fec_rate_sweeps.inl
  fec_rate_wire.hpp fec_simd.inl fec_tu_body.inl fec_unified.inl fec_v2_alg.inl
  fec_v2_dualcut.inl fec_v2_fwht.inl fec_v2_short.hpp fec_v2_short.inl
  fec_v2_short_wire.inl fec_v2_spc.inl fec_v2_trellis.inl fec_wasm_memory.inl
  fec_wire_v2.hpp
src/soft_decision/
  bobcat_soft_decision.exports bobcat_soft_decision.map
src/soft_decision/core/
  api.cpp arena.hpp bitspan.hpp checked.hpp commit.cpp commit.hpp dispatch.cpp
  dispatch.hpp metrics.hpp plan.cpp private.hpp simd_defaults.hpp
src/soft_decision/core/deferred/
  adsb.cpp ble.cpp common_deferred.hpp golay_short.cpp ldpc_hf.cpp mlse.cpp osd.cpp
  qr_model2.cpp rfid.cpp rs1b.cpp tpc.cpp vara_hf.cpp viterbi_wava.cpp
src/soft_decision/generated/
  cell_bounds.inc ebch_d22_powers.inc logadd.inc short_codes.inc
src/soft_decision/golay/
  api.cpp dispatch.cpp golay_kernels_avx2.cpp golay_kernels_avx2_gfni.cpp
  golay_kernels_avx512.cpp golay_kernels_avx512_gfni.cpp golay_kernels_neon_pmull.cpp
  golay_kernels_neon_sha3.cpp golay_kernels_neon_v80.cpp golay_kernels_scalar.cpp
  golay_kernels_ssse3.cpp golay_kernels_wasm_simd128.inl internal.hpp kernels.hpp
  simd.cmake sources.cmake syndrome.cpp tests.cmake turyn.cpp
src/soft_decision/golay/kernels/
  avx2_common.hpp avx512_common.hpp common.hpp neon_v80.inl ssse3.inl wasm_simd128.inl
src/soft_decision/kernels/
  bobcat_kernels_avx2.cpp bobcat_kernels_avx2_gfni.cpp bobcat_kernels_avx512.cpp
  bobcat_kernels_avx512_gfni.cpp bobcat_kernels_neon_dotprod.cpp
  bobcat_kernels_neon_sha3.cpp bobcat_kernels_neon_v80.cpp bobcat_kernels_scalar.cpp
  bobcat_kernels_ssse3.cpp bobcat_kernels_wasm_simd128.inl table.hpp
src/soft_decision/ldpc/
  avx2_common.inl avx512_gauss.inl crc.cpp dispatch.cpp engine.cpp graphs.cpp
  graphs_data.inc internal.hpp kernels.hpp kernels_common.hpp ldpc_kernels_avx2.cpp
  ldpc_kernels_avx2_gfni.cpp ldpc_kernels_avx512.cpp ldpc_kernels_avx512_gfni.cpp
  ldpc_kernels_neon_dotprod.cpp ldpc_kernels_neon_pmull.cpp ldpc_kernels_neon_sha3.cpp
  ldpc_kernels_neon_v80.cpp ldpc_kernels_scalar.cpp ldpc_kernels_ssse3.cpp
  ldpc_kernels_wasm_simd128.inl simd.cmake sources.cmake tests.cmake
src/soft_decision/osd/
  dispatch.cpp engine.cpp internal.hpp kernels.hpp omitted.hpp osd_kernels_avx2.cpp
  osd_kernels_avx2_gfni.cpp osd_kernels_avx512.cpp osd_kernels_avx512_gfni.cpp
  osd_kernels_neon_dotprod.cpp osd_kernels_neon_pmull.cpp osd_kernels_neon_sha3.cpp
  osd_kernels_neon_v80.cpp osd_kernels_scalar.cpp osd_kernels_ssse3.cpp
  osd_kernels_wasm_simd128.inl presets.cpp presets.hpp simd.cmake sources.cmake
  tests.cmake
src/soft_decision/osd/kernels/
  avx2_backend.inl osd_common.inl
src/soft_decision/qr_model2/
  engine.cpp internal.hpp sources.cmake tests.cmake
src/soft_decision/rs1b/
  cantor11b.hpp dispatch.cpp engine.cpp field.cpp field.hpp internal.hpp kernels.hpp
  rs1b_kernels_avx2.cpp rs1b_kernels_avx2_gfni.cpp rs1b_kernels_avx512.cpp
  rs1b_kernels_avx512_gfni.cpp rs1b_kernels_neon_pmull.cpp rs1b_kernels_neon_sha3.cpp
  rs1b_kernels_neon_v80.cpp rs1b_kernels_scalar.cpp rs1b_kernels_ssse3.cpp
  rs1b_kernels_wasm_simd128.inl simd.cmake soft.cpp sources.cmake tests.cmake
  tower16_11b.hpp
src/soft_decision/rs1b/kernels/
  engine_common.inl
src/soft_decision/tpc/
  dispatch.cpp engine.cpp internal.hpp kernels.hpp kernels_common.hpp neon_common.hpp
  simd.cmake sources.cmake tables.hpp tests.cmake tpc_kernels_avx2.cpp
  tpc_kernels_avx2_gfni.cpp tpc_kernels_avx512.cpp tpc_kernels_avx512_gfni.cpp
  tpc_kernels_neon_pmull.cpp tpc_kernels_neon_sha3.cpp tpc_kernels_neon_v80.cpp
  tpc_kernels_scalar.cpp tpc_kernels_ssse3.cpp tpc_kernels_wasm_simd128.inl
  x86_common.hpp
src/soft_decision/vara_hf/
  dispatch.cpp engine.cpp internal.hpp kernels.hpp kernels_common.hpp simd.cmake
  sources.cmake tests.cmake vara_kernels_avx2.cpp vara_kernels_avx2_gfni.cpp
  vara_kernels_avx512.cpp vara_kernels_avx512_gfni.cpp vara_kernels_neon_dotprod.cpp
  vara_kernels_neon_sha3.cpp vara_kernels_neon_v80.cpp vara_kernels_scalar.cpp
  vara_kernels_ssse3.cpp vara_kernels_wasm_simd128.inl
src/soft_decision/verify/
  api.cpp calibration.cpp cell_registry.hpp internal.hpp posterior.cpp slots.inc
src/soft_decision/verify/kernels/
  avx2.inl avx2_common.hpp avx2_gfni.inl avx512.inl avx512_common.hpp avx512_gfni.inl
  common.hpp neon_v80.inl scalar.inl ssse3.inl wasm_simd128.inl
src/soft_decision/viterbi/
  avx2_common.hpp avx512_common.hpp ccsds_chien_simd.hpp ccsds_rs.cpp dispatch.cpp
  engine.cpp internal.hpp kernels.hpp kernels_common.hpp simd.cmake sources.cmake
  tests.cmake viterbi_kernels_avx2.cpp viterbi_kernels_avx2_gfni.cpp
  viterbi_kernels_avx512.cpp viterbi_kernels_avx512_gfni.cpp
  viterbi_kernels_neon_sha3.cpp viterbi_kernels_neon_v80.cpp
  viterbi_kernels_scalar.cpp viterbi_kernels_ssse3.cpp
  viterbi_kernels_wasm_simd128.inl
src/soft_decision/wireless/
  dispatch.cpp engine.cpp internal.hpp kernels.hpp kernels_common.hpp simd.cmake
  sources.cmake tests.cmake wireless_kernels_avx2.cpp wireless_kernels_avx2_gfni.cpp
  wireless_kernels_avx512.cpp wireless_kernels_avx512_gfni.cpp
  wireless_kernels_neon_dotprod.cpp wireless_kernels_neon_v80.cpp
  wireless_kernels_scalar.cpp wireless_kernels_ssse3.cpp
  wireless_kernels_wasm_simd128.inl
```

### Batch and device libraries · 32 files

```text
companions/
  CMakeLists.txt batch.cpp batch_avx2.cpp batch_avx512.cpp batch_impl.hpp
  batch_kernel.inl batch_ssse3.cpp ir_harq.cpp wire.cpp wire.hpp
companions/cuda/
  engine.cu gallager.cuh phi.cuh ring.cuh sip.cuh
companions/include/bobcat/
  bobcat_batch.h bobcat_cuda.h bobcat_ir_harq.h bobcat_kvrs.h bobcat_kvrs_cuda.h
companions/kvrs/
  axpy.cpp batch.cu codec.cpp kv.hpp matrix.hpp
companions/tests/
  axpy.cpp batch.c cuda.c ir_harq.c kvrs.c kvrs_cuda.c phi.cu
```

### Language bindings · 54 files

```text
bindings/go/
  .gitignore build_native.sh go.mod
bindings/go/bobcat/
  bobcat.go bobcat_test.go fec_bridge.c fec_bridge.h
bindings/go/bobcat/softdecision/
  bobcat.go bobcat_internal_test.go bobcat_test.go bridge.h extended_test.go golay.go
  m3.go osd.go plan.go product_codes.go rs1b.go slice_overflow_test.go viterbi.go
bindings/go/cmd/demo/
  main.go
bindings/python/
  LICENSE MANIFEST.in bobcat_ctypes.py build_native.py demo.py pyproject.toml setup.py
bindings/python/bobcat/
  __init__.py _ffi.py _libbobcat_ext.c codec.py fec.py soft_decision.py
bindings/python/tests/
  test_bobcat.py test_ctypes.py
bindings/rust/
  Cargo.toml stage_csrc.sh
bindings/rust/bobcat-sys/
  Cargo.toml build.rs
bindings/rust/bobcat-sys/src/
  lib.rs
bindings/rust/bobcat/
  Cargo.toml
bindings/rust/bobcat/examples/
  demo.rs
bindings/rust/bobcat/src/
  lib.rs soft_decision.rs
bindings/rust/bobcat/tests/
  companion_zero_alloc.rs fec_api.rs integration.rs zero_alloc.rs
bindings/rust/bobcat/tests/support/
  allocation_counter.rs
bindings/wasm/
  bobcat.d.mts bobcat.d.ts bobcat.mjs test_node.mjs
```

### Tests and fuzzing · 98 files

```text
fuzz/
  fuzz_bobcat_c_api.cpp
tests/fec/
  awgn_probe.cpp channel_latency.cpp channel_latency.js frame_probe.cpp frame_probe.js
  freestanding_probe.js high_rate_awgn.cpp high_rate_controls.cpp
  high_rate_distance.cpp scratch_expectation.hpp test_fec_6isa_parity.cpp
  test_fec_c99_abi.c test_fec_contracts_security.cpp test_fec_cxx20_alloc.cpp
  test_fec_dogfood_regressions.cpp test_fec_domain_linearity.cpp
  test_fec_downstream_regressions.cpp test_fec_high_rate.cpp test_fec_lifts.cpp
  test_fec_multirate.cpp test_fec_native.cpp test_fec_plans.cpp test_fec_q8.cpp
  test_fec_short_and_osd_decoders.cpp test_fec_short_fast.cpp test_fec_staged.cpp
  test_fec_trellis_order.cpp test_fec_unified.cpp test_fec_wrap_alloc.cpp
  test_tbcc_rank.cpp test_v2_2billion_dispatch.cpp verified_probe.cpp
  verified_probe.js verified_sweep.cpp
tests/golay/
  differential.cpp fuzz.cpp kat.cpp noise.cpp optical_batch.cpp perf_smoke.cpp
  reference.cpp
tests/ldpc/
  differential.cpp kat.cpp noise.cpp perf_smoke.cpp reference.cpp
tests/osd/
  differential.cpp ebch_d22_optin.cpp kat.cpp noise.cpp perf_smoke.cpp reference.cpp
  report_probe.cpp
tests/qr_model2/
  kat.cpp
tests/rs1b/
  differential.cpp kat.cpp noise.cpp perf_smoke.cpp reference.cpp
tests/
  test_adversarial.cpp test_alloc.cpp test_c99_abi.c test_coexistence_c99.c
  test_coexistence_cxx20.cpp test_companion_bounds.cpp test_companion_validation.cpp
  test_cross_isa.cpp test_decoder_contracts.cpp test_dispatch.cpp test_guard.cpp
  test_layout.cpp test_threads.cpp
tests/tpc/
  differential.cpp kat.cpp noise.cpp
tests/vara_hf/
  differential.cpp kat.cpp noise.cpp perf_smoke.cpp reference.cpp
tests/verify/
  differential.cpp kat.cpp noise.cpp prng_sha256.hpp reference.cpp
tests/viterbi/
  differential.cpp k7_witness_avx512.cpp k7_witness_main.cpp kat.cpp noise.cpp
  perf_smoke.cpp reference.cpp
tests/wireless/
  differential.cpp kat.cpp noise.cpp perf_smoke.cpp reference.cpp
```

### Benchmarks and tooling · 59 files

```text
bench/
  CMakeLists.txt bench_alloc.h bench_bobcat.cpp multirate_floor.cpp tbcc_offrate.cpp
bench/competitors/
  adapter_aff3ct.cpp adapter_bobcat.cpp adapter_codec2.c adapter_dump1090.c
  adapter_ft8_lib.c adapter_ka9q.c adapter_libcorrect.c adapter_libdmtx.c
  adapter_libm17.c adapter_quirc.c adapter_zxing.cpp bench_common.h
bench/scripts/
  composite_bobcat_fec_hud.py composite_bobcat_hud.py fetch_and_build_competitors.sh
  high_rate_bound.py plot_bobcat_benchmarks.py render_bobcat_blender.py
  render_bobcat_fec_blender.py run_oss_shootout.py verify_github_math.py
data/
  calibration.json
scripts/
  anchor.json audit_isa.py build_android.sh build_channel_latency.sh
  build_frame_probe.sh build_freestanding.sh build_ios_xcframework.sh
  build_verified_probe.sh build_wasm.sh channel_latency.py check_frames.py
  check_freestanding.py index_codec.py patent_policy.json plot_companion_throughput.py
  plot_verified.py quiet_frames.py reachability.json sample_channel.sh
  scan_gcc_spills.py scan_vector_stack.py summarize_verified.py verified_latency.py
  verified_panel.py verify_github_math.py verify_patent_clean.py verify_perf_gates.py
tools/
  calibrate_cells_runner.cpp gen_cells.py gen_ebch_d22_powers.py gen_logadd.py
  gen_short_codes.py
```

### Formal verification · 23 files

```text
proofs/bobcat_bounds/
  .gitignore AxiomAudit.lean BobcatBounds.lean Challenge.lean Solution.lean
  comparator.json formalization.yaml lake-manifest.json lakefile.toml lean-toolchain
proofs/bobcat_bounds/BobcatBounds/
  ADSB.lean Commit.lean CyclicRS.lean Defs.lean Fixtures.lean GF8.lean Golay.lean
  HF.lean OSD.lean TPC.lean Trellis.lean Unified.lean Verify.lean
```

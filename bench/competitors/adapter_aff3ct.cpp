/*
 * Bobcat (BOBCAT_1.0) — Out-of-Tree Classic FEC Benchmark Adapter for aff3ct + MIPP
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bench_common.h"

#include <mipp.h>
#include <Module/Decoder/BCH/Fast/Decoder_BCH_fast.hpp>
#include <Module/Decoder/BCH/Standard/Decoder_BCH_std.hpp>
#include <Module/Decoder/Generic/ML/Decoder_maximum_likelihood_std.hpp>
#include <Module/Decoder/Turbo_product/Chase_pyndiah/Decoder_chase_pyndiah_fast.hpp>
#include <Module/Encoder/BCH/Encoder_BCH.hpp>
#include <Module/Encoder/Encoder.hpp>
#include <Module/Decoder/Conv/Viterbi/Decoder_Viterbi_SIHO.hpp>
#include <Module/Decoder/Conv/Viterbi/Decoder_Viterbi_SIHO_intra.hpp>
#include <Module/Decoder/LDPC/BP/Horizontal_layered/Decoder_LDPC_BP_horizontal_layered.hpp>
#include <Module/Decoder/LDPC/BP/Horizontal_layered/ONMS/Decoder_LDPC_BP_horizontal_layered_ONMS_inter.hpp>
#include <Module/Encoder/Conv/Encoder_conv.hpp>
#include <Tools/Algo/Matrix/Sparse_matrix/Sparse_matrix.hpp>
#include <Tools/Code/BCH/BCH_polynomial_generator.hpp>
#include <Tools/Code/LDPC/Update_rule/NMS/Update_rule_NMS.hpp>

#include <cstring>
#include <numeric>
#include <string>
#include <vector>

#define AFF3CT_SHA "89800611e46bbc6b91472b4beb80da558fa90379"

namespace {

#include "ldpc/graphs_data.inc"
#include "generated/short_codes.inc"

class Encoder_m17_golay24 final : public aff3ct::module::Encoder<int> {
public:
    Encoder_m17_golay24() : aff3ct::module::Encoder<int>(12, 24) {
        this->sys = true;
    }
    Encoder_m17_golay24 *clone() const override {
        return new Encoder_m17_golay24(*this);
    }
protected:
    void _encode(const int *U_K, int *X_N, const size_t /*frame_id*/) override {
        uint32_t m12 = 0u;
        for (int i = 0; i < 12; ++i) {
            if (U_K[i]) m12 |= (1u << (11 - i));
        }
        const uint32_t cw24 = kM17EncHi8[(m12 >> 4u) & 0xFFu] ^ kM17EncLo4[m12 & 0x0Fu];
        for (int j = 0; j < 24; ++j) {
            X_N[j] = static_cast<int>((cw24 >> (23 - j)) & 1u);
        }
    }
};

static aff3ct::tools::Sparse_matrix build_aff3ct_H(uint32_t parent_id) {
    const ParentGraphDesc &d = kParentGraphs[parent_id];
    /* aff3ct Decoder_LDPC_BP requires H with get_n_rows() == N (variables) and get_n_cols() == M (checks) */
    aff3ct::tools::Sparse_matrix H(d.n, d.m);
    const uint32_t *offs = kLdpcRowOffsets + d.row_off_start;
    const uint16_t *cols = kLdpcCheckCols + d.edge_start;
    for (uint32_t r = 0; r < d.m; ++r) {
        for (uint32_t e = offs[r]; e < offs[r + 1u]; ++e) {
            H.add_connection(cols[e], r);
        }
    }
    return H;
}

} // namespace

int main(int argc, char **argv) {
    std::string workload;
    std::string vec_path;
    std::string variant = "inter";
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--workload" && i + 1 < argc) workload = argv[++i];
        else if (a == "--vec" && i + 1 < argc) vec_path = argv[++i];
        else if (a == "--variant" && i + 1 < argc) variant = argv[++i];
    }
    if (workload.empty() || vec_path.empty()) return 2;

    BobcatVecBank bank{};
    if (bench_read_vec_bank(vec_path.c_str(), &bank) != 0) return 1;
    const uint32_t F = bank.hdr.num_frames;
    const double tsc_ghz = bench_measure_tsc_ghz();

    std::vector<uint8_t> all_decoded(static_cast<size_t>(F) * bank.hdr.msg_bytes, 0u);
    std::vector<uint64_t> cycles(BOBCAT_BENCH_SAMPLES, 0ULL);
    uint32_t batch_frames = 1u;
    uint32_t acc_frames = F;
    uint32_t rej_frames = 0u;
    uint32_t wrg_frames = 0u;
    std::string impl_name = "aff3ct";
    std::string simd_isa = "AVX-512-MIPP";

    if (workload == "viterbi_k7_1024_soft") {
        /* MIPP AVX-512 intra-frame int16_t Viterbi (32 states per ZMM register!) */
        impl_name = "aff3ct_viterbi_intra_mipp";
        /* Encoder_conv shifts right; bit-reverse Bobcat {0x6d, 0x4f} -> {0x5b (0133), 0x79 (0171)} */
        aff3ct::module::Encoder_conv<int> enc(1024, 2060, { 0x5b, 0x79 });
        auto trellis = enc.get_trellis();
        aff3ct::module::Decoder_Viterbi_SIHO_intra<int, float, float> dec(1024, 2060, trellis, true);
        const int16_t *in_q8 = reinterpret_cast<const int16_t *>(bank.inputs);
        std::vector<float> scaled(static_cast<size_t>(F) * 2060u);
        for (size_t i = 0; i < scaled.size(); ++i) {
            scaled[i] = static_cast<float>(in_q8[i]) / 256.0f;
        }

        std::vector<int> v_k(1024);
        for (uint32_t f = 0; f < F; ++f) {
            dec.decode_siho(scaled.data() + static_cast<size_t>(f) * 2060u, v_k.data());
            uint8_t *dst = all_decoded.data() + static_cast<size_t>(f) * 128u;
            for (uint32_t b = 0; b < 1024u; ++b) {
                if (v_k[b]) bench_set_bit_msb(dst, b, 1u);
            }
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) {
            std::fprintf(stderr, "aff3ct Viterbi K=7 message mismatch!\n");
            return 1;
        }
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            dec.decode_siho(scaled.data() + static_cast<size_t>(i % F) * 2060u, v_k.data());
        }
        for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
            const float *y = scaled.data() + static_cast<size_t>(s % F) * 2060u;
            const uint64_t c0 = bench_tsc_start();
            dec.decode_siho(y, v_k.data());
            const uint64_t c1 = bench_tsc_stop();
            cycles[s] = c1 - c0;
        }
    } else if (workload == "wava_k9_64_soft") {
        /* Circular 3-pass wrap on K=9 {0x1eb (0753), 0x171 (0561)} via Decoder_Viterbi_SIHO (is_closed=false) */
        impl_name = "aff3ct_viterbi_k9_tb";
        simd_isa = "AVX-512-autovec";
        aff3ct::module::Encoder_conv<int> enc(192, 400, { 0x1eb, 0x171 });
        auto trellis = enc.get_trellis();
        aff3ct::module::Decoder_Viterbi_SIHO<int, float> dec(192, trellis, false);

        const int16_t *in_q8 = reinterpret_cast<const int16_t *>(bank.inputs);
        std::vector<float> y_wrap(static_cast<size_t>(F) * 384u);
        for (uint32_t f = 0; f < F; ++f) {
            for (uint32_t k = 0; k < 384u; ++k) {
                y_wrap[static_cast<size_t>(f) * 384u + k] = static_cast<float>(in_q8[static_cast<size_t>(f) * 128u + (k % 128u)]) / 256.0f;
            }
        }
        std::vector<int> v_k(192);
        for (uint32_t f = 0; f < F; ++f) {
            dec.decode_siho(y_wrap.data() + static_cast<size_t>(f) * 384u, v_k.data());
            uint8_t *dst = all_decoded.data() + static_cast<size_t>(f) * 8u;
            for (uint32_t b = 0; b < 64u; ++b) {
                if (v_k[64u + b]) bench_set_bit_msb(dst, b, 1u);
            }
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) {
            std::fprintf(stderr, "aff3ct Viterbi K=9 tail-biting message mismatch!\n");
            return 1;
        }
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            dec.decode_siho(y_wrap.data() + static_cast<size_t>(i % F) * 384u, v_k.data());
        }
        for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
            const float *y = y_wrap.data() + static_cast<size_t>(s % F) * 384u;
            const uint64_t c0 = bench_tsc_start();
            dec.decode_siho(y, v_k.data());
            const uint64_t c1 = bench_tsc_stop();
            cycles[s] = c1 - c0;
        }
    } else if (workload == "golay_m17_24_12_soft") {
        impl_name = "aff3ct_ml_std";
        simd_isa = "AVX-512-autovec";
        Encoder_m17_golay24 enc_m17;
        aff3ct::module::Decoder_maximum_likelihood_std<int, float> dec(12, 24, enc_m17, false);
        const int16_t *in_q8 = reinterpret_cast<const int16_t *>(bank.inputs);
        std::vector<float> y_bank(static_cast<size_t>(F) * 24u);
        for (size_t i = 0; i < y_bank.size(); ++i) {
            y_bank[i] = static_cast<float>(in_q8[i]) / 256.0f;
        }
        std::vector<int> v_k(12);
        for (uint32_t f = 0; f < F; ++f) {
            dec.decode_siho(y_bank.data() + static_cast<size_t>(f) * 24u, v_k.data());
            uint32_t m12 = 0u;
            for (int b = 0; b < 12; ++b) {
                if (v_k[b]) m12 |= (1u << (11 - b));
            }
            all_decoded[f * 2u + 0u] = static_cast<uint8_t>((m12 >> 4u) & 0xFFu);
            all_decoded[f * 2u + 1u] = static_cast<uint8_t>((m12 & 0x0Fu) << 4u);
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) {
            std::fprintf(stderr, "aff3ct Golay(24,12) ML message mismatch!\n");
            return 1;
        }
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            dec.decode_siho(y_bank.data() + static_cast<size_t>(i % F) * 24u, v_k.data());
        }
        for (uint32_t s_i = 0; s_i < BOBCAT_BENCH_SAMPLES; ++s_i) {
            const float *y = y_bank.data() + static_cast<size_t>(s_i % F) * 24u;
            const uint64_t c0 = bench_tsc_start();
            dec.decode_siho(y, v_k.data());
            const uint64_t c1 = bench_tsc_stop();
            cycles[s_i] = c1 - c0;
        }
    } else if (workload == "ebch_128_64_soft" && variant == "chase") {
        /* MIPP AVX-512 Soft Chase-Pyndiah-Fast (p=4 => 16 test vectors) on parity-extended eBCH(128,64) */
        impl_name = "aff3ct_chase_fast_p4";
        simd_isa = "AVX-512-MIPP";
        batch_frames = 1u;
        aff3ct::tools::BCH_polynomial_generator<int> poly_gen(127, 10, { 1, 0, 0, 1, 0, 0, 0, 1 });
        aff3ct::module::Decoder_BCH_std<int, float> dec_bch(64, 127, poly_gen);
        aff3ct::module::Encoder_BCH<int> enc_bch(64, 127, poly_gen);
        aff3ct::module::Decoder_chase_pyndiah_fast<int, float> dec(64, 128, dec_bch, enc_bch, 4, 16, 16);

        const int16_t *in_q8 = reinterpret_cast<const int16_t *>(bank.inputs);
        std::vector<float> y_bank(static_cast<size_t>(F) * 128u);
        for (uint32_t f = 0; f < F; ++f) {
            for (uint32_t j = 0; j < 127u; ++j) {
                y_bank[static_cast<size_t>(f) * 128u + j] = static_cast<float>(in_q8[static_cast<size_t>(f) * 128u + (126u - j)]) / 256.0f;
            }
            y_bank[static_cast<size_t>(f) * 128u + 127u] = static_cast<float>(in_q8[static_cast<size_t>(f) * 128u + 127u]) / 256.0f;
        }
        std::vector<int> v_k(64);
        for (uint32_t f = 0; f < F; ++f) {
            dec.decode_siho(y_bank.data() + static_cast<size_t>(f) * 128u, v_k.data());
            uint8_t *dst = all_decoded.data() + static_cast<size_t>(f) * 8u;
            for (uint32_t b = 0; b < 64u; ++b) {
                if (v_k[63u - b]) bench_set_bit_msb(dst, b, 1u);
            }
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) {
            std::fprintf(stderr, "aff3ct Decoder_chase_pyndiah_fast eBCH(128,64) mismatch!\n");
            return 1;
        }
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            dec.decode_siho(y_bank.data() + static_cast<size_t>(i % F) * 128u, v_k.data());
        }
        for (uint32_t s_i = 0; s_i < BOBCAT_BENCH_SAMPLES; ++s_i) {
            const float *y = y_bank.data() + static_cast<size_t>(s_i % F) * 128u;
            const uint64_t c0 = bench_tsc_start();
            dec.decode_siho(y, v_k.data());
            const uint64_t c1 = bench_tsc_stop();
            cycles[s_i] = c1 - c0;
        }
    } else if (workload == "ebch_128_64_soft") {
        /* MIPP AVX-512 16-lane Decoder_BCH_fast on BCH(127, 64, t=10) */
        impl_name = "aff3ct_bch_fast_mipp_b16";
        const int n_lanes = mipp::N<int>();
        batch_frames = static_cast<uint32_t>(n_lanes);
        aff3ct::tools::BCH_polynomial_generator<int> poly_gen(127, 10, { 1, 0, 0, 1, 0, 0, 0, 1 });
        aff3ct::module::Decoder_BCH_fast<int, float> dec(64, 127, poly_gen);
        dec.set_n_frames(static_cast<size_t>(n_lanes));

        /* Reverse bits 0..126 -> X_N[126..0] to match aff3ct polynomial ascending degree */
        const int16_t *in_q8 = reinterpret_cast<const int16_t *>(bank.inputs);
        std::vector<float> y_bank(static_cast<size_t>(F) * 127u);
        for (uint32_t f = 0; f < F; ++f) {
            for (uint32_t j = 0; j < 127u; ++j) {
                y_bank[static_cast<size_t>(f) * 127u + j] = static_cast<float>(in_q8[static_cast<size_t>(f) * 128u + (126u - j)]) / 256.0f;
            }
        }
        std::vector<int> v_out(static_cast<size_t>(n_lanes) * 64u);
        for (uint32_t base = 0; base < F; base += batch_frames) {
            dec.decode_siho(y_bank.data() + static_cast<size_t>(base) * 127u, v_out.data());
            for (uint32_t l = 0; l < batch_frames; ++l) {
                uint8_t *dst = all_decoded.data() + static_cast<size_t>(base + l) * 8u;
                for (uint32_t b = 0; b < 64u; ++b) {
                    if (v_out[static_cast<size_t>(l) * 64u + (63u - b)]) bench_set_bit_msb(dst, b, 1u);
                }
            }
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) {
            std::fprintf(stderr, "aff3ct Decoder_BCH_fast message mismatch!\n");
            return 1;
        }
        const uint32_t num_batches = F / batch_frames;
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            dec.decode_siho(y_bank.data() + static_cast<size_t>((i % num_batches) * batch_frames) * 127u, v_out.data());
        }
        for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
            const float *y = y_bank.data() + static_cast<size_t>((s % num_batches) * batch_frames) * 127u;
            const uint64_t c0 = bench_tsc_start();
            dec.decode_siho(y, v_out.data());
            const uint64_t c1 = bench_tsc_stop();
            cycles[s] = c1 - c0;
        }
    } else if (workload.rfind("ldpc_", 0) == 0) {
        uint32_t parent_id = 0u;
        uint32_t u_bits = 0u;
        if (workload.find("ft8") != std::string::npos) { parent_id = 1u; u_bits = 77u; }
        else if (workload.find("datac0") != std::string::npos) { parent_id = 11u; u_bits = 112u; }
        else if (workload.find("hra112") != std::string::npos) { parent_id = 10u; u_bits = 112u; }
        else if (workload.find("tc128") != std::string::npos) { parent_id = 6u; u_bits = 64u; }
        else return 1;

        const ParentGraphDesc &gd = kParentGraphs[parent_id];
        auto H = build_aff3ct_H(parent_id);
        std::vector<unsigned> info_pos(gd.k);
        std::iota(info_pos.begin(), info_pos.end(), 0u);
        const float norm_factor = static_cast<float>(gd.scale_num) / 8.0f;

        const int16_t *in_q8 = reinterpret_cast<const int16_t *>(bank.inputs);
        std::vector<float> y_bank(static_cast<size_t>(F) * gd.n);
        for (size_t i = 0; i < y_bank.size(); ++i) {
            y_bank[i] = static_cast<float>(in_q8[i]) / 256.0f;
        }

        if (variant == "b1") {
            impl_name = "aff3ct_ldpc_layered_nms_b1";
            simd_isa = "AVX-512-autovec";
            batch_frames = 1u;
            aff3ct::tools::Update_rule_NMS<float> up_rule(norm_factor);
            aff3ct::module::Decoder_LDPC_BP_horizontal_layered<int, float, aff3ct::tools::Update_rule_NMS<float>> dec(
                gd.k, gd.n, 25, H, info_pos, up_rule, true, 1);
            std::vector<int> v_k(gd.k);
            const bool is_noisy = (workload.find("_noisy") != std::string::npos);
            acc_frames = 0u; rej_frames = 0u; wrg_frames = 0u;
            for (uint32_t f = 0; f < F; ++f) {
                const int rc = dec.decode_siho(y_bank.data() + static_cast<size_t>(f) * gd.n, v_k.data());
                uint8_t *dst = all_decoded.data() + static_cast<size_t>(f) * bank.hdr.msg_bytes;
                for (uint32_t b = 0; b < u_bits; ++b) {
                    if (v_k[b]) bench_set_bit_msb(dst, b, 1u);
                }
                if (rc != 0) {
                    if (!is_noisy) return 1;
                    ++rej_frames;
                } else if (std::memcmp(dst, bank.expected_msgs + static_cast<size_t>(f) * bank.hdr.msg_bytes, bank.hdr.msg_bytes) == 0) {
                    ++acc_frames;
                } else {
                    ++wrg_frames;
                }
            }
            if ((!is_noisy && (acc_frames != F || wrg_frames != 0u)) || acc_frames == 0u) return 1;
            for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
                dec.decode_siho(y_bank.data() + static_cast<size_t>(i % F) * gd.n, v_k.data());
            }
            for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
                const float *y = y_bank.data() + static_cast<size_t>(s % F) * gd.n;
                const uint64_t c0 = bench_tsc_start();
                dec.decode_siho(y, v_k.data());
                const uint64_t c1 = bench_tsc_stop();
                cycles[s] = c1 - c0;
            }
        } else {
            impl_name = "aff3ct_ldpc_onms_inter_b16";
            simd_isa = "AVX-512-MIPP";
            const int n_lanes = mipp::N<float>();
            batch_frames = static_cast<uint32_t>(n_lanes);
            aff3ct::module::Decoder_LDPC_BP_horizontal_layered_ONMS_inter<int, float> dec(
                gd.k, gd.n, 25, H, info_pos, norm_factor, 0.0f, true, 1);
            dec.set_n_frames(static_cast<size_t>(n_lanes));
            std::vector<int> v_out(static_cast<size_t>(n_lanes) * gd.k);
            std::vector<int8_t> cwd(static_cast<size_t>(n_lanes), 0);

            const bool is_noisy = (workload.find("_noisy") != std::string::npos);
            acc_frames = 0u; rej_frames = 0u; wrg_frames = 0u;
            for (uint32_t base = 0; base < F; base += batch_frames) {
                dec.decode_siho(y_bank.data() + static_cast<size_t>(base) * gd.n, cwd.data(), v_out.data());
                for (uint32_t l = 0; l < batch_frames; ++l) {
                    uint8_t *dst = all_decoded.data() + static_cast<size_t>(base + l) * bank.hdr.msg_bytes;
                    for (uint32_t b = 0; b < u_bits; ++b) {
                        if (v_out[static_cast<size_t>(l) * gd.k + b]) bench_set_bit_msb(dst, b, 1u);
                    }
                    // R2-P1-08: Check per-frame decoder syndrome status cwd[l] (1 = syndrome satisfied, 0 = rejected)
                    if (cwd[l] == 0) {
                        if (!is_noisy) return 1;
                        ++rej_frames;
                    } else if (std::memcmp(dst, bank.expected_msgs + static_cast<size_t>(base + l) * bank.hdr.msg_bytes, bank.hdr.msg_bytes) == 0) {
                        ++acc_frames;
                    } else {
                        ++wrg_frames;
                    }
                }
            }
            if ((!is_noisy && (acc_frames != F || wrg_frames != 0u)) || acc_frames == 0u) return 1;
            const uint32_t num_batches = F / batch_frames;
            for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
                dec.decode_siho(y_bank.data() + static_cast<size_t>((i % num_batches) * batch_frames) * gd.n, v_out.data());
            }
            for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
                const float *y = y_bank.data() + static_cast<size_t>((s % num_batches) * batch_frames) * gd.n;
                const uint64_t c0 = bench_tsc_start();
                dec.decode_siho(y, v_out.data());
                const uint64_t c1 = bench_tsc_stop();
                cycles[s] = c1 - c0;
            }
        }
    } else {
        bench_free_vec_bank(&bank);
        return 1;
    }

    bench_emit_json_result_ex(
        workload.c_str(), impl_name.c_str(), simd_isa.c_str(), "MIT",
        "aff3ct/aff3ct", AFF3CT_SHA, F, acc_frames, rej_frames, wrg_frames, batch_frames,
        cycles.data(), cycles.size(), tsc_ghz,
        all_decoded.data(), all_decoded.size());
    bench_free_vec_bank(&bank);
    return 0;
}

#include "../oracle/auflia_fp_oracle.hpp"
#include "../oracle/drat_checker.hpp"
#include "../oracle/euf_lia_oracle.hpp"
#include "../oracle/farkas_oracle.hpp"
#include "../oracle/maxsat_oracle.hpp"
#include "../oracle/nn_timed_oracle.hpp"
#include "../oracle/nra_kinduction_oracle.hpp"
#include "../oracle/sat_oracle.hpp"
#include "../oracle/sos_pctl_oracle.hpp"
#include "../solvers/v21_sos_lyapunov.hpp"
#include "../solvers/v22_dtmc_pctl.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace northstar::oracle;
using namespace northstar::sos_verify;
using namespace northstar::dtmc_verify;

namespace {

std::string sha256_bytes(const std::string& data) {
    static constexpr std::array<uint32_t, 64> K = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    auto rotr = [](uint32_t x, uint32_t n) -> uint32_t { return (x >> n) | (x << (32u - n)); };
    uint64_t bit_len = static_cast<uint64_t>(data.size()) * 8ULL;
    std::vector<uint8_t> msg(data.begin(), data.end());
    msg.push_back(0x80u);
    while ((msg.size() % 64) != 56) msg.push_back(0x00u);
    for (int i = 7; i >= 0; --i) msg.push_back(static_cast<uint8_t>((bit_len >> (i * 8)) & 0xFFu));

    std::array<uint32_t, 8> h = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    for (std::size_t chunk = 0; chunk < msg.size(); chunk += 64) {
        std::array<uint32_t, 64> w{};
        for (int i = 0; i < 16; ++i) {
            std::size_t off = chunk + static_cast<std::size_t>(i * 4);
            w[static_cast<std::size_t>(i)] =
                (static_cast<uint32_t>(msg[off]) << 24) |
                (static_cast<uint32_t>(msg[off + 1]) << 16) |
                (static_cast<uint32_t>(msg[off + 2]) << 8) |
                (static_cast<uint32_t>(msg[off + 3]));
        }
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr(w[static_cast<std::size_t>(i - 15)], 7) ^
                          rotr(w[static_cast<std::size_t>(i - 15)], 18) ^
                          (w[static_cast<std::size_t>(i - 15)] >> 3);
            uint32_t s1 = rotr(w[static_cast<std::size_t>(i - 2)], 17) ^
                          rotr(w[static_cast<std::size_t>(i - 2)], 19) ^
                          (w[static_cast<std::size_t>(i - 2)] >> 10);
            w[static_cast<std::size_t>(i)] = w[static_cast<std::size_t>(i - 16)] + s0 +
                                             w[static_cast<std::size_t>(i - 7)] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t temp1 = hh + S1 + ch + K[static_cast<std::size_t>(i)] + w[static_cast<std::size_t>(i)];
            uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t temp2 = S0 + maj;
            hh = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (uint32_t x : h) oss << std::setw(8) << x;
    return oss.str();
}

std::string sha256_file(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return sha256_bytes(oss.str());
}

} // namespace

int main() {
    std::filesystem::create_directories("results");

    std::cout << "=============================================================================\n";
    std::cout << " NorthStar-Verify v9.0.0 — Certified SOS Lyapunov/CBF & DTMC PCTL/MTTF Suite\n";
    std::cout << "=============================================================================\n\n";

    int total_checks = 0;
    int passed_checks = 0;
    int failed_checks = 0;

    // ------------------------------------------------------------------
    // Section 1: Certified Polynomial SOS Lyapunov & Control-Barrier (7 systems)
    // ------------------------------------------------------------------
    std::cout << "[1/3] Certified Polynomial SOS Lyapunov & Control-Barrier (7 nonlinear systems)...\n";
    auto sos_suite = build_sos_benchmark_suite();
    std::vector<SosVerifyResult> sos_results;
    int sos_passed = 0;
    double max_sos_id_err = 0.0;
    double min_sos_pivot = 1e9;

    for (const auto& bench : sos_suite) {
        SosVerifyResult r = verify_sos_benchmark(bench);
        bool ok = r.certified && (r.status == bench.expected_status);
        ++total_checks;
        if (ok) {
            ++passed_checks;
            ++sos_passed;
        } else {
            ++failed_checks;
        }
        max_sos_id_err = std::max(max_sos_id_err, r.max_poly_identity_err);
        if (r.status != SosStatus::UNSTABLE) {
            min_sos_pivot = std::min(min_sos_pivot, r.min_cholesky_pivot);
        }

        std::cout << "  " << std::left << std::setw(36) << r.name
                  << " | " << std::setw(12) << sos_status_str(r.status)
                  << " | min_piv=" << std::fixed << std::setprecision(4) << std::setw(7) << r.min_cholesky_pivot
                  << " | id_err=" << std::scientific << std::setprecision(2) << r.max_poly_identity_err
                  << " | solve=" << std::fixed << std::setprecision(3) << r.solve_ms << " ms"
                  << " | cert=" << (ok ? "PASS" : "FAIL") << "\n";
        sos_results.push_back(std::move(r));
    }

    // ------------------------------------------------------------------
    // Section 2: Certified DTMC Exact PCTL & MTTF Reliability (6 models)
    // ------------------------------------------------------------------
    std::cout << "\n[2/3] Certified DTMC Exact PCTL & MTTF Reliability (6 infrastructure models)...\n";
    auto dtmc_suite = build_dtmc_benchmark_suite();
    std::vector<DtmcVerifyResult> dtmc_results;
    int dtmc_passed = 0;
    double max_dtmc_res = 0.0;

    for (const auto& bench : dtmc_suite) {
        DtmcVerifyResult r = verify_dtmc_pctl(bench.name, bench.domain, bench.time_unit, bench.model);
        bool ok = r.certified && (r.verdict == bench.expected_verdict);
        ++total_checks;
        if (ok) {
            ++passed_checks;
            ++dtmc_passed;
        } else {
            ++failed_checks;
        }
        max_dtmc_res = std::max(max_dtmc_res, std::max(r.reach_residual_inf, r.mttf_residual_inf));

        std::cout << "  " << std::left << std::setw(36) << r.name
                  << " | " << std::setw(9) << pctl_verdict_str(r.verdict)
                  << " | P_hi=" << std::scientific << std::setprecision(3) << r.p_hi
                  << " | avail=" << std::fixed << std::setprecision(4) << r.availability_pct << "%"
                  << " | MTTF=" << std::setprecision(1) << r.mttf_init << " " << r.time_unit
                  << " | cert=" << (ok ? "PASS" : "FAIL") << "\n";
        dtmc_results.push_back(std::move(r));
    }

    // ------------------------------------------------------------------
    // Section 3: 4-Core OpenMP 64-Curve Reliability Parameter Sweep
    // ------------------------------------------------------------------
    std::cout << "\n[3/3] 4-Core OpenMP DTMC Reliability Parameter Sweep (64 curves)...\n";
    DtmcOmpSweepResult sweep = run_dtmc_omp_sweep(64, 4);
    bool sweep_ok = (sweep.certified_curves == sweep.total_curves && sweep.total_curves == 64);
    ++total_checks;
    if (sweep_ok) {
        ++passed_checks;
    } else {
        ++failed_checks;
    }
    std::cout << "  64-Curve AI Campus N-1-1 Sweep | certified=" << sweep.certified_curves << "/" << sweep.total_curves
              << " | SATISFIED=" << sweep.satisfied_curves << " | VIOLATED=" << sweep.violated_curves
              << " | 1T=" << std::fixed << std::setprecision(3) << sweep.time_1t_ms << " ms"
              << " | 4T=" << sweep.time_4t_ms << " ms"
              << " | speedup=" << std::setprecision(2) << sweep.speedup_4t << "x\n";

    std::string v1_sha = sha256_file("oracle/sat_oracle.hpp");
    std::string v2_sha = sha256_file("oracle/drat_checker.hpp");
    std::string v3_sha = sha256_file("oracle/maxsat_oracle.hpp");
    std::string v4_sha = sha256_file("oracle/farkas_oracle.hpp");
    std::string v5_sha = sha256_file("oracle/nra_kinduction_oracle.hpp");
    std::string v6_sha = sha256_file("oracle/euf_lia_oracle.hpp");
    std::string v7_sha = sha256_file("oracle/auflia_fp_oracle.hpp");
    std::string v8_sha = sha256_file("oracle/nn_timed_oracle.hpp");
    std::string v9_sha = sha256_file("oracle/sos_pctl_oracle.hpp");

    std::ofstream ofs("results/verify_v9_benchmarks.json");
    ofs << std::scientific << std::setprecision(12);
    ofs << "{\n";
    ofs << "  \"version\": \"9.0.0\",\n";
    ofs << "  \"measured_on_silicon\": true,\n";
    ofs << "  \"gpu_measured\": false,\n";
    ofs << "  \"oracle_v1_sha256\": \"" << v1_sha << "\",\n";
    ofs << "  \"oracle_v2_sha256\": \"" << v2_sha << "\",\n";
    ofs << "  \"oracle_v3_sha256\": \"" << v3_sha << "\",\n";
    ofs << "  \"oracle_v4_sha256\": \"" << v4_sha << "\",\n";
    ofs << "  \"oracle_v5_sha256\": \"" << v5_sha << "\",\n";
    ofs << "  \"oracle_v6_sha256\": \"" << v6_sha << "\",\n";
    ofs << "  \"oracle_v7_sha256\": \"" << v7_sha << "\",\n";
    ofs << "  \"oracle_v8_sha256\": \"" << v8_sha << "\",\n";
    ofs << "  \"oracle_v9_sha256\": \"" << v9_sha << "\",\n";
    ofs << "  \"summary\": {\n";
    ofs << "    \"total_checks\": " << total_checks << ",\n";
    ofs << "    \"passed_checks\": " << passed_checks << ",\n";
    ofs << "    \"failed_checks\": " << failed_checks << ",\n";
    ofs << "    \"sos_lyapunov_passed\": " << sos_passed << ",\n";
    ofs << "    \"sos_lyapunov_total\": " << sos_results.size() << ",\n";
    ofs << "    \"dtmc_pctl_passed\": " << dtmc_passed << ",\n";
    ofs << "    \"dtmc_pctl_total\": " << dtmc_results.size() << ",\n";
    ofs << "    \"min_sos_cholesky_pivot\": " << std::fixed << std::setprecision(6) << min_sos_pivot << ",\n";
    ofs << "    \"max_sos_identity_err\": " << std::scientific << std::setprecision(6) << max_sos_id_err << ",\n";
    ofs << "    \"max_dtmc_linear_residual\": " << max_dtmc_res << ",\n";
    ofs << "    \"omp_sweep_curves_certified\": " << sweep.certified_curves << ",\n";
    ofs << "    \"omp_sweep_curves_total\": " << sweep.total_curves << ",\n";
    ofs << "    \"omp_sweep_1t_ms\": " << std::fixed << std::setprecision(6) << sweep.time_1t_ms << ",\n";
    ofs << "    \"omp_sweep_4t_ms\": " << sweep.time_4t_ms << ",\n";
    ofs << "    \"omp_sweep_speedup_4t\": " << sweep.speedup_4t << "\n";
    ofs << "  },\n";

    ofs << "  \"certified_sos_lyapunov\": [\n";
    for (std::size_t i = 0; i < sos_results.size(); ++i) {
        const auto& r = sos_results[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << r.name << "\",\n";
        ofs << "      \"domain\": \"" << r.domain << "\",\n";
        ofs << "      \"status\": \"" << sos_status_str(r.status) << "\",\n";
        ofs << "      \"certified\": " << (r.certified ? "true" : "false") << ",\n";
        ofs << "      \"solve_ms\": " << std::fixed << std::setprecision(6) << r.solve_ms << ",\n";
        ofs << "      \"num_vars\": " << r.num_vars << ",\n";
        ofs << "      \"gram_dim\": " << r.gram_dim << ",\n";
        ofs << "      \"min_cholesky_pivot\": " << std::fixed << std::setprecision(6) << r.min_cholesky_pivot << ",\n";
        ofs << "      \"max_poly_identity_err\": " << std::scientific << std::setprecision(6) << r.max_poly_identity_err << ",\n";
        ofs << "      \"max_symmetry_err\": " << r.max_symmetry_err << ",\n";
        ofs << "      \"unstable_lambda\": " << std::fixed << std::setprecision(6) << r.unstable_lambda << "\n";
        ofs << "    }" << (i + 1 < sos_results.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    ofs << "  \"certified_dtmc_pctl\": [\n";
    for (std::size_t i = 0; i < dtmc_results.size(); ++i) {
        const auto& r = dtmc_results[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << r.name << "\",\n";
        ofs << "      \"domain\": \"" << r.domain << "\",\n";
        ofs << "      \"time_unit\": \"" << r.time_unit << "\",\n";
        ofs << "      \"verdict\": \"" << pctl_verdict_str(r.verdict) << "\",\n";
        ofs << "      \"certified\": " << (r.certified ? "true" : "false") << ",\n";
        ofs << "      \"solve_ms\": " << std::fixed << std::setprecision(6) << r.solve_ms << ",\n";
        ofs << "      \"num_states\": " << r.num_states << ",\n";
        ofs << "      \"horizon\": " << r.horizon << ",\n";
        ofs << "      \"pctl_threshold\": " << std::scientific << std::setprecision(6) << r.pctl_threshold << ",\n";
        ofs << "      \"p_point\": " << std::scientific << std::setprecision(10) << r.p_point << ",\n";
        ofs << "      \"p_lo\": " << r.p_lo << ",\n";
        ofs << "      \"p_hi\": " << r.p_hi << ",\n";
        ofs << "      \"availability_pct\": " << std::fixed << std::setprecision(6) << r.availability_pct << ",\n";
        ofs << "      \"mttf_init\": " << std::fixed << std::setprecision(4) << r.mttf_init << ",\n";
        ofs << "      \"reach_residual_inf\": " << std::scientific << std::setprecision(6) << r.reach_residual_inf << ",\n";
        ofs << "      \"mttf_residual_inf\": " << r.mttf_residual_inf << ",\n";
        ofs << "      \"max_row_sum_err\": " << r.max_row_sum_err << "\n";
        ofs << "    }" << (i + 1 < dtmc_results.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    ofs << "  \"omp_reliability_sweep\": {\n";
    ofs << "    \"total_curves\": " << sweep.total_curves << ",\n";
    ofs << "    \"certified_curves\": " << sweep.certified_curves << ",\n";
    ofs << "    \"satisfied_curves\": " << sweep.satisfied_curves << ",\n";
    ofs << "    \"violated_curves\": " << sweep.violated_curves << ",\n";
    ofs << "    \"time_1t_ms\": " << std::fixed << std::setprecision(6) << sweep.time_1t_ms << ",\n";
    ofs << "    \"time_4t_ms\": " << sweep.time_4t_ms << ",\n";
    ofs << "    \"speedup_4t\": " << sweep.speedup_4t << "\n";
    ofs << "  }\n";
    ofs << "}\n";
    ofs.close();

    std::cout << "\nSummary: " << passed_checks << "/" << total_checks << " v9.0.0 checks passed "
              << "(SOS min_piv=" << std::fixed << std::setprecision(4) << min_sos_pivot
              << ", max_id_err=" << std::scientific << std::setprecision(2) << max_sos_id_err
              << ", DTMC max_res=" << max_dtmc_res << ").\n";
    std::cout << "Wrote results/verify_v9_benchmarks.json\n";
    return (failed_checks == 0) ? 0 : 1;
}

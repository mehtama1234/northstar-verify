#include "../oracle/auflia_fp_oracle.hpp"
#include "../oracle/drat_checker.hpp"
#include "../oracle/euf_lia_oracle.hpp"
#include "../oracle/farkas_oracle.hpp"
#include "../oracle/ltl_hybrid_oracle.hpp"
#include "../oracle/maxsat_oracle.hpp"
#include "../oracle/nn_timed_oracle.hpp"
#include "../oracle/nra_kinduction_oracle.hpp"
#include "../oracle/sat_oracle.hpp"
#include "../oracle/sos_pctl_oracle.hpp"
#include "../solvers/v23_ltl_buchi.hpp"
#include "../solvers/v24_hybrid_flowpipe.hpp"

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
using namespace northstar::ltl_verify;
using namespace northstar::hybrid_verify;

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

    std::cout << "================================================================================\n";
    std::cout << " NorthStar-Verify v10.0.0 — Certified LTL Buchi & Hybrid Flowpipe Suite\n";
    std::cout << "================================================================================\n\n";

    int total_checks = 0;
    int passed_checks = 0;
    int failed_checks = 0;

    // ------------------------------------------------------------------
    // Section 1: Certified LTL Nested-DFS Buchi Model Checker (6 protocols)
    // ------------------------------------------------------------------
    std::cout << "[1/3] Certified LTL Nested-DFS Buchi Model Checker (6 reactive protocols)...\n";
    auto ltl_suite = build_ltl_benchmark_suite();
    std::vector<LtlVerifyResult> ltl_results;
    int ltl_passed = 0;
    uint64_t total_ltl_transitions = 0;

    for (const auto& bench : ltl_suite) {
        LtlVerifyResult r = verify_ltl_benchmark(bench);
        bool ok = r.certified && (r.verdict == bench.expected_verdict);
        ++total_checks;
        if (ok) {
            ++passed_checks;
            ++ltl_passed;
        } else {
            ++failed_checks;
        }
        total_ltl_transitions += r.transitions_checked;

        std::cout << "  " << std::left << std::setw(38) << r.name
                  << " | " << std::setw(9) << ltl_verdict_str(r.verdict)
                  << " | prod=" << std::setw(4) << r.product_states_explored
                  << " | trans=" << std::setw(5) << r.transitions_checked;
        if (r.verdict == LtlVerdict::SATISFIED) {
            std::cout << " | sccs=" << std::setw(4) << r.scc_count;
        } else {
            std::cout << " | lasso=" << r.lasso_prefix_len << "+" << r.lasso_cycle_len;
        }
        std::cout << " | solve=" << std::fixed << std::setprecision(3) << r.solve_ms << " ms"
                  << " | cert=" << (ok ? "PASS" : "FAIL") << "\n";
        ltl_results.push_back(std::move(r));
    }

    // ------------------------------------------------------------------
    // Section 2: Certified Hybrid-Automaton Outward-Rounded Flowpipe (6 systems)
    // ------------------------------------------------------------------
    std::cout << "\n[2/3] Certified Hybrid-Automaton Outward-Rounded Flowpipe (6 cyber-physical systems)...\n";
    auto hyb_suite = build_hybrid_benchmark_suite();
    std::vector<HybridVerifyResult> hyb_results;
    int hyb_passed = 0;
    uint64_t total_rk4_trajs = 0;
    uint64_t total_rk4_unsound = 0;

    for (const auto& bench : hyb_suite) {
        HybridVerifyResult r = verify_hybrid_benchmark(bench);
        bool ok = r.certified && (r.status == bench.expected_status);
        ++total_checks;
        if (ok) {
            ++passed_checks;
            ++hyb_passed;
        } else {
            ++failed_checks;
        }
        total_rk4_trajs += r.rk4_trajectories_checked;
        total_rk4_unsound += r.rk4_unsound_count;

        std::cout << "  " << std::left << std::setw(38) << r.name
                  << " | " << std::setw(6) << hybrid_status_str(r.status)
                  << " | segs=" << std::setw(4) << r.segments_checked
                  << " | sw=" << std::setw(3) << r.mode_switches_checked
                  << " | rk4=" << std::setw(4) << r.rk4_trajectories_checked
                  << " | uns=" << r.rk4_unsound_count
                  << " | solve=" << std::fixed << std::setprecision(3) << r.solve_ms << " ms"
                  << " | cert=" << (ok ? "PASS" : "FAIL") << "\n";
        hyb_results.push_back(std::move(r));
    }

    // ------------------------------------------------------------------
    // Section 3: 4-Core OpenMP Multi-Initial-Box Flowpipe Refinement (64 boxes)
    // ------------------------------------------------------------------
    std::cout << "\n[3/3] 4-Core OpenMP Multi-Initial-Box Flowpipe Refinement (64 sub-boxes)...\n";
    HybridOmpRefinementResult omp_res = run_hybrid_omp_refinement(8, 4);
    bool omp_ok = (omp_res.certified_boxes == omp_res.total_boxes &&
                   omp_res.total_boxes == 64 &&
                   omp_res.combined_grid_certified &&
                   omp_res.speedup_4t >= 1.5);
    ++total_checks;
    if (omp_ok) {
        ++passed_checks;
    } else {
        ++failed_checks;
    }
    std::cout << "  64-Box AI-Rack Thermostat Refinement | certified=" << omp_res.certified_boxes << "/" << omp_res.total_boxes
              << " | segs=" << omp_res.total_segments
              << " | 1T=" << std::fixed << std::setprecision(3) << omp_res.time_1t_ms << " ms"
              << " | 4T=" << omp_res.time_4t_ms << " ms"
              << " | speedup=" << std::setprecision(2) << omp_res.speedup_4t << "x"
              << " | grid=" << (omp_res.combined_grid_certified ? "PASS" : "FAIL") << "\n";

    std::string v1_sha  = sha256_file("oracle/sat_oracle.hpp");
    std::string v2_sha  = sha256_file("oracle/drat_checker.hpp");
    std::string v3_sha  = sha256_file("oracle/maxsat_oracle.hpp");
    std::string v4_sha  = sha256_file("oracle/farkas_oracle.hpp");
    std::string v5_sha  = sha256_file("oracle/nra_kinduction_oracle.hpp");
    std::string v6_sha  = sha256_file("oracle/euf_lia_oracle.hpp");
    std::string v7_sha  = sha256_file("oracle/auflia_fp_oracle.hpp");
    std::string v8_sha  = sha256_file("oracle/nn_timed_oracle.hpp");
    std::string v9_sha  = sha256_file("oracle/sos_pctl_oracle.hpp");
    std::string v10_sha = sha256_file("oracle/ltl_hybrid_oracle.hpp");

    std::ofstream ofs("results/verify_v10_benchmarks.json");
    ofs << "{\n";
    ofs << "  \"version\": \"10.0.0\",\n";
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
    ofs << "  \"oracle_v10_sha256\": \"" << v10_sha << "\",\n";
    ofs << "  \"summary\": {\n";
    ofs << "    \"total_checks\": " << total_checks << ",\n";
    ofs << "    \"passed_checks\": " << passed_checks << ",\n";
    ofs << "    \"failed_checks\": " << failed_checks << ",\n";
    ofs << "    \"ltl_buchi_passed\": " << ltl_passed << ",\n";
    ofs << "    \"ltl_buchi_total\": " << ltl_results.size() << ",\n";
    ofs << "    \"hybrid_flowpipe_passed\": " << hyb_passed << ",\n";
    ofs << "    \"hybrid_flowpipe_total\": " << hyb_results.size() << ",\n";
    ofs << "    \"total_ltl_transitions_checked\": " << total_ltl_transitions << ",\n";
    ofs << "    \"total_rk4_trajectories_checked\": " << total_rk4_trajs << ",\n";
    ofs << "    \"total_rk4_unsound_count\": " << total_rk4_unsound << ",\n";
    ofs << "    \"omp_boxes_certified\": " << omp_res.certified_boxes << ",\n";
    ofs << "    \"omp_boxes_total\": " << omp_res.total_boxes << ",\n";
    ofs << "    \"omp_refinement_1t_ms\": " << std::fixed << std::setprecision(6) << omp_res.time_1t_ms << ",\n";
    ofs << "    \"omp_refinement_4t_ms\": " << omp_res.time_4t_ms << ",\n";
    ofs << "    \"omp_refinement_speedup_4t\": " << omp_res.speedup_4t << "\n";
    ofs << "  },\n";

    ofs << "  \"certified_ltl_buchi\": [\n";
    for (std::size_t i = 0; i < ltl_results.size(); ++i) {
        const auto& r = ltl_results[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << r.name << "\",\n";
        ofs << "      \"domain\": \"" << r.domain << "\",\n";
        ofs << "      \"formula\": \"" << r.formula_str << "\",\n";
        ofs << "      \"verdict\": \"" << ltl_verdict_str(r.verdict) << "\",\n";
        ofs << "      \"certified\": " << (r.certified ? "true" : "false") << ",\n";
        ofs << "      \"solve_ms\": " << std::fixed << std::setprecision(6) << r.solve_ms << ",\n";
        ofs << "      \"kripke_states\": " << r.kripke_states << ",\n";
        ofs << "      \"buchi_states\": " << r.buchi_states << ",\n";
        ofs << "      \"product_states\": " << r.product_states_explored << ",\n";
        ofs << "      \"transitions_checked\": " << r.transitions_checked << ",\n";
        ofs << "      \"scc_count\": " << r.scc_count << ",\n";
        ofs << "      \"lasso_prefix_len\": " << r.lasso_prefix_len << ",\n";
        ofs << "      \"lasso_cycle_len\": " << r.lasso_cycle_len << ",\n";
        ofs << "      \"oracle_reason\": \"" << r.oracle_reason << "\"\n";
        ofs << "    }" << (i + 1 < ltl_results.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    ofs << "  \"certified_hybrid_flowpipe\": [\n";
    for (std::size_t i = 0; i < hyb_results.size(); ++i) {
        const auto& r = hyb_results[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << r.name << "\",\n";
        ofs << "      \"domain\": \"" << r.domain << "\",\n";
        ofs << "      \"status\": \"" << hybrid_status_str(r.status) << "\",\n";
        ofs << "      \"certified\": " << (r.certified ? "true" : "false") << ",\n";
        ofs << "      \"solve_ms\": " << std::fixed << std::setprecision(6) << r.solve_ms << ",\n";
        ofs << "      \"num_modes\": " << r.num_modes << ",\n";
        ofs << "      \"segments_checked\": " << r.segments_checked << ",\n";
        ofs << "      \"mode_switches_checked\": " << r.mode_switches_checked << ",\n";
        ofs << "      \"rk4_trajectories_checked\": " << r.rk4_trajectories_checked << ",\n";
        ofs << "      \"rk4_unsound_count\": " << r.rk4_unsound_count << ",\n";
        ofs << "      \"bad_time\": " << r.bad_time << ",\n";
        ofs << "      \"oracle_reason\": \"" << r.oracle_reason << "\"\n";
        ofs << "    }" << (i + 1 < hyb_results.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    ofs << "  \"omp_hybrid_refinement\": {\n";
    ofs << "    \"total_boxes\": " << omp_res.total_boxes << ",\n";
    ofs << "    \"certified_boxes\": " << omp_res.certified_boxes << ",\n";
    ofs << "    \"total_segments\": " << omp_res.total_segments << ",\n";
    ofs << "    \"combined_grid_certified\": " << (omp_res.combined_grid_certified ? "true" : "false") << ",\n";
    ofs << "    \"time_1t_ms\": " << std::fixed << std::setprecision(6) << omp_res.time_1t_ms << ",\n";
    ofs << "    \"time_4t_ms\": " << omp_res.time_4t_ms << ",\n";
    ofs << "    \"speedup_4t\": " << omp_res.speedup_4t << "\n";
    ofs << "  }\n";
    ofs << "}\n";
    ofs.close();

    std::cout << "\n================================================================================\n";
    std::cout << " v10.0.0 Summary: " << passed_checks << "/" << total_checks
              << " certified (0 failures=" << (failed_checks == 0 ? "YES" : "NO")
              << ") -> results/verify_v10_benchmarks.json\n";
    std::cout << "================================================================================\n";
    return (failed_checks == 0) ? 0 : 1;
}

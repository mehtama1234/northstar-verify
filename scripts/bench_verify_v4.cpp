#include "../benchmarks/cnf_suite.hpp"
#include "../oracle/drat_checker.hpp"
#include "../oracle/farkas_oracle.hpp"
#include "../oracle/maxsat_oracle.hpp"
#include "../oracle/sat_oracle.hpp"
#include "../solvers/v10_certified_lra_simplex.hpp"
#include "../solvers/v11_drone_cbf_safety.hpp"
#include "../solvers/v12_parallel_drat_portfolio.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace northstar::oracle;
using namespace northstar::lra;
using namespace northstar::drone;
using namespace northstar::solvers;
using namespace northstar::benchmarks;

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

const char* status_str(SolveStatus s) {
    switch (s) {
        case SolveStatus::SAT: return "SAT";
        case SolveStatus::UNSAT: return "UNSAT";
        case SolveStatus::UNKNOWN: return "UNKNOWN";
    }
    return "UNKNOWN";
}

struct ParallelBenchRecord {
    std::string name;
    std::string family;
    int num_vars = 0;
    int num_clauses = 0;
    SolveStatus status = SolveStatus::UNKNOWN;
    double single_ms = 0.0;
    double parallel_ms = 0.0;
    double speedup = 1.0;
    uint64_t conflicts_1t = 0;
    uint64_t conflicts_4t = 0;
    int winning_worker = -1;
    std::string winning_strategy;
    uint64_t drat_steps = 0;
    double verify_ms = 0.0;
    bool certified_1t = false;
    bool certified_4t = false;
};

} // namespace

int main() {
    std::filesystem::create_directories("results");

    std::cout << "====================================================================\n";
    std::cout << " NorthStar-Verify v4.0.0 — Farkas LRA/LP, Drone CBF & Parallel DRAT\n";
    std::cout << "====================================================================\n\n";

    int total_checks = 0;
    int passed_checks = 0;
    int failed_checks = 0;

    // ------------------------------------------------------------------
    // Section 1: Certified Two-Phase Simplex QF_LRA & Strong-Duality LP
    // ------------------------------------------------------------------
    std::cout << "[1/3] Certified Two-Phase Simplex QF_LRA & Strong-Duality LP (8 benchmarks)...\n";
    auto lra_suite = build_lra_lp_suite();
    std::vector<LraSolveResult> lra_results;
    for (const auto& bench : lra_suite) {
        LraSolveResult r = solve_and_certify_lra(bench.name, bench.inst, bench.solve_lp);
        bool ok = r.certified && (r.status == bench.expected_status);
        ++total_checks;
        if (ok) ++passed_checks; else ++failed_checks;

        std::cout << "  " << std::left << std::setw(36) << r.name
                  << " | " << std::setw(10) << lra_status_str(r.status)
                  << " | pivots=" << std::setw(3) << (r.phase1_pivots + r.phase2_pivots)
                  << " | solve=" << std::fixed << std::setprecision(3) << r.solve_ms << " ms"
                  << " | cert=" << (ok ? "PASS" : "FAIL");
        if (r.status == LraStatus::LP_OPTIMAL) {
            std::cout << " (obj=" << std::setprecision(2) << r.objective
                      << ", gap=" << std::scientific << std::setprecision(1) << r.duality_gap << std::fixed << ")";
        } else if (r.status == LraStatus::UNSAT) {
            std::cout << " (yTb=" << std::setprecision(2) << r.farkas_yTb
                      << ", ||yTA||=" << std::scientific << std::setprecision(1) << r.farkas_yTA_inf << std::fixed << ")";
        }
        std::cout << "\n";
        lra_results.push_back(std::move(r));
    }

    // ------------------------------------------------------------------
    // Section 2: Certified 16-Bit Fixed-Point Autonomous Drone CBF Safety
    // ------------------------------------------------------------------
    std::cout << "\n[2/3] Certified 16-Bit Autonomous Drone Emergency-Braking Geofence (QF_BV + DRAT)...\n";
    std::vector<DroneSafetyResult> drone_results;
    drone_results.push_back(prove_drone_geofence_safe_16bit());
    drone_results.push_back(prove_drone_latency_compensated_safe_16bit());
    drone_results.push_back(synthesize_drone_latency_bug_16bit());
    drone_results.push_back(synthesize_drone_degraded_brake_bug_16bit());

    const std::vector<SolveStatus> drone_expected = {
        SolveStatus::UNSAT, SolveStatus::UNSAT, SolveStatus::SAT, SolveStatus::SAT
    };
    for (std::size_t i = 0; i < drone_results.size(); ++i) {
        const auto& dr = drone_results[i];
        bool ok = dr.certified && (dr.smt.status == drone_expected[i]);
        ++total_checks;
        if (ok) ++passed_checks; else ++failed_checks;

        std::cout << "  " << std::left << std::setw(40) << dr.name
                  << " | " << std::setw(5) << status_str(dr.smt.status)
                  << " | solve=" << std::fixed << std::setprecision(2) << dr.smt.solve_ms << " ms";
        if (dr.smt.status == SolveStatus::UNSAT) {
            std::cout << " | DRAT=" << dr.smt.drat_steps << " steps";
        } else if (dr.has_counterexample) {
            std::cout << " | CE(v0=" << dr.ce_eval.v0
                      << ", d_wall=" << dr.ce_eval.d_wall
                      << ", d_safe=" << dr.ce_eval.d_safe
                      << ", d_stop=" << dr.ce_eval.d_stop << ")";
        }
        std::cout << " | cert=" << (ok ? "PASS" : "FAIL") << "\n";
    }

    // ------------------------------------------------------------------
    // Section 3: Certified 4-Core Parallel CDCL+DRAT Portfolio vs 1T v4
    // ------------------------------------------------------------------
    std::cout << "\n[3/3] Certified 4-Core Parallel CDCL+DRAT Portfolio vs 1-Thread v4_cdcl_inproc...\n";
    struct ParTarget {
        std::string name;
        std::string family;
        SolveStatus expected;
        CNF cnf;
    };
    std::vector<ParTarget> par_targets;
    par_targets.push_back({"PHP-7", "Pigeonhole", SolveStatus::UNSAT, generate_php(7)});
    par_targets.push_back({"PHP-8", "Pigeonhole", SolveStatus::UNSAT, generate_php(8)});
    par_targets.push_back({"Miter-Adder-12bit", "HW-Miter", SolveStatus::UNSAT, generate_adder_equivalence_miter(12)});
    par_targets.push_back({"NQueens-20", "N-Queens", SolveStatus::SAT, generate_nqueens(20)});

    std::vector<ParallelBenchRecord> par_results;
    double log_speedup_sum = 0.0;
    for (const auto& t : par_targets) {
        auto r1 = solve_and_certify_v12_parallel_drat(t.cnf, 1, 30000.0);
        auto r4 = solve_and_certify_v12_parallel_drat(t.cnf, 4, 30000.0);

        ParallelBenchRecord rec;
        rec.name = t.name;
        rec.family = t.family;
        rec.num_vars = t.cnf.num_vars;
        rec.num_clauses = static_cast<int>(t.cnf.clauses.size());
        rec.status = r4.status;
        rec.single_ms = r1.solve_ms;
        rec.parallel_ms = r4.solve_ms;
        rec.speedup = (r4.solve_ms > 1e-6) ? (r1.solve_ms / r4.solve_ms) : 1.0;
        rec.conflicts_1t = r1.conflicts;
        rec.conflicts_4t = r4.conflicts;
        rec.winning_worker = r4.winning_worker;
        rec.winning_strategy = r4.winning_strategy;
        rec.drat_steps = r4.drat_steps;
        rec.verify_ms = r4.verify_ms;
        rec.certified_1t = r1.certified;
        rec.certified_4t = r4.certified;

        bool ok = r1.certified && r4.certified && (r1.status == t.expected) && (r4.status == t.expected);
        ++total_checks;
        if (ok) ++passed_checks; else ++failed_checks;
        log_speedup_sum += std::log(std::max(0.01, rec.speedup));

        std::cout << "  " << std::left << std::setw(20) << rec.name
                  << " | " << std::setw(5) << status_str(rec.status)
                  << " | 1T=" << std::fixed << std::setprecision(2) << std::setw(8) << rec.single_ms << " ms"
                  << " | 4T=" << std::setw(8) << rec.parallel_ms << " ms"
                  << " | speedup=" << std::setprecision(2) << rec.speedup << "x"
                  << " | win=" << rec.winning_strategy
                  << " | cert=" << (ok ? "PASS" : "FAIL") << "\n";
        par_results.push_back(std::move(rec));
    }
    double geomean_speedup = std::exp(log_speedup_sum / static_cast<double>(par_results.size()));

    // ------------------------------------------------------------------
    // Write results/verify_v4_results.json
    // ------------------------------------------------------------------
    std::string v1_sha = sha256_file("oracle/sat_oracle.hpp");
    std::string v2_sha = sha256_file("oracle/drat_checker.hpp");
    std::string v3_sha = sha256_file("oracle/maxsat_oracle.hpp");
    std::string v4_sha = sha256_file("oracle/farkas_oracle.hpp");

    std::ofstream ofs("results/verify_v4_results.json");
    ofs << std::fixed << std::setprecision(6);
    ofs << "{\n";
    ofs << "  \"version\": \"4.0.0\",\n";
    ofs << "  \"measured_on_silicon\": true,\n";
    ofs << "  \"gpu_measured\": false,\n";
    ofs << "  \"oracle_v1_sha256\": \"" << v1_sha << "\",\n";
    ofs << "  \"oracle_v2_sha256\": \"" << v2_sha << "\",\n";
    ofs << "  \"oracle_v3_sha256\": \"" << v3_sha << "\",\n";
    ofs << "  \"oracle_v4_sha256\": \"" << v4_sha << "\",\n";
    ofs << "  \"summary\": {\n";
    ofs << "    \"total_checks\": " << total_checks << ",\n";
    ofs << "    \"passed_checks\": " << passed_checks << ",\n";
    ofs << "    \"failed_checks\": " << failed_checks << ",\n";
    ofs << "    \"parallel_geomean_speedup\": " << geomean_speedup << "\n";
    ofs << "  },\n";

    // LRA / LP array
    ofs << "  \"certified_lra_lp\": [\n";
    for (std::size_t i = 0; i < lra_results.size(); ++i) {
        const auto& r = lra_results[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << r.name << "\",\n";
        ofs << "      \"mode\": \"" << r.mode << "\",\n";
        ofs << "      \"status\": \"" << lra_status_str(r.status) << "\",\n";
        ofs << "      \"num_vars\": " << r.num_vars << ",\n";
        ofs << "      \"num_constraints\": " << r.num_constraints << ",\n";
        ofs << "      \"phase1_pivots\": " << r.phase1_pivots << ",\n";
        ofs << "      \"phase2_pivots\": " << r.phase2_pivots << ",\n";
        ofs << "      \"objective\": " << r.objective << ",\n";
        ofs << "      \"dual_objective\": " << r.dual_objective << ",\n";
        ofs << "      \"duality_gap\": " << std::scientific << std::setprecision(4) << r.duality_gap << std::fixed << std::setprecision(6) << ",\n";
        ofs << "      \"max_primal_violation\": " << std::scientific << std::setprecision(4) << r.max_primal_violation << std::fixed << std::setprecision(6) << ",\n";
        ofs << "      \"farkas_yTA_inf\": " << std::scientific << std::setprecision(4) << r.farkas_yTA_inf << std::fixed << std::setprecision(6) << ",\n";
        ofs << "      \"farkas_yTb\": " << r.farkas_yTb << ",\n";
        ofs << "      \"solve_ms\": " << r.solve_ms << ",\n";
        ofs << "      \"verify_ms\": " << r.verify_ms << ",\n";
        ofs << "      \"certified\": " << (r.certified ? "true" : "false") << "\n";
        ofs << "    }" << (i + 1 < lra_results.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    // Drone CBF Safety array
    ofs << "  \"drone_cbf_safety\": [\n";
    for (std::size_t i = 0; i < drone_results.size(); ++i) {
        const auto& dr = drone_results[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << dr.name << "\",\n";
        ofs << "      \"status\": \"" << status_str(dr.smt.status) << "\",\n";
        ofs << "      \"v_max\": " << dr.spec.v_max << ",\n";
        ofs << "      \"a_brake_actual\": " << dr.spec.a_brake_actual << ",\n";
        ofs << "      \"a_brake_assumed\": " << dr.spec.a_brake_assumed << ",\n";
        ofs << "      \"latency_ticks\": " << dr.spec.latency_ticks << ",\n";
        ofs << "      \"latency_compensated\": " << (dr.spec.latency_compensated ? "true" : "false") << ",\n";
        ofs << "      \"cnf_vars\": " << dr.smt.cnf_vars << ",\n";
        ofs << "      \"cnf_clauses\": " << dr.smt.cnf_clauses << ",\n";
        ofs << "      \"drat_steps\": " << dr.smt.drat_steps << ",\n";
        ofs << "      \"solve_ms\": " << dr.smt.solve_ms << ",\n";
        ofs << "      \"verify_ms\": " << dr.smt.verify_ms << ",\n";
        ofs << "      \"physics_verified\": " << (dr.physics_verified ? "true" : "false") << ",\n";
        ofs << "      \"certified\": " << (dr.certified ? "true" : "false");
        if (dr.has_counterexample) {
            ofs << ",\n      \"counterexample\": {\n";
            ofs << "        \"v0\": " << dr.ce_eval.v0 << ",\n";
            ofs << "        \"d_wall\": " << dr.ce_eval.d_wall << ",\n";
            ofs << "        \"d_safe\": " << dr.ce_eval.d_safe << ",\n";
            ofs << "        \"d_stop\": " << dr.ce_eval.d_stop << ",\n";
            ofs << "        \"ticks_to_stop\": " << dr.ce_eval.ticks_to_stop << ",\n";
            ofs << "        \"breached_wall\": " << (dr.ce_eval.breached_wall ? "true" : "false") << "\n";
            ofs << "      }\n";
        } else {
            ofs << "\n";
        }
        ofs << "    }" << (i + 1 < drone_results.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    // Parallel DRAT portfolio array
    ofs << "  \"parallel_drat_portfolio\": [\n";
    for (std::size_t i = 0; i < par_results.size(); ++i) {
        const auto& pr = par_results[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << pr.name << "\",\n";
        ofs << "      \"family\": \"" << pr.family << "\",\n";
        ofs << "      \"num_vars\": " << pr.num_vars << ",\n";
        ofs << "      \"num_clauses\": " << pr.num_clauses << ",\n";
        ofs << "      \"status\": \"" << status_str(pr.status) << "\",\n";
        ofs << "      \"single_ms\": " << pr.single_ms << ",\n";
        ofs << "      \"parallel_ms\": " << pr.parallel_ms << ",\n";
        ofs << "      \"speedup\": " << pr.speedup << ",\n";
        ofs << "      \"conflicts_1t\": " << pr.conflicts_1t << ",\n";
        ofs << "      \"conflicts_4t\": " << pr.conflicts_4t << ",\n";
        ofs << "      \"winning_worker\": " << pr.winning_worker << ",\n";
        ofs << "      \"winning_strategy\": \"" << pr.winning_strategy << "\",\n";
        ofs << "      \"drat_steps\": " << pr.drat_steps << ",\n";
        ofs << "      \"verify_ms\": " << pr.verify_ms << ",\n";
        ofs << "      \"certified_1t\": " << (pr.certified_1t ? "true" : "false") << ",\n";
        ofs << "      \"certified_4t\": " << (pr.certified_4t ? "true" : "false") << "\n";
        ofs << "    }" << (i + 1 < par_results.size() ? "," : "") << "\n";
    }
    ofs << "  ]\n";
    ofs << "}\n";
    ofs.close();

    std::cout << "\nSummary: " << passed_checks << "/" << total_checks
              << " checks passed, " << failed_checks << " failed"
              << " (4-core DRAT portfolio geomean speedup = " << std::fixed << std::setprecision(2)
              << geomean_speedup << "x).\n";
    std::cout << "Wrote results/verify_v4_results.json\n";
    return (failed_checks == 0) ? 0 : 1;
}

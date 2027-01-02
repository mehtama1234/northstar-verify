#include "../oracle/auflia_fp_oracle.hpp"
#include "../oracle/drat_checker.hpp"
#include "../oracle/euf_lia_oracle.hpp"
#include "../oracle/farkas_oracle.hpp"
#include "../oracle/maxsat_oracle.hpp"
#include "../oracle/nn_timed_oracle.hpp"
#include "../oracle/nra_kinduction_oracle.hpp"
#include "../oracle/sat_oracle.hpp"
#include "../solvers/v19_nn_crown_verify.hpp"
#include "../solvers/v20_timed_automata_dbm.hpp"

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
using namespace northstar::nn_verify;
using namespace northstar::timed_verify;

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
    std::cout << " NorthStar-Verify v8.0.0 — Certified NN CROWN+B&B & Timed-Automata DBM Suite\n";
    std::cout << "=============================================================================\n\n";

    int total_checks = 0;
    int passed_checks = 0;
    int failed_checks = 0;

    // ------------------------------------------------------------------
    // Section 1: Certified ReLU Neural-Network CROWN + B&B (7 controllers)
    // ------------------------------------------------------------------
    std::cout << "[1/2] Certified ReLU Neural-Network CROWN + 4T OpenMP B&B (7 controllers)...\n";
    auto nn_suite = build_nn_benchmark_suite();
    std::vector<NnVerifyResult> nn_results;
    int nn_passed = 0;
    double log_crown_tight = 0.0;
    double log_bnb_tight = 0.0;
    int safe_for_geomean = 0;

    for (const auto& bench : nn_suite) {
        NnVerifyResult r = verify_nn_robustness(bench.name, bench.domain, bench.net, bench.spec, 128, 4);
        bool ok = r.certified && (r.status == bench.expected_status);
        ++total_checks;
        if (ok) {
            ++passed_checks;
            ++nn_passed;
        } else {
            ++failed_checks;
        }
        if (r.status == NnStatus::SAFE) {
            log_crown_tight += std::log(std::max(1e-9, r.crown_tightening_ratio));
            log_bnb_tight += std::log(std::max(1e-9, r.bnb_tightening_ratio));
            ++safe_for_geomean;
        }

        std::cout << "  " << std::left << std::setw(34) << r.name
                  << " | " << std::setw(6) << nn_status_str(r.status)
                  << " | IBP_w=" << std::fixed << std::setprecision(3) << std::setw(7) << r.ibp_width
                  << " | CROWN_w=" << std::setw(6) << r.crown_width
                  << " | tight=" << std::setprecision(2) << std::setw(6) << r.crown_tightening_ratio << "x"
                  << " | leaves=" << std::setw(2) << r.bnb_leaves
                  << " | solve=" << std::setprecision(2) << r.solve_ms << " ms"
                  << " | cert=" << (ok ? "PASS" : "FAIL") << "\n";
        nn_results.push_back(std::move(r));
    }

    const double geomean_crown_tightening =
        (safe_for_geomean > 0) ? std::exp(log_crown_tight / static_cast<double>(safe_for_geomean)) : 1.0;
    const double geomean_bnb_tightening =
        (safe_for_geomean > 0) ? std::exp(log_bnb_tight / static_cast<double>(safe_for_geomean)) : 1.0;

    // ------------------------------------------------------------------
    // Section 2: Certified Timed-Automata DBM Safety & WCET (6 protocols)
    // ------------------------------------------------------------------
    std::cout << "\n[2/2] Certified Timed-Automata DBM Safety & WCET (6 real-time protocols)...\n";
    auto ta_suite = build_timed_benchmark_suite();
    std::vector<TimedVerifyResult> ta_results;
    int ta_passed = 0;

    for (const auto& bench : ta_suite) {
        TimedVerifyResult r = verify_timed_automaton(bench.name, bench.domain, bench.time_unit, bench.ta);
        bool ok = r.certified && (r.status == bench.expected_status);
        ++total_checks;
        if (ok) {
            ++passed_checks;
            ++ta_passed;
        } else {
            ++failed_checks;
        }

        std::cout << "  " << std::left << std::setw(40) << r.name
                  << " | " << std::setw(6) << timed_status_str(r.status)
                  << " | solve=" << std::fixed << std::setprecision(3) << r.solve_ms << " ms";
        if (r.status == TimedStatus::SAFE) {
            std::cout << " | inv_zones=" << std::setw(3) << r.invariant_zones
                      << " | trans=" << std::setw(3) << r.transitions_checked;
        } else {
            std::cout << " | ce_steps=" << std::setw(2) << r.trace_length
                      << " | t=" << std::setprecision(2) << r.counterexample_time << " " << r.time_unit;
        }
        std::cout << " | cert=" << (ok ? "PASS" : "FAIL") << "\n";
        ta_results.push_back(std::move(r));
    }

    std::string v1_sha = sha256_file("oracle/sat_oracle.hpp");
    std::string v2_sha = sha256_file("oracle/drat_checker.hpp");
    std::string v3_sha = sha256_file("oracle/maxsat_oracle.hpp");
    std::string v4_sha = sha256_file("oracle/farkas_oracle.hpp");
    std::string v5_sha = sha256_file("oracle/nra_kinduction_oracle.hpp");
    std::string v6_sha = sha256_file("oracle/euf_lia_oracle.hpp");
    std::string v7_sha = sha256_file("oracle/auflia_fp_oracle.hpp");
    std::string v8_sha = sha256_file("oracle/nn_timed_oracle.hpp");

    std::ofstream ofs("results/verify_v8_benchmarks.json");
    ofs << std::fixed << std::setprecision(6);
    ofs << "{\n";
    ofs << "  \"version\": \"8.0.0\",\n";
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
    ofs << "  \"summary\": {\n";
    ofs << "    \"total_checks\": " << total_checks << ",\n";
    ofs << "    \"passed_checks\": " << passed_checks << ",\n";
    ofs << "    \"failed_checks\": " << failed_checks << ",\n";
    ofs << "    \"nn_crown_passed\": " << nn_passed << ",\n";
    ofs << "    \"nn_crown_total\": " << nn_results.size() << ",\n";
    ofs << "    \"timed_dbm_passed\": " << ta_passed << ",\n";
    ofs << "    \"timed_dbm_total\": " << ta_results.size() << ",\n";
    ofs << "    \"geomean_crown_tightening\": " << geomean_crown_tightening << ",\n";
    ofs << "    \"geomean_bnb_tightening\": " << geomean_bnb_tightening << "\n";
    ofs << "  },\n";

    ofs << "  \"certified_nn_crown\": [\n";
    for (std::size_t i = 0; i < nn_results.size(); ++i) {
        const auto& r = nn_results[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << r.name << "\",\n";
        ofs << "      \"domain\": \"" << r.domain << "\",\n";
        ofs << "      \"status\": \"" << nn_status_str(r.status) << "\",\n";
        ofs << "      \"certified\": " << (r.certified ? "true" : "false") << ",\n";
        ofs << "      \"solve_ms\": " << r.solve_ms << ",\n";
        ofs << "      \"ibp_lo\": " << r.ibp_lo << ",\n";
        ofs << "      \"ibp_hi\": " << r.ibp_hi << ",\n";
        ofs << "      \"ibp_width\": " << r.ibp_width << ",\n";
        ofs << "      \"crown_lo\": " << r.crown_lo << ",\n";
        ofs << "      \"crown_hi\": " << r.crown_hi << ",\n";
        ofs << "      \"crown_width\": " << r.crown_width << ",\n";
        ofs << "      \"bnb_lo\": " << r.bnb_lo << ",\n";
        ofs << "      \"bnb_hi\": " << r.bnb_hi << ",\n";
        ofs << "      \"bnb_width\": " << r.bnb_width << ",\n";
        ofs << "      \"crown_tightening_ratio\": " << r.crown_tightening_ratio << ",\n";
        ofs << "      \"bnb_tightening_ratio\": " << r.bnb_tightening_ratio << ",\n";
        ofs << "      \"bnb_leaves\": " << r.bnb_leaves << ",\n";
        ofs << "      \"bnb_nodes\": " << r.bnb_nodes << ",\n";
        ofs << "      \"samples_checked\": " << r.samples_checked << ",\n";
        ofs << "      \"worst_sample_margin\": " << r.worst_sample_margin << "\n";
        ofs << "    }" << (i + 1 < nn_results.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    ofs << "  \"certified_timed_automata\": [\n";
    for (std::size_t i = 0; i < ta_results.size(); ++i) {
        const auto& r = ta_results[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << r.name << "\",\n";
        ofs << "      \"domain\": \"" << r.domain << "\",\n";
        ofs << "      \"time_unit\": \"" << r.time_unit << "\",\n";
        ofs << "      \"status\": \"" << timed_status_str(r.status) << "\",\n";
        ofs << "      \"certified\": " << (r.certified ? "true" : "false") << ",\n";
        ofs << "      \"solve_ms\": " << r.solve_ms << ",\n";
        ofs << "      \"num_locations\": " << r.num_locations << ",\n";
        ofs << "      \"num_clocks\": " << r.num_clocks << ",\n";
        ofs << "      \"zones_explored\": " << r.zones_explored << ",\n";
        ofs << "      \"invariant_zones\": " << r.invariant_zones << ",\n";
        ofs << "      \"transitions_checked\": " << r.transitions_checked << ",\n";
        ofs << "      \"trace_length\": " << r.trace_length << ",\n";
        ofs << "      \"counterexample_time\": " << r.counterexample_time << "\n";
        ofs << "    }" << (i + 1 < ta_results.size() ? "," : "") << "\n";
    }
    ofs << "  ]\n";
    ofs << "}\n";
    ofs.close();

    std::cout << "\nSummary: " << passed_checks << "/" << total_checks << " v8.0.0 checks passed "
              << "(geomean CROWN tightening=" << std::setprecision(2) << geomean_crown_tightening
              << "x, B&B tightening=" << geomean_bnb_tightening << "x).\n";
    std::cout << "Wrote results/verify_v8_benchmarks.json\n";
    return (failed_checks == 0) ? 0 : 1;
}

#include "../oracle/drat_checker.hpp"
#include "../oracle/farkas_oracle.hpp"
#include "../oracle/maxsat_oracle.hpp"
#include "../oracle/nra_kinduction_oracle.hpp"
#include "../oracle/sat_oracle.hpp"
#include "../solvers/v13_certified_nra_interval.hpp"
#include "../solvers/v14_kinduction_infinite.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace northstar::oracle;
using namespace northstar::nra;
using namespace northstar::kinduction;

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

    std::cout << "====================================================================\n";
    std::cout << " NorthStar-Verify v5.0.0 — Certified QF_NRA & k-Induction Infinite\n";
    std::cout << "====================================================================\n\n";

    int total_checks = 0;
    int passed_checks = 0;
    int failed_checks = 0;

    // ------------------------------------------------------------------
    // Section 1: Certified QF_NRA Outward-Rounded Interval Subpaving (6)
    // ------------------------------------------------------------------
    std::cout << "[1/2] Certified QF_NRA Outward-Rounded Interval Branch-and-Bound (6 obligations)...\n";
    auto nra_suite = build_nra_control_suite();
    std::vector<NraSolveResult> nra_results;
    int nra_passed = 0;
    for (const auto& bench : nra_suite) {
        NraSolveResult r = solve_and_certify_nra(bench.name, bench.domain, bench.poly, bench.box);
        bool ok = r.certified && (r.status == bench.expected_status);
        ++total_checks;
        if (ok) {
            ++passed_checks;
            ++nra_passed;
        } else {
            ++failed_checks;
        }

        std::cout << "  " << std::left << std::setw(38) << r.name
                  << " | " << std::setw(5) << nra_status_str(r.status)
                  << " | solve=" << std::fixed << std::setprecision(3) << r.solve_ms << " ms";
        if (r.status == NraStatus::UNSAT) {
            std::cout << " | leaves=" << std::setw(5) << r.leaf_count
                      << " | max_sup=" << std::setprecision(4) << r.max_leaf_sup;
        } else if (r.status == NraStatus::SAT) {
            std::cout << " | witness_inf=" << std::setprecision(4) << r.witness_inf;
        }
        std::cout << " | cert=" << (ok ? "PASS" : "FAIL") << "\n";
        nra_results.push_back(std::move(r));
    }

    // ------------------------------------------------------------------
    // Section 2: Certified k-Induction Infinite-Horizon Safety (3)
    // ------------------------------------------------------------------
    std::cout << "\n[2/2] Certified k-Induction Infinite-Horizon Safety (t = 0 .. infinity)...\n";
    std::vector<KInductionResult> kind_results;
    kind_results.push_back(prove_railway_kinduction_infinite(2));
    kind_results.push_back(prove_traffic_arbiter_kinduction_infinite(2));
    kind_results.push_back(prove_drone_geofence_kinduction_infinite());

    int kind_passed = 0;
    for (const auto& r : kind_results) {
        bool ok = r.certified && r.base_unsat && r.step_unsat;
        ++total_checks;
        if (ok) {
            ++passed_checks;
            ++kind_passed;
        } else {
            ++failed_checks;
        }

        std::cout << "  " << std::left << std::setw(38) << r.name
                  << " | k=" << r.k
                  << " | base_DRAT=" << std::setw(4) << r.base_drat_steps
                  << " | step_DRAT=" << std::setw(4) << r.step_drat_steps
                  << " | solve=" << std::fixed << std::setprecision(2) << r.solve_ms << " ms"
                  << " | cert=" << (ok ? "PASS" : "FAIL") << "\n";
    }

    std::string v1_sha = sha256_file("oracle/sat_oracle.hpp");
    std::string v2_sha = sha256_file("oracle/drat_checker.hpp");
    std::string v3_sha = sha256_file("oracle/maxsat_oracle.hpp");
    std::string v4_sha = sha256_file("oracle/farkas_oracle.hpp");
    std::string v5_sha = sha256_file("oracle/nra_kinduction_oracle.hpp");

    std::ofstream ofs("results/verify_v5_results.json");
    ofs << std::fixed << std::setprecision(6);
    ofs << "{\n";
    ofs << "  \"version\": \"5.0.0\",\n";
    ofs << "  \"measured_on_silicon\": true,\n";
    ofs << "  \"gpu_measured\": false,\n";
    ofs << "  \"oracle_v1_sha256\": \"" << v1_sha << "\",\n";
    ofs << "  \"oracle_v2_sha256\": \"" << v2_sha << "\",\n";
    ofs << "  \"oracle_v3_sha256\": \"" << v3_sha << "\",\n";
    ofs << "  \"oracle_v4_sha256\": \"" << v4_sha << "\",\n";
    ofs << "  \"oracle_v5_sha256\": \"" << v5_sha << "\",\n";
    ofs << "  \"summary\": {\n";
    ofs << "    \"total_checks\": " << total_checks << ",\n";
    ofs << "    \"passed_checks\": " << passed_checks << ",\n";
    ofs << "    \"failed_checks\": " << failed_checks << ",\n";
    ofs << "    \"nra_total\": " << nra_results.size() << ",\n";
    ofs << "    \"nra_passed\": " << nra_passed << ",\n";
    ofs << "    \"kinduction_total\": " << kind_results.size() << ",\n";
    ofs << "    \"kinduction_passed\": " << kind_passed << "\n";
    ofs << "  },\n";

    ofs << "  \"certified_nra\": [\n";
    for (std::size_t i = 0; i < nra_results.size(); ++i) {
        const auto& r = nra_results[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << r.name << "\",\n";
        ofs << "      \"domain\": \"" << r.domain << "\",\n";
        ofs << "      \"status\": \"" << nra_status_str(r.status) << "\",\n";
        ofs << "      \"certified\": " << (r.certified ? "true" : "false") << ",\n";
        ofs << "      \"leaf_count\": " << r.leaf_count << ",\n";
        ofs << "      \"tree_nodes\": " << r.tree_nodes << ",\n";
        ofs << "      \"max_leaf_sup\": " << r.max_leaf_sup << ",\n";
        ofs << "      \"witness\": [";
        for (std::size_t j = 0; j < r.witness.size(); ++j) {
            ofs << r.witness[j] << (j + 1 < r.witness.size() ? ", " : "");
        }
        ofs << "],\n";
        ofs << "      \"witness_inf\": " << r.witness_inf << ",\n";
        ofs << "      \"witness_sup\": " << r.witness_sup << ",\n";
        ofs << "      \"solve_ms\": " << r.solve_ms << ",\n";
        ofs << "      \"verify_ms\": " << r.verify_ms << "\n";
        ofs << "    }" << (i + 1 < nra_results.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    ofs << "  \"certified_kinduction\": [\n";
    for (std::size_t i = 0; i < kind_results.size(); ++i) {
        const auto& r = kind_results[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << r.name << "\",\n";
        ofs << "      \"system_domain\": \"" << r.system_domain << "\",\n";
        ofs << "      \"k\": " << r.k << ",\n";
        ofs << "      \"base_unsat\": " << (r.base_unsat ? "true" : "false") << ",\n";
        ofs << "      \"step_unsat\": " << (r.step_unsat ? "true" : "false") << ",\n";
        ofs << "      \"certified\": " << (r.certified ? "true" : "false") << ",\n";
        ofs << "      \"base_vars\": " << r.base_vars << ",\n";
        ofs << "      \"base_clauses\": " << r.base_clauses << ",\n";
        ofs << "      \"base_drat_steps\": " << r.base_drat_steps << ",\n";
        ofs << "      \"step_vars\": " << r.step_vars << ",\n";
        ofs << "      \"step_clauses\": " << r.step_clauses << ",\n";
        ofs << "      \"step_drat_steps\": " << r.step_drat_steps << ",\n";
        ofs << "      \"solve_ms\": " << r.solve_ms << ",\n";
        ofs << "      \"verify_ms\": " << r.verify_ms << "\n";
        ofs << "    }" << (i + 1 < kind_results.size() ? "," : "") << "\n";
    }
    ofs << "  ]\n";
    ofs << "}\n";
    ofs.close();

    std::cout << "\n====================================================================\n";
    std::cout << " v5.0.0 Summary: " << passed_checks << "/" << total_checks
              << " checks passed, " << failed_checks << " failed.\n";
    std::cout << " Wrote results/verify_v5_results.json\n";
    std::cout << "====================================================================\n";

    return (failed_checks == 0) ? 0 : 1;
}

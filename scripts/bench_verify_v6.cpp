#include "../oracle/drat_checker.hpp"
#include "../oracle/euf_lia_oracle.hpp"
#include "../oracle/farkas_oracle.hpp"
#include "../oracle/maxsat_oracle.hpp"
#include "../oracle/nra_kinduction_oracle.hpp"
#include "../oracle/sat_oracle.hpp"
#include "../solvers/v15_certified_euf.hpp"
#include "../solvers/v16_certified_lia_bnb.hpp"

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
using namespace northstar::euf;
using namespace northstar::lia;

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
    std::cout << " NorthStar-Verify v6.0.0 — Certified QF_EUF & QF_LIA Branch-and-Bound\n";
    std::cout << "====================================================================\n\n";

    int total_checks = 0;
    int passed_checks = 0;
    int failed_checks = 0;

    // ------------------------------------------------------------------
    // Section 1: Certified QF_EUF Congruence Closure (6 benchmarks)
    // ------------------------------------------------------------------
    std::cout << "[1/2] Certified QF_EUF Congruence Closure + Proof-Forest Extraction (6 benchmarks)...\n";
    auto euf_suite = build_euf_benchmark_suite();
    std::vector<EufSolveResult> euf_results;
    int euf_passed = 0;
    for (const auto& bench : euf_suite) {
        EufSolveResult r = solve_and_certify_euf(bench.name, bench.domain, bench.inst);
        bool ok = r.certified && (r.status == bench.expected_status);
        ++total_checks;
        if (ok) {
            ++passed_checks;
            ++euf_passed;
        } else {
            ++failed_checks;
        }

        std::cout << "  " << std::left << std::setw(38) << r.name
                  << " | " << std::setw(5) << euf_status_str(r.status)
                  << " | solve=" << std::fixed << std::setprecision(4) << r.solve_ms << " ms";
        if (r.status == EufStatus::UNSAT) {
            std::cout << " | proof_steps=" << std::setw(3) << r.proof_steps;
        } else if (r.status == EufStatus::SAT) {
            std::cout << " | classes=" << std::setw(3) << r.num_classes;
        }
        std::cout << " | cert=" << (ok ? "PASS" : "FAIL") << "\n";
        euf_results.push_back(std::move(r));
    }

    // ------------------------------------------------------------------
    // Section 2: Certified QF_LIA Integer Branch-and-Bound (6 benchmarks)
    // ------------------------------------------------------------------
    std::cout << "\n[2/2] Certified QF_LIA Integer Branch-and-Bound + Farkas Leaves (6 benchmarks)...\n";
    auto lia_suite = build_lia_benchmark_suite();
    std::vector<LiaSolveResult> lia_results;
    int lia_passed = 0;
    for (const auto& bench : lia_suite) {
        LiaSolveResult r = solve_and_certify_lia(bench.name, bench.domain, bench.inst);
        bool ok = r.certified && (r.status == bench.expected_status) &&
                  (r.root_lp_feasible == bench.expect_root_lp_feasible);
        if (r.status == LiaStatus::UNSAT) {
            ok = ok && (r.leaf_count >= 2) && (r.internal_count >= 1);
        }
        ++total_checks;
        if (ok) {
            ++passed_checks;
            ++lia_passed;
        } else {
            ++failed_checks;
        }

        std::cout << "  " << std::left << std::setw(38) << r.name
                  << " | " << std::setw(5) << lia_status_str(r.status)
                  << " | solve=" << std::fixed << std::setprecision(3) << r.solve_ms << " ms";
        if (r.status == LiaStatus::UNSAT) {
            std::cout << " | leaves=" << std::setw(3) << r.leaf_count
                      << " | depth=" << std::setw(2) << r.max_depth
                      << " | max_yTb=" << std::setprecision(4) << r.max_yTb;
        } else if (r.status == LiaStatus::SAT) {
            std::cout << " | x=[";
            for (std::size_t j = 0; j < r.integer_x.size(); ++j) {
                std::cout << r.integer_x[j] << (j + 1 < r.integer_x.size() ? "," : "");
            }
            std::cout << "]";
        }
        std::cout << " | cert=" << (ok ? "PASS" : "FAIL") << "\n";
        lia_results.push_back(std::move(r));
    }

    std::string v1_sha = sha256_file("oracle/sat_oracle.hpp");
    std::string v2_sha = sha256_file("oracle/drat_checker.hpp");
    std::string v3_sha = sha256_file("oracle/maxsat_oracle.hpp");
    std::string v4_sha = sha256_file("oracle/farkas_oracle.hpp");
    std::string v5_sha = sha256_file("oracle/nra_kinduction_oracle.hpp");
    std::string v6_sha = sha256_file("oracle/euf_lia_oracle.hpp");

    std::ofstream ofs("results/verify_v6_results.json");
    ofs << std::fixed << std::setprecision(6);
    ofs << "{\n";
    ofs << "  \"version\": \"6.0.0\",\n";
    ofs << "  \"measured_on_silicon\": true,\n";
    ofs << "  \"gpu_measured\": false,\n";
    ofs << "  \"oracle_v1_sha256\": \"" << v1_sha << "\",\n";
    ofs << "  \"oracle_v2_sha256\": \"" << v2_sha << "\",\n";
    ofs << "  \"oracle_v3_sha256\": \"" << v3_sha << "\",\n";
    ofs << "  \"oracle_v4_sha256\": \"" << v4_sha << "\",\n";
    ofs << "  \"oracle_v5_sha256\": \"" << v5_sha << "\",\n";
    ofs << "  \"oracle_v6_sha256\": \"" << v6_sha << "\",\n";
    ofs << "  \"summary\": {\n";
    ofs << "    \"total_checks\": " << total_checks << ",\n";
    ofs << "    \"passed_checks\": " << passed_checks << ",\n";
    ofs << "    \"failed_checks\": " << failed_checks << ",\n";
    ofs << "    \"euf_total\": " << euf_results.size() << ",\n";
    ofs << "    \"euf_passed\": " << euf_passed << ",\n";
    ofs << "    \"lia_total\": " << lia_results.size() << ",\n";
    ofs << "    \"lia_passed\": " << lia_passed << "\n";
    ofs << "  },\n";

    ofs << "  \"certified_euf\": [\n";
    for (std::size_t i = 0; i < euf_results.size(); ++i) {
        const auto& r = euf_results[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << r.name << "\",\n";
        ofs << "      \"domain\": \"" << r.domain << "\",\n";
        ofs << "      \"status\": \"" << euf_status_str(r.status) << "\",\n";
        ofs << "      \"certified\": " << (r.certified ? "true" : "false") << ",\n";
        ofs << "      \"num_terms\": " << r.num_terms << ",\n";
        ofs << "      \"num_equalities\": " << r.num_equalities << ",\n";
        ofs << "      \"num_disequalities\": " << r.num_disequalities << ",\n";
        ofs << "      \"proof_steps\": " << r.proof_steps << ",\n";
        ofs << "      \"num_classes\": " << r.num_classes << ",\n";
        ofs << "      \"solve_ms\": " << r.solve_ms << ",\n";
        ofs << "      \"verify_ms\": " << r.verify_ms << "\n";
        ofs << "    }" << (i + 1 < euf_results.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    ofs << "  \"certified_lia\": [\n";
    for (std::size_t i = 0; i < lia_results.size(); ++i) {
        const auto& r = lia_results[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << r.name << "\",\n";
        ofs << "      \"domain\": \"" << r.domain << "\",\n";
        ofs << "      \"status\": \"" << lia_status_str(r.status) << "\",\n";
        ofs << "      \"certified\": " << (r.certified ? "true" : "false") << ",\n";
        ofs << "      \"root_lp_feasible\": " << (r.root_lp_feasible ? "true" : "false") << ",\n";
        ofs << "      \"num_vars\": " << r.num_vars << ",\n";
        ofs << "      \"num_constraints\": " << r.num_constraints << ",\n";
        ofs << "      \"lp_nodes_solved\": " << r.lp_nodes_solved << ",\n";
        ofs << "      \"leaf_count\": " << r.leaf_count << ",\n";
        ofs << "      \"internal_count\": " << r.internal_count << ",\n";
        ofs << "      \"max_depth\": " << r.max_depth << ",\n";
        ofs << "      \"integer_x\": [";
        for (std::size_t j = 0; j < r.integer_x.size(); ++j) {
            ofs << r.integer_x[j] << (j + 1 < r.integer_x.size() ? ", " : "");
        }
        ofs << "],\n";
        ofs << "      \"max_integrality_err\": " << r.max_integrality_err << ",\n";
        ofs << "      \"max_primal_violation\": " << r.max_primal_violation << ",\n";
        ofs << "      \"worst_yTA_inf\": " << r.worst_yTA_inf << ",\n";
        ofs << "      \"max_yTb\": " << r.max_yTb << ",\n";
        ofs << "      \"solve_ms\": " << r.solve_ms << ",\n";
        ofs << "      \"verify_ms\": " << r.verify_ms << "\n";
        ofs << "    }" << (i + 1 < lia_results.size() ? "," : "") << "\n";
    }
    ofs << "  ]\n";
    ofs << "}\n";
    ofs.close();

    std::cout << "\n====================================================================\n";
    std::cout << " v6.0.0 Summary: " << passed_checks << "/" << total_checks
              << " checks passed, " << failed_checks << " failed.\n";
    std::cout << " Wrote results/verify_v6_results.json\n";
    std::cout << "====================================================================\n";

    return (failed_checks == 0) ? 0 : 1;
}

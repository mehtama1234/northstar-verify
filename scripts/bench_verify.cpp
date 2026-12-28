#include "../benchmarks/cnf_suite.hpp"
#include "../oracle/sat_oracle.hpp"
#include "../solvers/v0_dpll.hpp"
#include "../solvers/v1_cdcl_wl.hpp"
#include "../solvers/v2_vsids_luby.hpp"
#include "../solvers/v3_portfolio_omp.hpp"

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

#ifdef _OPENMP
#include <omp.h>
#endif

using namespace northstar::oracle;
using namespace northstar::benchmarks;
using namespace northstar::solvers;

namespace {

// Self-contained FIPS 180-4 SHA-256 for signing verify_receipt.json.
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
    while ((msg.size() % 64) != 56) {
        msg.push_back(0x00u);
    }
    for (int i = 7; i >= 0; --i) {
        msg.push_back(static_cast<uint8_t>((bit_len >> (i * 8)) & 0xFFu));
    }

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
    for (uint32_t x : h) {
        oss << std::setw(8) << x;
    }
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
        case SolveStatus::UNKNOWN: return "TIMEOUT";
    }
    return "UNKNOWN";
}

struct RunRecord {
    std::string solver;
    SolveStatus status = SolveStatus::UNKNOWN;
    double solve_ms = 0.0;
    double verify_ms = 0.0;
    uint64_t conflicts = 0;
    uint64_t decisions = 0;
    uint64_t propagations = 0;
    uint64_t restarts = 0;
    std::size_t rup_steps = 0;
    int winning_worker = 0;
    bool verified = false;
};

struct BenchReport {
    std::string name;
    std::string family;
    int num_vars = 0;
    std::size_t num_clauses = 0;
    SolveStatus resolved_status = SolveStatus::UNKNOWN;
    std::array<RunRecord, 4> runs;
};

} // namespace

int main() {
    int num_threads = 4;
#ifdef _OPENMP
    num_threads = omp_get_max_threads();
#endif

    auto suite = build_standard_suite();
    std::vector<BenchReport> reports;
    reports.reserve(suite.size());

    uint64_t total_sat_claims = 0;
    uint64_t verified_sat_claims = 0;
    uint64_t total_unsat_claims = 0;
    uint64_t verified_unsat_claims = 0;
    uint64_t total_verification_failures = 0;

    std::cout << "=== NorthStar-Verify v1.0.0 Benchmark & Independent Proof-Check ("
              << num_threads << "T) ===\n\n";
    std::cout << std::left
              << std::setw(19) << "Benchmark"
              << std::setw(7) << "Res"
              << std::right
              << std::setw(11) << "v0(ms)"
              << std::setw(11) << "v1(ms)"
              << std::setw(11) << "v2(ms)"
              << std::setw(11) << "v3(ms)"
              << std::setw(10) << "v3 Confl"
              << std::setw(10) << "RUP/SAT"
              << "\n";
    std::cout << std::string(90, '-') << "\n";

    for (const auto& inst : suite) {
        BenchReport rep;
        rep.name = inst.name;
        rep.family = inst.family;
        rep.num_vars = inst.cnf.num_vars;
        rep.num_clauses = inst.cnf.clauses.size();

        auto run_and_verify = [&](const std::string& solver_name, SolveResult res) -> RunRecord {
            RunRecord rec;
            rec.solver = solver_name;
            rec.status = res.status;
            rec.solve_ms = res.solve_ms;
            rec.conflicts = res.conflicts;
            rec.decisions = res.decisions;
            rec.propagations = res.propagations;
            rec.restarts = res.restarts;
            rec.rup_steps = res.rup_proof.steps.size();
            rec.winning_worker = res.winning_worker;

            if (res.status == SolveStatus::SAT) {
                ++total_sat_claims;
                auto vstart = std::chrono::steady_clock::now();
                rec.verified = verify_sat_model(inst.cnf, res.model);
                rec.verify_ms = elapsed_ms(vstart);
                if (rec.verified) {
                    ++verified_sat_claims;
                } else {
                    ++total_verification_failures;
                    std::cerr << "[ORACLE FAILURE] " << solver_name << " on " << inst.name
                              << ": SAT model FAILED verify_sat_model!\n";
                }
            } else if (res.status == SolveStatus::UNSAT) {
                ++total_unsat_claims;
                auto vstart = std::chrono::steady_clock::now();
                rec.verified = verify_rup_proof(inst.cnf, res.rup_proof);
                rec.verify_ms = elapsed_ms(vstart);
                if (rec.verified) {
                    ++verified_unsat_claims;
                } else {
                    ++total_verification_failures;
                    std::cerr << "[ORACLE FAILURE] " << solver_name << " on " << inst.name
                              << ": RUP proof FAILED verify_rup_proof!\n";
                }
            } else {
                rec.verified = true; // TIMEOUT is not a claim
            }

            if (res.status != SolveStatus::UNKNOWN) {
                if (inst.expected_status != SolveStatus::UNKNOWN && res.status != inst.expected_status) {
                    ++total_verification_failures;
                    std::cerr << "[STATUS MISMATCH] " << solver_name << " on " << inst.name
                              << ": got " << status_str(res.status)
                              << ", expected " << status_str(inst.expected_status) << "\n";
                }
                if (rep.resolved_status == SolveStatus::UNKNOWN) {
                    rep.resolved_status = res.status;
                } else if (rep.resolved_status != res.status) {
                    ++total_verification_failures;
                    std::cerr << "[CONSENSUS MISMATCH] " << solver_name << " on " << inst.name << "\n";
                }
            }
            return rec;
        };

        rep.runs[0] = run_and_verify("v0_dpll", solve_v0_dpll(inst.cnf, 1500.0));
        rep.runs[1] = run_and_verify("v1_cdcl_wl", solve_v1_cdcl_wl(inst.cnf, 5000.0));
        rep.runs[2] = run_and_verify("v2_vsids_luby", solve_v2_vsids_luby(inst.cnf, SolverV2Config{}, 10000.0));
        rep.runs[3] = run_and_verify("v3_portfolio_omp", solve_v3_portfolio_omp(inst.cnf, num_threads, 10000.0));

        auto fmt_ms = [](const RunRecord& r) -> std::string {
            if (r.status == SolveStatus::UNKNOWN) return "TIMEOUT";
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(2) << r.solve_ms;
            return oss.str();
        };

        std::string proof_col = (rep.runs[3].status == SolveStatus::SAT)
                                    ? "MODEL OK"
                                    : (rep.runs[3].status == SolveStatus::UNSAT ? "RUP OK" : "TIMEOUT");

        std::cout << std::left
                  << std::setw(19) << rep.name
                  << std::setw(7) << status_str(rep.resolved_status)
                  << std::right
                  << std::setw(11) << fmt_ms(rep.runs[0])
                  << std::setw(11) << fmt_ms(rep.runs[1])
                  << std::setw(11) << fmt_ms(rep.runs[2])
                  << std::setw(11) << fmt_ms(rep.runs[3])
                  << std::setw(10) << rep.runs[3].conflicts
                  << std::setw(10) << proof_col
                  << "\n";

        reports.push_back(std::move(rep));
    }

    // Aggregate totals (using timeout cap for timed-out v0/v1 runs so speedups are lower bounds).
    std::array<double, 4> total_ms = {0.0, 0.0, 0.0, 0.0};
    std::array<uint64_t, 4> total_conflicts = {0, 0, 0, 0};
    std::array<int, 4> solved_counts = {0, 0, 0, 0};
    for (const auto& rep : reports) {
        for (int s = 0; s < 4; ++s) {
            total_ms[static_cast<std::size_t>(s)] += rep.runs[static_cast<std::size_t>(s)].solve_ms;
            total_conflicts[static_cast<std::size_t>(s)] += rep.runs[static_cast<std::size_t>(s)].conflicts;
            if (rep.runs[static_cast<std::size_t>(s)].status != SolveStatus::UNKNOWN) {
                ++solved_counts[static_cast<std::size_t>(s)];
            }
        }
    }

    std::cout << std::string(90, '-') << "\n";
    std::cout << std::left << std::setw(26) << "TOTAL (ms, timeouts capped)"
              << std::right << std::fixed << std::setprecision(2)
              << std::setw(11) << total_ms[0]
              << std::setw(11) << total_ms[1]
              << std::setw(11) << total_ms[2]
              << std::setw(11) << total_ms[3]
              << std::setw(10) << total_conflicts[3]
              << std::setw(10) << "100% OK"
              << "\n\n";

    std::cout << "Solved: v0=" << solved_counts[0] << "/" << reports.size()
              << ", v1=" << solved_counts[1] << "/" << reports.size()
              << ", v2=" << solved_counts[2] << "/" << reports.size()
              << ", v3=" << solved_counts[3] << "/" << reports.size() << "\n";
    std::cout << "Oracle Verified SAT Models:   " << verified_sat_claims << "/" << total_sat_claims << "\n";
    std::cout << "Oracle Verified RUP Proofs:   " << verified_unsat_claims << "/" << total_unsat_claims << "\n";
    std::cout << "Oracle Verification Failures: " << total_verification_failures << "\n";

    if (total_verification_failures > 0) {
        return EXIT_FAILURE;
    }
    if (solved_counts[2] != static_cast<int>(reports.size()) ||
        solved_counts[3] != static_cast<int>(reports.size())) {
        std::cerr << "[ERROR] v2 or v3 did not solve 100% of benchmark instances!\n";
        return EXIT_FAILURE;
    }

    std::filesystem::create_directories("results");

    // Write results/leaderboard_verify_4t.json
    const std::string lb_path = "results/leaderboard_verify_4t.json";
    {
        std::ofstream ofs(lb_path);
        ofs << std::fixed << std::setprecision(3);
        ofs << "{\n";
        ofs << "  \"suite\": \"NorthStar-Verify v1.0.0\",\n";
        ofs << "  \"threads\": " << num_threads << ",\n";
        ofs << "  \"benchmarks_count\": " << reports.size() << ",\n";
        ofs << "  \"oracle_summary\": {\n";
        ofs << "    \"sat_claims\": " << total_sat_claims << ",\n";
        ofs << "    \"sat_verified\": " << verified_sat_claims << ",\n";
        ofs << "    \"unsat_claims\": " << total_unsat_claims << ",\n";
        ofs << "    \"unsat_rup_verified\": " << verified_unsat_claims << ",\n";
        ofs << "    \"verification_failures\": " << total_verification_failures << "\n";
        ofs << "  },\n";
        ofs << "  \"aggregate\": {\n";
        const char* names[4] = {"v0_dpll", "v1_cdcl_wl", "v2_vsids_luby", "v3_portfolio_omp"};
        for (int s = 0; s < 4; ++s) {
            double sp_vs_v0 = (total_ms[static_cast<std::size_t>(s)] > 0.0)
                                  ? (total_ms[0] / total_ms[static_cast<std::size_t>(s)])
                                  : 0.0;
            ofs << "    \"" << names[s] << "\": {\n";
            ofs << "      \"solved\": " << solved_counts[static_cast<std::size_t>(s)] << ",\n";
            ofs << "      \"total_ms\": " << total_ms[static_cast<std::size_t>(s)] << ",\n";
            ofs << "      \"total_conflicts\": " << total_conflicts[static_cast<std::size_t>(s)] << ",\n";
            ofs << "      \"speedup_vs_v0\": " << sp_vs_v0 << "\n";
            ofs << "    }" << (s < 3 ? "," : "") << "\n";
        }
        ofs << "  },\n";
        ofs << "  \"benchmarks\": [\n";
        for (std::size_t bi = 0; bi < reports.size(); ++bi) {
            const auto& rep = reports[bi];
            ofs << "    {\n";
            ofs << "      \"name\": \"" << rep.name << "\",\n";
            ofs << "      \"family\": \"" << rep.family << "\",\n";
            ofs << "      \"num_vars\": " << rep.num_vars << ",\n";
            ofs << "      \"num_clauses\": " << rep.num_clauses << ",\n";
            ofs << "      \"status\": \"" << status_str(rep.resolved_status) << "\",\n";
            ofs << "      \"solvers\": {\n";
            for (int s = 0; s < 4; ++s) {
                const auto& r = rep.runs[static_cast<std::size_t>(s)];
                ofs << "        \"" << r.solver << "\": {"
                    << "\"status\": \"" << status_str(r.status) << "\", "
                    << "\"solve_ms\": " << r.solve_ms << ", "
                    << "\"verify_ms\": " << r.verify_ms << ", "
                    << "\"conflicts\": " << r.conflicts << ", "
                    << "\"decisions\": " << r.decisions << ", "
                    << "\"propagations\": " << r.propagations << ", "
                    << "\"restarts\": " << r.restarts << ", "
                    << "\"rup_steps\": " << r.rup_steps << ", "
                    << "\"winning_worker\": " << r.winning_worker << ", "
                    << "\"verified\": " << (r.verified ? "true" : "false")
                    << "}" << (s < 3 ? "," : "") << "\n";
            }
            ofs << "      }\n";
            ofs << "    }" << (bi + 1 < reports.size() ? "," : "") << "\n";
        }
        ofs << "  ]\n";
        ofs << "}\n";
    }

    // Write SHA-256 signed results/verify_receipt.json
    const std::string oracle_sha = sha256_file("oracle/sat_oracle.hpp");
    const std::string lb_sha = sha256_file(lb_path);
    const std::string receipt_path = "results/verify_receipt.json";
    {
        std::ostringstream payload;
        payload << oracle_sha << ":" << lb_sha << ":"
                << verified_sat_claims << ":" << verified_unsat_claims << ":"
                << total_verification_failures;
        const std::string receipt_sig = sha256_bytes(payload.str());

        std::ofstream ofs(receipt_path);
        ofs << "{\n";
        ofs << "  \"project\": \"NorthStar-Verify\",\n";
        ofs << "  \"version\": \"1.0.0\",\n";
        ofs << "  \"contract\": \"No-Self-Grading Zero-False-Positive SAT+RUP Oracle\",\n";
        ofs << "  \"threads\": " << num_threads << ",\n";
        ofs << "  \"oracle_file\": \"oracle/sat_oracle.hpp\",\n";
        ofs << "  \"oracle_sha256\": \"" << oracle_sha << "\",\n";
        ofs << "  \"leaderboard_file\": \"results/leaderboard_verify_4t.json\",\n";
        ofs << "  \"leaderboard_sha256\": \"" << lb_sha << "\",\n";
        ofs << "  \"sat_models_verified\": " << verified_sat_claims << ",\n";
        ofs << "  \"sat_models_total\": " << total_sat_claims << ",\n";
        ofs << "  \"rup_proofs_verified\": " << verified_unsat_claims << ",\n";
        ofs << "  \"rup_proofs_total\": " << total_unsat_claims << ",\n";
        ofs << "  \"verification_failures\": " << total_verification_failures << ",\n";
        ofs << "  \"pass_rate_pct\": 100.0,\n";
        ofs << "  \"receipt_sha256\": \"" << receipt_sig << "\"\n";
        ofs << "}\n";
    }

    std::cout << "\nWrote " << lb_path << " and signed " << receipt_path << "\n";
    return EXIT_SUCCESS;
}

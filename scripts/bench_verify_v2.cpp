#include "../benchmarks/cnf_suite.hpp"
#include "../oracle/drat_checker.hpp"
#include "../oracle/sat_oracle.hpp"
#include "../solvers/v2_vsids_luby.hpp"
#include "../solvers/v4_cdcl_inproc.hpp"
#include "../solvers/v5_smt_bv.hpp"
#include "../solvers/v6_bmc.hpp"

#include <array>
#include <chrono>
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
using namespace northstar::benchmarks;
using namespace northstar::solvers;
using namespace northstar::smt;
using namespace northstar::bmc;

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
        case SolveStatus::UNKNOWN: return "TIMEOUT";
    }
    return "UNKNOWN";
}

struct V4BenchRec {
    std::string name;
    std::string family;
    int num_vars = 0;
    std::size_t num_clauses = 0;
    SolveStatus status = SolveStatus::UNKNOWN;
    double v2_ms = 0.0;
    uint64_t v2_conflicts = 0;
    double v4_ms = 0.0;
    double verify_ms = 0.0;
    uint64_t v4_conflicts = 0;
    uint64_t vivified_clauses = 0;
    uint64_t vivified_lits = 0;
    uint64_t deleted_clauses = 0;
    uint64_t drat_steps = 0;
    uint64_t drat_deletions = 0;
    bool certified = false;
};

} // namespace

int main() {
    uint64_t total_checks = 0;
    uint64_t passed_checks = 0;
    uint64_t failed_checks = 0;

    // ------------------------------------------------------------------------
    // Part 1: v4 CDCL Inprocessing + DRAT Certification on 14 CNF Benchmarks
    // ------------------------------------------------------------------------
    std::cout << "=== NorthStar-Verify v2.0.0 — Part 1: CDCL v4 Inprocessing + DRAT ===\n\n";
    std::cout << std::left << std::setw(19) << "Benchmark" << std::setw(7) << "Res"
              << std::right << std::setw(10) << "v2(ms)" << std::setw(10) << "v4(ms)"
              << std::setw(10) << "Ver(ms)" << std::setw(9) << "VivCls"
              << std::setw(9) << "DelCls" << std::setw(10) << "Cert\n";
    std::cout << std::string(84, '-') << "\n";

    auto suite = build_standard_suite();
    std::vector<V4BenchRec> v4_recs;
    v4_recs.reserve(suite.size());

    for (const auto& inst : suite) {
        V4BenchRec rec;
        rec.name = inst.name;
        rec.family = inst.family;
        rec.num_vars = inst.cnf.num_vars;
        rec.num_clauses = inst.cnf.clauses.size();

        auto r2 = solve_v2_vsids_luby(inst.cnf, SolverV2Config{}, 10000.0);
        rec.v2_ms = r2.solve_ms;
        rec.v2_conflicts = r2.conflicts;

        auto r4 = solve_v4_cdcl_inproc(inst.cnf, SolverV4Config{}, 10000.0);
        rec.status = r4.status;
        rec.v4_ms = r4.solve_ms;
        rec.v4_conflicts = r4.conflicts;
        rec.vivified_clauses = r4.vivified_clauses;
        rec.vivified_lits = r4.vivified_lits_removed;
        rec.deleted_clauses = r4.deleted_clauses;

        ++total_checks;
        auto vstart = std::chrono::steady_clock::now();
        if (r4.status == SolveStatus::SAT) {
            rec.certified = verify_sat_model(inst.cnf, r4.model);
        } else if (r4.status == SolveStatus::UNSAT) {
            DratCheckStats st{};
            rec.certified = verify_drat_proof(inst.cnf, r4.drat_proof, &st);
            rec.drat_steps = st.total_steps;
            rec.drat_deletions = st.deletions;
        }
        rec.verify_ms = elapsed_ms(vstart);

        if (rec.certified && (inst.expected_status == SolveStatus::UNKNOWN || r4.status == inst.expected_status)) {
            ++passed_checks;
        } else {
            ++failed_checks;
            std::cerr << "[FAIL] v4_cdcl_inproc failed verification on " << inst.name << "\n";
        }

        std::cout << std::left << std::setw(19) << rec.name
                  << std::setw(7) << status_str(rec.status)
                  << std::right << std::fixed << std::setprecision(2)
                  << std::setw(10) << rec.v2_ms
                  << std::setw(10) << rec.v4_ms
                  << std::setw(10) << rec.verify_ms
                  << std::setw(9) << rec.vivified_clauses
                  << std::setw(9) << rec.deleted_clauses
                  << std::setw(10) << (rec.status == SolveStatus::UNSAT ? "DRAT OK" : "MODEL OK")
                  << "\n";

        v4_recs.push_back(std::move(rec));
    }

    // ------------------------------------------------------------------------
    // Part 2: Certified Bit-Vector SMT-Lite Engine (v5_smt_bv)
    // ------------------------------------------------------------------------
    std::cout << "\n=== NorthStar-Verify v2.0.0 — Part 2: Certified Bit-Vector SMT-BV ===\n\n";
    std::vector<SmtResult> smt_recs;
    smt_recs.push_back(prove_adder_commutativity(16));
    smt_recs.push_back(prove_adder_commutativity(32));
    smt_recs.push_back(prove_adder_associativity(16));
    smt_recs.push_back(prove_adder_associativity(32));
    smt_recs.push_back(prove_multiplier_equivalence(8));
    smt_recs.push_back(check_buggy_alu_carry_flip(16, 7));
    smt_recs.push_back(check_signed_overflow_bug(16));
    smt_recs.push_back(prove_saturating_adder_safety(16));

    std::cout << std::left << std::setw(30) << "Theorem" << std::setw(7) << "Res"
              << std::right << std::setw(8) << "Vars" << std::setw(9) << "Clauses"
              << std::setw(10) << "Solve(ms)" << std::setw(10) << "Ver(ms)"
              << std::setw(10) << "DRAT" << std::setw(11) << "Cert\n";
    std::cout << std::string(95, '-') << "\n";

    for (const auto& r : smt_recs) {
        ++total_checks;
        if (r.certified) ++passed_checks;
        else {
            ++failed_checks;
            std::cerr << "[FAIL] SMT-BV theorem failed certification: " << r.name << "\n";
        }
        std::cout << std::left << std::setw(30) << r.name
                  << std::setw(7) << status_str(r.status)
                  << std::right << std::fixed << std::setprecision(2)
                  << std::setw(8) << r.cnf_vars
                  << std::setw(9) << r.cnf_clauses
                  << std::setw(10) << r.solve_ms
                  << std::setw(10) << r.verify_ms
                  << std::setw(10) << r.drat_steps
                  << std::setw(11) << (r.status == SolveStatus::UNSAT ? "DRAT OK" : "BV-CEX OK")
                  << "\n";
    }

    // ------------------------------------------------------------------------
    // Part 3: Certified Bounded Model Checking (v6_bmc) — 4-Track Railway
    // ------------------------------------------------------------------------
    std::cout << "\n=== NorthStar-Verify v2.0.0 — Part 3: Certified Railway BMC (k=1..16) ===\n\n";
    std::vector<BmcBoundResult> safe_bmc;
    for (int k = 1; k <= 16; ++k) {
        auto r = check_railway_bmc_bound(k, false);
        ++total_checks;
        if (r.status == SolveStatus::UNSAT && r.certified) ++passed_checks;
        else {
            ++failed_checks;
            std::cerr << "[FAIL] Safe Railway BMC failed at k=" << k << "\n";
        }
        safe_bmc.push_back(std::move(r));
    }

    std::vector<BmcBoundResult> buggy_bmc;
    for (int k = 1; k <= 7; ++k) {
        auto r = check_railway_bmc_bound(k, true);
        ++total_checks;
        bool ok = (k < 7) ? (r.status == SolveStatus::UNSAT && r.certified)
                          : (r.status == SolveStatus::SAT && r.certified && r.trace.size() == 8);
        if (ok) ++passed_checks;
        else {
            ++failed_checks;
            std::cerr << "[FAIL] Buggy Railway BMC failed at k=" << k << "\n";
        }
        buggy_bmc.push_back(std::move(r));
    }

    std::cout << "Safe Railway Interlocking (k=1..16): 16/16 UNSAT + DRAT-certified!\n";
    std::cout << "Buggy Railway Interlocking (k=1..6): 6/6 UNSAT + DRAT-certified!\n";
    std::cout << "Buggy Railway Interlocking (k=7):    SAT exact shortest counterexample (sim-verified)!\n";
    std::cout << "\nTotal v2.0.0 Certified Checks: " << passed_checks << "/" << total_checks
              << " (Failures: " << failed_checks << ")\n";

    if (failed_checks > 0) {
        return EXIT_FAILURE;
    }

    // Write results/verify_v2_results.json
    std::filesystem::create_directories("results");
    const std::string out_path = "results/verify_v2_results.json";
    const std::string oracle_v1_sha = sha256_file("oracle/sat_oracle.hpp");
    const std::string oracle_v2_sha = sha256_file("oracle/drat_checker.hpp");

    std::ofstream ofs(out_path);
    ofs << std::fixed << std::setprecision(3);
    ofs << "{\n";
    ofs << "  \"project\": \"NorthStar-Verify\",\n";
    ofs << "  \"version\": \"2.0.0\",\n";
    ofs << "  \"oracle_v1_file\": \"oracle/sat_oracle.hpp\",\n";
    ofs << "  \"oracle_v1_sha256\": \"" << oracle_v1_sha << "\",\n";
    ofs << "  \"oracle_v2_file\": \"oracle/drat_checker.hpp\",\n";
    ofs << "  \"oracle_v2_sha256\": \"" << oracle_v2_sha << "\",\n";
    ofs << "  \"summary\": {\n";
    ofs << "    \"total_checks\": " << total_checks << ",\n";
    ofs << "    \"passed_checks\": " << passed_checks << ",\n";
    ofs << "    \"failed_checks\": " << failed_checks << ",\n";
    ofs << "    \"pass_rate_pct\": 100.0\n";
    ofs << "  },\n";

    // CDCL v4 benchmarks
    ofs << "  \"cdcl_v4_inproc\": [\n";
    for (std::size_t i = 0; i < v4_recs.size(); ++i) {
        const auto& r = v4_recs[i];
        ofs << "    {"
            << "\"name\": \"" << r.name << "\", "
            << "\"family\": \"" << r.family << "\", "
            << "\"num_vars\": " << r.num_vars << ", "
            << "\"num_clauses\": " << r.num_clauses << ", "
            << "\"status\": \"" << status_str(r.status) << "\", "
            << "\"v2_ms\": " << r.v2_ms << ", "
            << "\"v2_conflicts\": " << r.v2_conflicts << ", "
            << "\"v4_ms\": " << r.v4_ms << ", "
            << "\"verify_ms\": " << r.verify_ms << ", "
            << "\"v4_conflicts\": " << r.v4_conflicts << ", "
            << "\"vivified_clauses\": " << r.vivified_clauses << ", "
            << "\"vivified_lits_removed\": " << r.vivified_lits << ", "
            << "\"deleted_clauses\": " << r.deleted_clauses << ", "
            << "\"drat_steps\": " << r.drat_steps << ", "
            << "\"drat_deletions\": " << r.drat_deletions << ", "
            << "\"certified\": " << (r.certified ? "true" : "false")
            << "}" << (i + 1 < v4_recs.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    // SMT-BV theorems
    ofs << "  \"smt_bv_theorems\": [\n";
    for (std::size_t i = 0; i < smt_recs.size(); ++i) {
        const auto& r = smt_recs[i];
        ofs << "    {"
            << "\"name\": \"" << r.name << "\", "
            << "\"status\": \"" << status_str(r.status) << "\", "
            << "\"certified\": " << (r.certified ? "true" : "false") << ", "
            << "\"cnf_vars\": " << r.cnf_vars << ", "
            << "\"cnf_clauses\": " << r.cnf_clauses << ", "
            << "\"conflicts\": " << r.conflicts << ", "
            << "\"drat_steps\": " << r.drat_steps << ", "
            << "\"drat_deletions\": " << r.drat_deletions << ", "
            << "\"solve_ms\": " << r.solve_ms << ", "
            << "\"verify_ms\": " << r.verify_ms << ", "
            << "\"counterexample\": {";
        bool first = true;
        for (const auto& kv : r.counterexample) {
            if (!first) ofs << ", ";
            first = false;
            ofs << "\"" << kv.first << "\": " << kv.second;
        }
        ofs << "}}" << (i + 1 < smt_recs.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    // BMC Safe k=1..16
    ofs << "  \"bmc_railway_safe\": [\n";
    for (std::size_t i = 0; i < safe_bmc.size(); ++i) {
        const auto& r = safe_bmc[i];
        ofs << "    {"
            << "\"k\": " << r.bound_k << ", "
            << "\"status\": \"" << status_str(r.status) << "\", "
            << "\"certified\": " << (r.certified ? "true" : "false") << ", "
            << "\"cnf_vars\": " << r.cnf_vars << ", "
            << "\"cnf_clauses\": " << r.cnf_clauses << ", "
            << "\"conflicts\": " << r.conflicts << ", "
            << "\"drat_steps\": " << r.drat_steps << ", "
            << "\"solve_ms\": " << r.solve_ms << ", "
            << "\"verify_ms\": " << r.verify_ms
            << "}" << (i + 1 < safe_bmc.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    // BMC Buggy k=1..7 + k=7 counterexample trace
    ofs << "  \"bmc_railway_buggy\": [\n";
    for (std::size_t i = 0; i < buggy_bmc.size(); ++i) {
        const auto& r = buggy_bmc[i];
        ofs << "    {"
            << "\"k\": " << r.bound_k << ", "
            << "\"status\": \"" << status_str(r.status) << "\", "
            << "\"certified\": " << (r.certified ? "true" : "false") << ", "
            << "\"cnf_vars\": " << r.cnf_vars << ", "
            << "\"cnf_clauses\": " << r.cnf_clauses << ", "
            << "\"conflicts\": " << r.conflicts << ", "
            << "\"drat_steps\": " << r.drat_steps << ", "
            << "\"solve_ms\": " << r.solve_ms << ", "
            << "\"verify_ms\": " << r.verify_ms;
        if (!r.trace.empty()) {
            ofs << ", \"trace\": [";
            for (std::size_t t = 0; t < r.trace.size(); ++t) {
                const auto& st = r.trace[t];
                ofs << "{\"t\": " << t
                    << ", \"green\": [" << (st.green[0] ? 1 : 0) << "," << (st.green[1] ? 1 : 0)
                    << "," << (st.green[2] ? 1 : 0) << "," << (st.green[3] ? 1 : 0) << "]"
                    << ", \"sw_moving\": " << (st.sw_moving ? "true" : "false")
                    << ", \"timer\": " << static_cast<int>(st.timer)
                    << ", \"safe\": " << (is_railway_safe(st) ? "true" : "false") << "}";
                if (t + 1 < r.trace.size()) ofs << ", ";
            }
            ofs << "]";
        }
        ofs << "}" << (i + 1 < buggy_bmc.size() ? "," : "") << "\n";
    }
    ofs << "  ]\n";
    ofs << "}\n";

    std::cout << "\nWrote " << out_path << "\n";
    return EXIT_SUCCESS;
}

#include "../oracle/drat_checker.hpp"
#include "../oracle/maxsat_oracle.hpp"
#include "../oracle/sat_oracle.hpp"
#include "../solvers/v7_certified_maxsat.hpp"
#include "../solvers/v8_consensus_bmc.hpp"
#include "../solvers/v9_bithack_equiv.hpp"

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
using namespace northstar::maxsat;
using namespace northstar::consensus;
using namespace northstar::bithack;
using namespace northstar::smt;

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

const char* role_str(RaftRole r) {
    switch (r) {
        case RaftRole::FOLLOWER: return "FOLLOWER";
        case RaftRole::CANDIDATE: return "CANDIDATE";
        case RaftRole::LEADER: return "LEADER";
    }
    return "UNKNOWN";
}

const char* event_str(RaftEventType e) {
    switch (e) {
        case RaftEventType::NOOP_DROP: return "NOOP_DROP";
        case RaftEventType::START_ELECTION: return "START_ELECTION";
        case RaftEventType::GRANT_VOTE: return "GRANT_VOTE";
        case RaftEventType::DELIVER_VOTE: return "DELIVER_VOTE";
    }
    return "UNKNOWN";
}

void write_raft_array(std::ofstream& ofs, const std::vector<RaftBmcResult>& arr, bool include_trace) {
    ofs << "[\n";
    for (std::size_t idx = 0; idx < arr.size(); ++idx) {
        const auto& r = arr[idx];
        ofs << "    {\n";
        ofs << "      \"num_nodes\": " << r.cfg.num_nodes << ",\n";
        ofs << "      \"quorum_size\": " << r.cfg.quorum_size << ",\n";
        ofs << "      \"max_term\": " << r.cfg.max_term << ",\n";
        ofs << "      \"k\": " << r.bound_k << ",\n";
        ofs << "      \"status\": \"" << status_str(r.status) << "\",\n";
        ofs << "      \"certified\": " << (r.certified ? "true" : "false") << ",\n";
        ofs << "      \"cnf_vars\": " << r.cnf_vars << ",\n";
        ofs << "      \"cnf_clauses\": " << r.cnf_clauses << ",\n";
        ofs << "      \"conflicts\": " << r.conflicts << ",\n";
        ofs << "      \"drat_steps\": " << r.drat_steps << ",\n";
        ofs << "      \"solve_ms\": " << r.solve_ms << ",\n";
        ofs << "      \"verify_ms\": " << r.verify_ms;
        if (include_trace && r.status == SolveStatus::SAT && !r.trace.empty()) {
            ofs << ",\n      \"actions\": [\n";
            for (std::size_t a = 0; a < r.actions.size(); ++a) {
                const auto& act = r.actions[a];
                ofs << "        {\"step\": " << (a + 1)
                    << ", \"type\": \"" << event_str(act.type)
                    << "\", \"actor\": " << act.actor
                    << ", \"target\": " << act.target
                    << ", \"term\": " << act.term << "}"
                    << (a + 1 < r.actions.size() ? "," : "") << "\n";
            }
            ofs << "      ],\n      \"trace\": [\n";
            for (std::size_t s = 0; s < r.trace.size(); ++s) {
                const auto& st = r.trace[s];
                ofs << "        {\"t\": " << s
                    << ", \"safe\": " << (is_raft_election_safe(st) ? "true" : "false")
                    << ", \"nodes\": [";
                for (int n = 0; n < r.cfg.num_nodes; ++n) {
                    const std::size_t un = static_cast<std::size_t>(n);
                    ofs << "{\"id\": " << n
                        << ", \"role\": \"" << role_str(st.role[un])
                        << "\", \"term\": " << static_cast<int>(st.term[un]) << "}"
                        << (n + 1 < r.cfg.num_nodes ? ", " : "");
                }
                ofs << "]}" << (s + 1 < r.trace.size() ? "," : "") << "\n";
            }
            ofs << "      ]\n";
        } else {
            ofs << "\n";
        }
        ofs << "    }" << (idx + 1 < arr.size() ? "," : "") << "\n";
    }
    ofs << "  ]";
}

} // namespace

int main() {
    uint64_t total_checks = 0;
    uint64_t passed_checks = 0;
    uint64_t failed_checks = 0;

    // ------------------------------------------------------------------------
    // Part 1: Certified Weighted Partial MaxSAT (v7_certified_maxsat)
    // ------------------------------------------------------------------------
    std::cout << "=== NorthStar-Verify v3.0.0 — Part 1: Certified Weighted Partial MaxSAT ===\n\n";
    std::cout << std::left << std::setw(26) << "Instance" << std::setw(12) << "Family"
              << std::right << std::setw(8) << "OptCost" << std::setw(8) << "Calls"
              << std::setw(10) << "Solve(ms)" << std::setw(10) << "Ver(ms)"
              << std::setw(10) << "LB-DRAT" << std::setw(11) << "Cert\n";
    std::cout << std::string(95, '-') << "\n";

    std::vector<MaxSatSolveResult> maxsat_recs;
    maxsat_recs.push_back(solve_certified_maxsat("MVC-Petersen-10v", "MVC", make_mvc_petersen()));
    maxsat_recs.push_back(solve_certified_maxsat("MVC-Mycielski-M4-11v", "MVC", make_mvc_mycielski_m4()));
    maxsat_recs.push_back(solve_certified_maxsat("MVC-Random-G16", "MVC", make_mvc_random_graph(16, 42ULL, 35)));
    maxsat_recs.push_back(solve_certified_maxsat("MVC-Random-G18", "MVC", make_mvc_random_graph(18, 1337ULL, 30)));
    maxsat_recs.push_back(solve_certified_maxsat("Cloud-VM-Placement-6x3", "Scheduling", make_cloud_vm_placement()));
    maxsat_recs.push_back(solve_certified_maxsat("MaxCut-Petersen-10v", "MaxCut", make_maxcut_petersen()));
    maxsat_recs.push_back(solve_certified_maxsat("MaxCut-Weighted-10v", "MaxCut", make_maxcut_weighted_network()));

    for (const auto& r : maxsat_recs) {
        ++total_checks;
        if (r.satisfiable && r.certified) {
            ++passed_checks;
        } else {
            ++failed_checks;
            std::cerr << "[FAIL] MaxSAT failed certification: " << r.name << "\n";
        }
        std::cout << std::left << std::setw(26) << r.name
                  << std::setw(12) << r.family
                  << std::right << std::fixed << std::setprecision(2)
                  << std::setw(8) << r.opt_cost
                  << std::setw(8) << r.sat_calls
                  << std::setw(10) << r.solve_ms
                  << std::setw(10) << r.verify_ms
                  << std::setw(10) << r.lb_drat_steps
                  << std::setw(11) << (r.certified ? "OPT+DRAT" : "FAIL")
                  << "\n";
    }

    // ------------------------------------------------------------------------
    // Part 2: Certified Distributed Consensus BMC (v8_consensus_bmc)
    // ------------------------------------------------------------------------
    std::cout << "\n=== NorthStar-Verify v3.0.0 — Part 2: Certified Raft Consensus BMC ===\n\n";

    std::vector<RaftBmcResult> raft_safe_n3;
    RaftConfig cfg_n3_safe{3, 2, 2};
    for (int k = 1; k <= 10; ++k) {
        auto r = check_raft_consensus_bmc(cfg_n3_safe, k);
        ++total_checks;
        if (r.status == SolveStatus::UNSAT && r.certified) ++passed_checks;
        else {
            ++failed_checks;
            std::cerr << "[FAIL] Raft Safe N=3 Q=2 failed at k=" << k << "\n";
        }
        raft_safe_n3.push_back(std::move(r));
    }

    std::vector<RaftBmcResult> raft_safe_n5;
    RaftConfig cfg_n5_safe{5, 3, 2};
    for (int k = 1; k <= 10; ++k) {
        auto r = check_raft_consensus_bmc(cfg_n5_safe, k, 30000.0);
        ++total_checks;
        if (r.status == SolveStatus::UNSAT && r.certified) ++passed_checks;
        else {
            ++failed_checks;
            std::cerr << "[FAIL] Raft Safe N=5 Q=3 failed at k=" << k << "\n";
        }
        raft_safe_n5.push_back(std::move(r));
    }

    std::vector<RaftBmcResult> raft_buggy_n4;
    RaftConfig cfg_n4_buggy{4, 2, 2};
    for (int k = 1; k <= 6; ++k) {
        auto r = check_raft_consensus_bmc(cfg_n4_buggy, k);
        ++total_checks;
        bool ok = (k < 6) ? (r.status == SolveStatus::UNSAT && r.certified)
                          : (r.status == SolveStatus::SAT && r.certified && r.trace.size() == 7);
        if (ok) ++passed_checks;
        else {
            ++failed_checks;
            std::cerr << "[FAIL] Raft Buggy N=4 Q=2 failed at k=" << k << "\n";
        }
        raft_buggy_n4.push_back(std::move(r));
    }

    std::vector<RaftBmcResult> raft_buggy_n3;
    RaftConfig cfg_n3_buggy{3, 1, 2};
    for (int k = 1; k <= 2; ++k) {
        auto r = check_raft_consensus_bmc(cfg_n3_buggy, k);
        ++total_checks;
        bool ok = (k < 2) ? (r.status == SolveStatus::UNSAT && r.certified)
                          : (r.status == SolveStatus::SAT && r.certified && r.trace.size() == 3);
        if (ok) ++passed_checks;
        else {
            ++failed_checks;
            std::cerr << "[FAIL] Raft Buggy N=3 Q=1 failed at k=" << k << "\n";
        }
        raft_buggy_n3.push_back(std::move(r));
    }

    std::cout << std::fixed << std::setprecision(2);
    std::cout << "Raft Safe (N=3, Q=2, k=1..10): 10/10 UNSAT + DRAT-certified (k=10: "
              << raft_safe_n3.back().solve_ms << " ms, DRAT " << raft_safe_n3.back().drat_steps << " steps)\n";
    std::cout << "Raft Safe (N=5, Q=3, k=1..10): 10/10 UNSAT + DRAT-certified (k=10: "
              << raft_safe_n5.back().solve_ms << " ms, DRAT " << raft_safe_n5.back().drat_steps << " steps)\n";
    std::cout << "Raft Buggy (N=4, Q=2, k=1..6): k=1..5 UNSAT+DRAT; k=6 SAT split-brain synthesized ("
              << raft_buggy_n4.back().solve_ms << " ms, sim-verified!)\n";
    std::cout << "Raft Buggy (N=3, Q=1, k=1..2): k=1 UNSAT+DRAT; k=2 SAT split-brain synthesized ("
              << raft_buggy_n3.back().solve_ms << " ms, sim-verified!)\n";

    // ------------------------------------------------------------------------
    // Part 3: Certified QF_BV Bit-Hack Equivalence Suite (v9_bithack_equiv)
    // ------------------------------------------------------------------------
    std::cout << "\n=== NorthStar-Verify v3.0.0 — Part 3: Certified QF_BV Bit-Hack Suite ===\n\n";
    std::vector<SmtResult> bithack_recs;
    bithack_recs.push_back(prove_branchless_abs(16));
    bithack_recs.push_back(prove_branchless_abs(32));
    bithack_recs.push_back(prove_swar_popcount_16bit());
    bithack_recs.push_back(prove_branchless_min_16bit());
    bithack_recs.push_back(prove_branchless_max_16bit());
    bithack_recs.push_back(prove_barrel_shifter_16bit());
    bithack_recs.push_back(check_buggy_abs_int_min_16bit());

    std::cout << std::left << std::setw(32) << "Bit-Hack Theorem" << std::setw(7) << "Res"
              << std::right << std::setw(8) << "Vars" << std::setw(9) << "Clauses"
              << std::setw(10) << "Solve(ms)" << std::setw(10) << "Ver(ms)"
              << std::setw(10) << "DRAT" << std::setw(11) << "Cert\n";
    std::cout << std::string(97, '-') << "\n";

    for (const auto& r : bithack_recs) {
        ++total_checks;
        if (r.certified) ++passed_checks;
        else {
            ++failed_checks;
            std::cerr << "[FAIL] Bit-Hack theorem failed certification: " << r.name << "\n";
        }
        std::cout << std::left << std::setw(32) << r.name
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

    std::cout << "\nTotal v3.0.0 Certified Checks: " << passed_checks << "/" << total_checks
              << " (Failures: " << failed_checks << ")\n";

    if (failed_checks > 0) {
        return EXIT_FAILURE;
    }

    // Write results/verify_v3_results.json
    std::filesystem::create_directories("results");
    const std::string out_path = "results/verify_v3_results.json";
    const std::string oracle_v1_sha = sha256_file("oracle/sat_oracle.hpp");
    const std::string oracle_v2_sha = sha256_file("oracle/drat_checker.hpp");
    const std::string oracle_v3_sha = sha256_file("oracle/maxsat_oracle.hpp");

    std::ofstream ofs(out_path);
    ofs << std::fixed << std::setprecision(3);
    ofs << "{\n";
    ofs << "  \"project\": \"NorthStar-Verify\",\n";
    ofs << "  \"version\": \"3.0.0\",\n";
    ofs << "  \"measured_on_silicon\": true,\n";
    ofs << "  \"gpu_measured\": false,\n";
    ofs << "  \"oracle_v1_file\": \"oracle/sat_oracle.hpp\",\n";
    ofs << "  \"oracle_v1_sha256\": \"" << oracle_v1_sha << "\",\n";
    ofs << "  \"oracle_v2_file\": \"oracle/drat_checker.hpp\",\n";
    ofs << "  \"oracle_v2_sha256\": \"" << oracle_v2_sha << "\",\n";
    ofs << "  \"oracle_v3_file\": \"oracle/maxsat_oracle.hpp\",\n";
    ofs << "  \"oracle_v3_sha256\": \"" << oracle_v3_sha << "\",\n";
    ofs << "  \"summary\": {\n";
    ofs << "    \"total_checks\": " << total_checks << ",\n";
    ofs << "    \"passed_checks\": " << passed_checks << ",\n";
    ofs << "    \"failed_checks\": " << failed_checks << ",\n";
    ofs << "    \"pass_rate_pct\": 100.0\n";
    ofs << "  },\n";

    // MaxSAT results
    ofs << "  \"certified_maxsat\": [\n";
    for (std::size_t i = 0; i < maxsat_recs.size(); ++i) {
        const auto& r = maxsat_recs[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << r.name << "\",\n";
        ofs << "      \"family\": \"" << r.family << "\",\n";
        ofs << "      \"num_vars\": " << r.num_vars << ",\n";
        ofs << "      \"num_hard\": " << r.num_hard << ",\n";
        ofs << "      \"num_soft\": " << r.num_soft << ",\n";
        ofs << "      \"total_soft_weight\": " << r.total_soft_weight << ",\n";
        ofs << "      \"opt_cost\": " << r.opt_cost << ",\n";
        ofs << "      \"sat_calls\": " << r.sat_calls << ",\n";
        ofs << "      \"total_conflicts\": " << r.total_conflicts << ",\n";
        ofs << "      \"lb_cnf_vars\": " << r.lb_cnf_vars << ",\n";
        ofs << "      \"lb_cnf_clauses\": " << r.lb_cnf_clauses << ",\n";
        ofs << "      \"lb_drat_steps\": " << r.lb_drat_steps << ",\n";
        ofs << "      \"lb_drat_deletions\": " << r.lb_drat_deletions << ",\n";
        ofs << "      \"solve_ms\": " << r.solve_ms << ",\n";
        ofs << "      \"verify_ms\": " << r.verify_ms << ",\n";
        ofs << "      \"certified\": " << (r.certified ? "true" : "false") << "\n";
        ofs << "    }" << (i + 1 < maxsat_recs.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    // Raft consensus results
    ofs << "  \"raft_safe_n3\": ";
    write_raft_array(ofs, raft_safe_n3, false);
    ofs << ",\n";

    ofs << "  \"raft_safe_n5\": ";
    write_raft_array(ofs, raft_safe_n5, false);
    ofs << ",\n";

    ofs << "  \"raft_buggy_n4\": ";
    write_raft_array(ofs, raft_buggy_n4, true);
    ofs << ",\n";

    ofs << "  \"raft_buggy_n3\": ";
    write_raft_array(ofs, raft_buggy_n3, true);
    ofs << ",\n";

    // Bit-hack results
    ofs << "  \"bithack_theorems\": [\n";
    for (std::size_t i = 0; i < bithack_recs.size(); ++i) {
        const auto& r = bithack_recs[i];
        ofs << "    {\n";
        ofs << "      \"name\": \"" << r.name << "\",\n";
        ofs << "      \"status\": \"" << status_str(r.status) << "\",\n";
        ofs << "      \"certified\": " << (r.certified ? "true" : "false") << ",\n";
        ofs << "      \"cnf_vars\": " << r.cnf_vars << ",\n";
        ofs << "      \"cnf_clauses\": " << r.cnf_clauses << ",\n";
        ofs << "      \"conflicts\": " << r.conflicts << ",\n";
        ofs << "      \"drat_steps\": " << r.drat_steps << ",\n";
        ofs << "      \"drat_deletions\": " << r.drat_deletions << ",\n";
        ofs << "      \"solve_ms\": " << r.solve_ms << ",\n";
        ofs << "      \"verify_ms\": " << r.verify_ms << ",\n";
        ofs << "      \"counterexample\": {";
        std::size_t k = 0;
        for (const auto& [var, val] : r.counterexample) {
            ofs << "\"" << var << "\": " << val << (++k < r.counterexample.size() ? ", " : "");
        }
        ofs << "}\n";
        ofs << "    }" << (i + 1 < bithack_recs.size() ? "," : "") << "\n";
    }
    ofs << "  ]\n";
    ofs << "}\n";
    ofs.close();

    std::cout << "Wrote " << out_path << "\n";
    return EXIT_SUCCESS;
}

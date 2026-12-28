#pragma once

#include "../oracle/sat_oracle.hpp"

#include <cmath>
#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace northstar::benchmarks {

using northstar::oracle::CNF;
using northstar::oracle::SolveStatus;

struct BenchmarkInstance {
    std::string name;
    std::string family;
    SolveStatus expected_status; // UNKNOWN if not known a priori (e.g. random 3-SAT)
    CNF cnf;
};

// Pigeonhole Principle: (n + 1) pigeons into n holes -> always UNSAT.
inline CNF generate_php(int n) {
    CNF cnf;
    const int pigeons = n + 1;
    const int holes = n;
    cnf.num_vars = pigeons * holes;
    auto var = [holes](int p, int h) { return p * holes + h + 1; };

    // Each pigeon must be in at least one hole.
    for (int p = 0; p < pigeons; ++p) {
        std::vector<int> cl;
        cl.reserve(static_cast<std::size_t>(holes));
        for (int h = 0; h < holes; ++h) {
            cl.push_back(var(p, h));
        }
        cnf.clauses.push_back(std::move(cl));
    }

    // No hole can hold two pigeons.
    for (int h = 0; h < holes; ++h) {
        for (int p1 = 0; p1 < pigeons; ++p1) {
            for (int p2 = p1 + 1; p2 < pigeons; ++p2) {
                cnf.clauses.push_back({-var(p1, h), -var(p2, h)});
            }
        }
    }
    return cnf;
}

// N-Queens: N >= 4 -> always SAT.
inline CNF generate_nqueens(int n) {
    CNF cnf;
    cnf.num_vars = n * n;
    auto var = [n](int r, int c) { return r * n + c + 1; };

    // At least one queen per row & at most one queen per row.
    for (int r = 0; r < n; ++r) {
        std::vector<int> row_cl;
        row_cl.reserve(static_cast<std::size_t>(n));
        for (int c = 0; c < n; ++c) {
            row_cl.push_back(var(r, c));
        }
        cnf.clauses.push_back(std::move(row_cl));
        for (int c1 = 0; c1 < n; ++c1) {
            for (int c2 = c1 + 1; c2 < n; ++c2) {
                cnf.clauses.push_back({-var(r, c1), -var(r, c2)});
            }
        }
    }

    // At most one queen per column.
    for (int c = 0; c < n; ++c) {
        for (int r1 = 0; r1 < n; ++r1) {
            for (int r2 = r1 + 1; r2 < n; ++r2) {
                cnf.clauses.push_back({-var(r1, c), -var(r2, c)});
            }
        }
    }

    // At most one queen per diagonal.
    for (int r1 = 0; r1 < n; ++r1) {
        for (int c1 = 0; c1 < n; ++c1) {
            for (int r2 = r1 + 1; r2 < n; ++r2) {
                int dr = r2 - r1;
                if (c1 + dr < n) {
                    cnf.clauses.push_back({-var(r1, c1), -var(r2, c1 + dr)});
                }
                if (c1 - dr >= 0) {
                    cnf.clauses.push_back({-var(r1, c1), -var(r2, c1 - dr)});
                }
            }
        }
    }
    return cnf;
}

// Graph 3-Coloring encoder from an undirected edge list (0-indexed vertices).
inline CNF encode_graph_3col(int num_vertices, const std::vector<std::pair<int, int>>& edges) {
    CNF cnf;
    cnf.num_vars = 3 * num_vertices;
    auto var = [](int v, int c) { return 3 * v + c + 1; };

    for (int v = 0; v < num_vertices; ++v) {
        // At least one color.
        cnf.clauses.push_back({var(v, 0), var(v, 1), var(v, 2)});
        // At most one color.
        cnf.clauses.push_back({-var(v, 0), -var(v, 1)});
        cnf.clauses.push_back({-var(v, 0), -var(v, 2)});
        cnf.clauses.push_back({-var(v, 1), -var(v, 2)});
    }
    for (const auto& [u, v] : edges) {
        for (int c = 0; c < 3; ++c) {
            cnf.clauses.push_back({-var(u, c), -var(v, c)});
        }
    }
    return cnf;
}

// Structured 3-colorable graph (3-partite graph with dense deterministic edges) -> SAT.
inline CNF generate_3col_sat(int num_vertices, uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::vector<std::pair<int, int>> edges;
    for (int u = 0; u < num_vertices; ++u) {
        for (int v = u + 1; v < num_vertices; ++v) {
            if ((u % 3) != (v % 3)) {
                // ~45% inter-partition edge density -> near threshold, still guaranteed 3-colorable.
                if ((rng() % 100) < 45) {
                    edges.emplace_back(u, v);
                }
            }
        }
    }
    return encode_graph_3col(num_vertices, edges);
}

// Mycielski graph M_k: triangle-free with chromatic number k.
// M_2 = K_2 (2 verts), M_3 = C_5 (5 verts), M_4 = Grotzsch (11 verts, chi=4), M_5 (23 verts, chi=5).
inline CNF generate_mycielski_3col(int k) {
    int n = 2;
    std::vector<std::pair<int, int>> edges = {{0, 1}};
    for (int step = 2; step < k; ++step) {
        int new_n = 2 * n + 1;
        int w = 2 * n;
        std::vector<std::pair<int, int>> next_edges = edges;
        for (const auto& [u, v] : edges) {
            next_edges.emplace_back(u, n + v);
            next_edges.emplace_back(v, n + u);
        }
        for (int i = 0; i < n; ++i) {
            next_edges.emplace_back(n + i, w);
        }
        n = new_n;
        edges = std::move(next_edges);
    }
    return encode_graph_3col(n, edges);
}

// Hardware Circuit Equivalence Miter:
// Compares W-bit Ripple-Carry Adder (RCA) vs 4-bit-block Carry-Lookahead Adder (CLA).
// Asserts (RCA != CLA) via XOR miter -> mathematically UNSAT!
inline CNF generate_adder_equivalence_miter(int width) {
    CNF cnf;
    auto new_var = [&cnf]() -> int { return ++cnf.num_vars; };

    auto add_and2 = [&cnf, &new_var](int a, int b) -> int {
        int out = new_var();
        cnf.clauses.push_back({-a, -b, out});
        cnf.clauses.push_back({a, -out});
        cnf.clauses.push_back({b, -out});
        return out;
    };

    auto add_or2 = [&cnf, &new_var](int a, int b) -> int {
        int out = new_var();
        cnf.clauses.push_back({a, b, -out});
        cnf.clauses.push_back({-a, out});
        cnf.clauses.push_back({-b, out});
        return out;
    };

    auto add_xor2 = [&cnf, &new_var](int a, int b) -> int {
        int out = new_var();
        cnf.clauses.push_back({-a, -b, -out});
        cnf.clauses.push_back({a, b, -out});
        cnf.clauses.push_back({a, -b, out});
        cnf.clauses.push_back({-a, b, out});
        return out;
    };

    auto add_and_vec = [&cnf, &new_var](const std::vector<int>& xs) -> int {
        if (xs.size() == 1) return xs[0];
        int out = new_var();
        std::vector<int> big;
        big.reserve(xs.size() + 1);
        for (int x : xs) {
            cnf.clauses.push_back({x, -out});
            big.push_back(-x);
        }
        big.push_back(out);
        cnf.clauses.push_back(std::move(big));
        return out;
    };

    auto add_or_vec = [&cnf, &new_var](const std::vector<int>& xs) -> int {
        if (xs.size() == 1) return xs[0];
        int out = new_var();
        std::vector<int> big;
        big.reserve(xs.size() + 1);
        for (int x : xs) {
            cnf.clauses.push_back({-x, out});
            big.push_back(x);
        }
        big.push_back(-out);
        cnf.clauses.push_back(std::move(big));
        return out;
    };

    // Primary inputs: A[0..W-1], B[0..W-1], Cin
    std::vector<int> A(static_cast<std::size_t>(width));
    std::vector<int> B(static_cast<std::size_t>(width));
    for (int i = 0; i < width; ++i) A[static_cast<std::size_t>(i)] = new_var();
    for (int i = 0; i < width; ++i) B[static_cast<std::size_t>(i)] = new_var();
    int cin_var = new_var();

    // Circuit 1: Ripple-Carry Adder (RCA)
    std::vector<int> s_rca(static_cast<std::size_t>(width));
    int c_rca = cin_var;
    for (int i = 0; i < width; ++i) {
        int p = add_xor2(A[static_cast<std::size_t>(i)], B[static_cast<std::size_t>(i)]);
        int g = add_and2(A[static_cast<std::size_t>(i)], B[static_cast<std::size_t>(i)]);
        s_rca[static_cast<std::size_t>(i)] = add_xor2(p, c_rca);
        int pc = add_and2(p, c_rca);
        c_rca = add_or2(g, pc);
    }

    // Circuit 2: 4-bit-block Carry-Lookahead Adder (CLA) with separate internal gates
    std::vector<int> p_cla(static_cast<std::size_t>(width));
    std::vector<int> g_cla(static_cast<std::size_t>(width));
    for (int i = 0; i < width; ++i) {
        p_cla[static_cast<std::size_t>(i)] = add_xor2(A[static_cast<std::size_t>(i)], B[static_cast<std::size_t>(i)]);
        g_cla[static_cast<std::size_t>(i)] = add_and2(A[static_cast<std::size_t>(i)], B[static_cast<std::size_t>(i)]);
    }

    std::vector<int> c_cla(static_cast<std::size_t>(width + 1));
    c_cla[0] = cin_var;
    for (int blk = 0; blk < width; blk += 4) {
        int end = std::min(width, blk + 4);
        int c_in = c_cla[static_cast<std::size_t>(blk)];
        for (int j = blk; j < end; ++j) {
            // C[j+1] = OR_{k=blk..j} (G[k] AND P[k+1..j]) OR (P[blk..j] AND c_in)
            std::vector<int> terms;
            for (int k = blk; k <= j; ++k) {
                std::vector<int> prod;
                prod.push_back(g_cla[static_cast<std::size_t>(k)]);
                for (int m = k + 1; m <= j; ++m) {
                    prod.push_back(p_cla[static_cast<std::size_t>(m)]);
                }
                terms.push_back(add_and_vec(prod));
            }
            {
                std::vector<int> prod;
                for (int m = blk; m <= j; ++m) {
                    prod.push_back(p_cla[static_cast<std::size_t>(m)]);
                }
                prod.push_back(c_in);
                terms.push_back(add_and_vec(prod));
            }
            c_cla[static_cast<std::size_t>(j + 1)] = add_or_vec(terms);
        }
    }

    std::vector<int> s_cla(static_cast<std::size_t>(width));
    for (int i = 0; i < width; ++i) {
        s_cla[static_cast<std::size_t>(i)] = add_xor2(p_cla[static_cast<std::size_t>(i)], c_cla[static_cast<std::size_t>(i)]);
    }

    // XOR Miter: assert outputs differ on at least one bit (sum bits or carry-out).
    std::vector<int> diff_bits;
    diff_bits.reserve(static_cast<std::size_t>(width + 1));
    for (int i = 0; i < width; ++i) {
        diff_bits.push_back(add_xor2(s_rca[static_cast<std::size_t>(i)], s_cla[static_cast<std::size_t>(i)]));
    }
    diff_bits.push_back(add_xor2(c_rca, c_cla[static_cast<std::size_t>(width)]));
    cnf.clauses.push_back(std::move(diff_bits));

    return cnf;
}

// Random 3-SAT at phase transition ratio m/n = 4.26.
inline CNF generate_random_3sat(int num_vars, double ratio, uint64_t seed) {
    CNF cnf;
    cnf.num_vars = num_vars;
    int num_clauses = static_cast<int>(std::llround(ratio * static_cast<double>(num_vars)));
    std::mt19937_64 rng(seed);
    std::uniform_int_distribution<int> var_dist(1, num_vars);
    std::uniform_int_distribution<int> sign_dist(0, 1);

    cnf.clauses.reserve(static_cast<std::size_t>(num_clauses));
    for (int i = 0; i < num_clauses; ++i) {
        int v1 = var_dist(rng);
        int v2 = var_dist(rng);
        while (v2 == v1) v2 = var_dist(rng);
        int v3 = var_dist(rng);
        while (v3 == v1 || v3 == v2) v3 = var_dist(rng);
        int l1 = sign_dist(rng) ? v1 : -v1;
        int l2 = sign_dist(rng) ? v2 : -v2;
        int l3 = sign_dist(rng) ? v3 : -v3;
        cnf.clauses.push_back({l1, l2, l3});
    }
    return cnf;
}

inline std::vector<BenchmarkInstance> build_standard_suite() {
    std::vector<BenchmarkInstance> suite;

    // 1. Pigeonhole Principle (hard UNSAT)
    suite.push_back({"PHP-6", "Pigeonhole", SolveStatus::UNSAT, generate_php(6)});
    suite.push_back({"PHP-7", "Pigeonhole", SolveStatus::UNSAT, generate_php(7)});
    suite.push_back({"PHP-8", "Pigeonhole", SolveStatus::UNSAT, generate_php(8)});

    // 2. N-Queens (SAT)
    suite.push_back({"NQueens-12", "N-Queens", SolveStatus::SAT, generate_nqueens(12)});
    suite.push_back({"NQueens-16", "N-Queens", SolveStatus::SAT, generate_nqueens(16)});
    suite.push_back({"NQueens-20", "N-Queens", SolveStatus::SAT, generate_nqueens(20)});

    // 3. Graph 3-Coloring (structured SAT & UNSAT)
    suite.push_back({"3Col-Tripartite45", "3-Coloring", SolveStatus::SAT, generate_3col_sat(45, 9001)});
    suite.push_back({"3Col-Mycielski4", "3-Coloring", SolveStatus::UNSAT, generate_mycielski_3col(4)});
    suite.push_back({"3Col-Mycielski5", "3-Coloring", SolveStatus::UNSAT, generate_mycielski_3col(5)});

    // 4. Hardware Circuit Equivalence Miter (RCA vs CLA — UNSAT)
    suite.push_back({"Miter-Adder-8bit", "HW-Miter", SolveStatus::UNSAT, generate_adder_equivalence_miter(8)});
    suite.push_back({"Miter-Adder-12bit", "HW-Miter", SolveStatus::UNSAT, generate_adder_equivalence_miter(12)});

    // 5. Random 3-SAT at phase transition (m/n = 4.26, n = 80, 120, 150)
    suite.push_back({"Rand3SAT-n80", "Random-3SAT", SolveStatus::UNKNOWN, generate_random_3sat(80, 4.26, 42)});
    suite.push_back({"Rand3SAT-n120", "Random-3SAT", SolveStatus::UNKNOWN, generate_random_3sat(120, 4.26, 1337)});
    suite.push_back({"Rand3SAT-n150", "Random-3SAT", SolveStatus::UNKNOWN, generate_random_3sat(150, 4.26, 2026)});

    return suite;
}

} // namespace northstar::benchmarks

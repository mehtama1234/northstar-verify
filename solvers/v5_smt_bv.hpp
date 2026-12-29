#pragma once

#include "../oracle/drat_checker.hpp"
#include "../oracle/sat_oracle.hpp"
#include "v4_cdcl_inproc.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace northstar::smt {

using BvId = int;

enum class BvOp {
    VAR,
    CONST,
    NOT,
    AND,
    OR,
    XOR,
    SHL,
    LSHR,
    ASHR,
    ADD,
    SUB,
    ADD_BUGGY_CARRY,
    MUL,
    MUL_CSA,
    EQ,
    ULT,
    SLT,
    ITE
};

struct BvNode {
    BvOp op = BvOp::CONST;
    int width = 1;
    std::string name;
    uint64_t const_val = 0;
    int aux_param = 0; // e.g., bug_bit for ADD_BUGGY_CARRY
    BvId a = -1;
    BvId b = -1;
    BvId c = -1;
};

inline uint64_t width_mask(int w) {
    if (w >= 64) return ~0ULL;
    if (w <= 0) return 0ULL;
    return (1ULL << w) - 1ULL;
}

inline int64_t sign_extend(uint64_t val, int w) {
    val &= width_mask(w);
    if (w <= 0 || w >= 64) return static_cast<int64_t>(val);
    uint64_t sign_bit = 1ULL << (w - 1);
    if (val & sign_bit) {
        return static_cast<int64_t>(val | ~width_mask(w));
    }
    return static_cast<int64_t>(val);
}

class BvContext {
public:
    BvId mk_var(const std::string& name, int width) {
        BvId id = static_cast<BvId>(nodes_.size());
        BvNode n;
        n.op = BvOp::VAR;
        n.width = width;
        n.name = name;
        nodes_.push_back(std::move(n));
        var_ids_.push_back(id);
        return id;
    }

    BvId mk_const(uint64_t val, int width) {
        BvId id = static_cast<BvId>(nodes_.size());
        BvNode n;
        n.op = BvOp::CONST;
        n.width = width;
        n.const_val = val & width_mask(width);
        nodes_.push_back(std::move(n));
        return id;
    }

    BvId mk_not(BvId a) { return add_unary(BvOp::NOT, a, nodes_[static_cast<std::size_t>(a)].width); }
    BvId mk_and(BvId a, BvId b) { return add_binary(BvOp::AND, a, b, nodes_[static_cast<std::size_t>(a)].width); }
    BvId mk_or(BvId a, BvId b) { return add_binary(BvOp::OR, a, b, nodes_[static_cast<std::size_t>(a)].width); }
    BvId mk_xor(BvId a, BvId b) { return add_binary(BvOp::XOR, a, b, nodes_[static_cast<std::size_t>(a)].width); }
    BvId mk_shl(BvId a, BvId b) { return add_binary(BvOp::SHL, a, b, nodes_[static_cast<std::size_t>(a)].width); }
    BvId mk_lshr(BvId a, BvId b) { return add_binary(BvOp::LSHR, a, b, nodes_[static_cast<std::size_t>(a)].width); }
    BvId mk_ashr(BvId a, BvId b) { return add_binary(BvOp::ASHR, a, b, nodes_[static_cast<std::size_t>(a)].width); }
    BvId mk_add(BvId a, BvId b) { return add_binary(BvOp::ADD, a, b, nodes_[static_cast<std::size_t>(a)].width); }
    BvId mk_sub(BvId a, BvId b) { return add_binary(BvOp::SUB, a, b, nodes_[static_cast<std::size_t>(a)].width); }
    BvId mk_mul(BvId a, BvId b) { return add_binary(BvOp::MUL, a, b, nodes_[static_cast<std::size_t>(a)].width); }
    BvId mk_mul_csa(BvId a, BvId b) { return add_binary(BvOp::MUL_CSA, a, b, nodes_[static_cast<std::size_t>(a)].width); }

    BvId mk_add_buggy_carry(BvId a, BvId b, int bug_bit) {
        BvId id = static_cast<BvId>(nodes_.size());
        BvNode n;
        n.op = BvOp::ADD_BUGGY_CARRY;
        n.width = nodes_[static_cast<std::size_t>(a)].width;
        n.a = a;
        n.b = b;
        n.aux_param = bug_bit;
        nodes_.push_back(std::move(n));
        return id;
    }

    BvId mk_eq(BvId a, BvId b) { return add_binary(BvOp::EQ, a, b, 1); }
    BvId mk_neq(BvId a, BvId b) { return mk_not(mk_eq(a, b)); }
    BvId mk_ult(BvId a, BvId b) { return add_binary(BvOp::ULT, a, b, 1); }
    BvId mk_slt(BvId a, BvId b) { return add_binary(BvOp::SLT, a, b, 1); }
    BvId mk_sgt(BvId a, BvId b) { return mk_slt(b, a); }
    BvId mk_sge(BvId a, BvId b) { return mk_not(mk_slt(a, b)); }

    BvId mk_ite(BvId cond, BvId t, BvId e) {
        BvId id = static_cast<BvId>(nodes_.size());
        BvNode n;
        n.op = BvOp::ITE;
        n.width = nodes_[static_cast<std::size_t>(t)].width;
        n.a = cond;
        n.b = t;
        n.c = e;
        nodes_.push_back(std::move(n));
        return id;
    }

    void assert_true(BvId cond) {
        assertions_.push_back(cond);
    }

    const std::vector<BvNode>& nodes() const { return nodes_; }
    const std::vector<BvId>& var_ids() const { return var_ids_; }
    const std::vector<BvId>& assertions() const { return assertions_; }

    // Direct independent bit-vector evaluation for certifying SAT counterexamples.
    uint64_t eval_node(BvId id, const std::unordered_map<std::string, uint64_t>& env) const {
        std::vector<uint64_t> cache(nodes_.size(), 0);
        std::vector<uint8_t> done(nodes_.size(), 0);
        return eval_rec(id, env, cache, done);
    }

    bool verify_bv_assignment(const std::unordered_map<std::string, uint64_t>& env) const {
        std::vector<uint64_t> cache(nodes_.size(), 0);
        std::vector<uint8_t> done(nodes_.size(), 0);
        for (BvId a : assertions_) {
            if (eval_rec(a, env, cache, done) != 1ULL) {
                return false;
            }
        }
        return true;
    }

private:
    std::vector<BvNode> nodes_;
    std::vector<BvId> var_ids_;
    std::vector<BvId> assertions_;

    BvId add_unary(BvOp op, BvId a, int width) {
        BvId id = static_cast<BvId>(nodes_.size());
        BvNode n;
        n.op = op;
        n.width = width;
        n.a = a;
        nodes_.push_back(std::move(n));
        return id;
    }

    BvId add_binary(BvOp op, BvId a, BvId b, int width) {
        BvId id = static_cast<BvId>(nodes_.size());
        BvNode n;
        n.op = op;
        n.width = width;
        n.a = a;
        n.b = b;
        nodes_.push_back(std::move(n));
        return id;
    }

    uint64_t eval_rec(BvId id,
                      const std::unordered_map<std::string, uint64_t>& env,
                      std::vector<uint64_t>& cache,
                      std::vector<uint8_t>& done) const {
        auto idx = static_cast<std::size_t>(id);
        if (done[idx]) return cache[idx];
        const auto& n = nodes_[idx];
        uint64_t mask = width_mask(n.width);
        uint64_t val = 0;

        switch (n.op) {
            case BvOp::VAR: {
                auto it = env.find(n.name);
                val = (it != env.end()) ? (it->second & mask) : 0ULL;
                break;
            }
            case BvOp::CONST:
                val = n.const_val & mask;
                break;
            case BvOp::NOT:
                val = (~eval_rec(n.a, env, cache, done)) & mask;
                break;
            case BvOp::AND:
                val = (eval_rec(n.a, env, cache, done) & eval_rec(n.b, env, cache, done)) & mask;
                break;
            case BvOp::OR:
                val = (eval_rec(n.a, env, cache, done) | eval_rec(n.b, env, cache, done)) & mask;
                break;
            case BvOp::XOR:
                val = (eval_rec(n.a, env, cache, done) ^ eval_rec(n.b, env, cache, done)) & mask;
                break;
            case BvOp::SHL: {
                uint64_t va = eval_rec(n.a, env, cache, done);
                uint64_t vb = eval_rec(n.b, env, cache, done);
                val = (vb >= static_cast<uint64_t>(n.width)) ? 0ULL : ((va << vb) & mask);
                break;
            }
            case BvOp::LSHR: {
                uint64_t va = eval_rec(n.a, env, cache, done) & mask;
                uint64_t vb = eval_rec(n.b, env, cache, done);
                val = (vb >= static_cast<uint64_t>(n.width)) ? 0ULL : ((va >> vb) & mask);
                break;
            }
            case BvOp::ASHR: {
                uint64_t va = eval_rec(n.a, env, cache, done) & mask;
                uint64_t vb = eval_rec(n.b, env, cache, done);
                bool neg = (n.width > 0) && (((va >> (n.width - 1)) & 1ULL) != 0ULL);
                if (vb >= static_cast<uint64_t>(n.width)) {
                    val = neg ? mask : 0ULL;
                } else if (vb == 0ULL) {
                    val = va;
                } else {
                    uint64_t shifted = va >> vb;
                    uint64_t fill = neg ? (mask & ~(mask >> vb)) : 0ULL;
                    val = (shifted | fill) & mask;
                }
                break;
            }
            case BvOp::ADD:
                val = (eval_rec(n.a, env, cache, done) + eval_rec(n.b, env, cache, done)) & mask;
                break;
            case BvOp::SUB:
                val = (eval_rec(n.a, env, cache, done) - eval_rec(n.b, env, cache, done)) & mask;
                break;
            case BvOp::ADD_BUGGY_CARRY: {
                uint64_t va = eval_rec(n.a, env, cache, done);
                uint64_t vb = eval_rec(n.b, env, cache, done);
                uint64_t res = 0;
                uint64_t carry = 0;
                for (int bit = 0; bit < n.width; ++bit) {
                    uint64_t ba = (va >> bit) & 1ULL;
                    uint64_t bb = (vb >> bit) & 1ULL;
                    uint64_t s = ba ^ bb ^ carry;
                    uint64_t c_out = (ba & bb) | (carry & (ba ^ bb));
                    if (bit == n.aux_param) {
                        c_out ^= 1ULL; // Intentional flipped carry bit!
                    }
                    res |= (s << bit);
                    carry = c_out;
                }
                val = res & mask;
                break;
            }
            case BvOp::MUL:
            case BvOp::MUL_CSA:
                val = (eval_rec(n.a, env, cache, done) * eval_rec(n.b, env, cache, done)) & mask;
                break;
            case BvOp::EQ:
                val = (eval_rec(n.a, env, cache, done) == eval_rec(n.b, env, cache, done)) ? 1ULL : 0ULL;
                break;
            case BvOp::ULT:
                val = (eval_rec(n.a, env, cache, done) < eval_rec(n.b, env, cache, done)) ? 1ULL : 0ULL;
                break;
            case BvOp::SLT: {
                int w = nodes_[static_cast<std::size_t>(n.a)].width;
                int64_t sa = sign_extend(eval_rec(n.a, env, cache, done), w);
                int64_t sb = sign_extend(eval_rec(n.b, env, cache, done), w);
                val = (sa < sb) ? 1ULL : 0ULL;
                break;
            }
            case BvOp::ITE:
                val = (eval_rec(n.a, env, cache, done) & 1ULL)
                          ? (eval_rec(n.b, env, cache, done) & mask)
                          : (eval_rec(n.c, env, cache, done) & mask);
                break;
        }
        cache[idx] = val;
        done[idx] = 1;
        return val;
    }
};

namespace detail_bv {

// Tseitin + Ripple-Carry + Carry-Save Bit-Blaster.
// Uses literal 0 for constant FALSE? No: DIMACS forbids 0, so we use two dedicated
// unit-constrained variables: TRUE_LIT (+1) and FALSE_LIT (-1) with unit clause {1}.
class BitBlaster {
public:
    oracle::CNF cnf;
    std::unordered_map<BvId, std::vector<int>> node_bits;

    BitBlaster() {
        const_true_ = new_var();
        cnf.clauses.push_back({const_true_});
    }

    int const_true() const { return const_true_; }
    int const_false() const { return -const_true_; }

    int new_var() {
        ++cnf.num_vars;
        return cnf.num_vars;
    }

    void add_clause(std::initializer_list<int> lits) {
        std::vector<int> cl;
        cl.reserve(lits.size());
        for (int l : lits) {
            if (l == const_true_) return;  // satisfied
            if (l == -const_true_) continue; // falsified
            cl.push_back(l);
        }
        cnf.clauses.push_back(std::move(cl));
    }

    int mk_and(int a, int b) {
        if (a == const_false() || b == const_false()) return const_false();
        if (a == const_true()) return b;
        if (b == const_true()) return a;
        if (a == b) return a;
        if (a == -b) return const_false();
        int z = new_var();
        add_clause({-z, a});
        add_clause({-z, b});
        add_clause({z, -a, -b});
        return z;
    }

    int mk_or(int a, int b) {
        if (a == const_true() || b == const_true()) return const_true();
        if (a == const_false()) return b;
        if (b == const_false()) return a;
        if (a == b) return a;
        if (a == -b) return const_true();
        int z = new_var();
        add_clause({z, -a});
        add_clause({z, -b});
        add_clause({-z, a, b});
        return z;
    }

    int mk_xor(int a, int b) {
        if (a == const_false()) return b;
        if (b == const_false()) return a;
        if (a == const_true()) return -b;
        if (b == const_true()) return -a;
        if (a == b) return const_false();
        if (a == -b) return const_true();
        int z = new_var();
        add_clause({-z, -a, -b});
        add_clause({-z, a, b});
        add_clause({z, -a, b});
        add_clause({z, a, -b});
        return z;
    }

    int mk_ite(int c, int t, int e) {
        if (c == const_true()) return t;
        if (c == const_false()) return e;
        if (t == e) return t;
        if (t == const_true() && e == const_false()) return c;
        if (t == const_false() && e == const_true()) return -c;
        int z = new_var();
        add_clause({-c, -z, t});
        add_clause({-c, z, -t});
        add_clause({c, -z, e});
        add_clause({c, z, -e});
        return z;
    }

    // Majority(a, b, c) with direct 6-clause encoding (strong BCP propagation).
    int mk_maj(int a, int b, int c) {
        if (a == const_false()) return mk_and(b, c);
        if (a == const_true()) return mk_or(b, c);
        if (b == const_false()) return mk_and(a, c);
        if (b == const_true()) return mk_or(a, c);
        if (c == const_false()) return mk_and(a, b);
        if (c == const_true()) return mk_or(a, b);
        int z = new_var();
        add_clause({-z, a, b});
        add_clause({-z, a, c});
        add_clause({-z, b, c});
        add_clause({z, -a, -b});
        add_clause({z, -a, -c});
        add_clause({z, -b, -c});
        return z;
    }

    void full_adder(int a, int b, int cin, int& sum, int& cout) {
        if (cin == const_false()) {
            sum = mk_xor(a, b);
            cout = mk_and(a, b);
            return;
        }
        int ab = mk_xor(a, b);
        sum = mk_xor(ab, cin);
        cout = mk_maj(a, b, cin);
    }

    std::vector<int> ripple_add(const std::vector<int>& a,
                                const std::vector<int>& b,
                                int cin,
                                int* out_cout = nullptr,
                                int bug_carry_bit = -1) {
        std::size_t w = a.size();
        std::vector<int> sum(w);
        int carry = cin;
        for (std::size_t i = 0; i < w; ++i) {
            int s = 0, c = 0;
            full_adder(a[i], b[i], carry, s, c);
            if (static_cast<int>(i) == bug_carry_bit) {
                c = -c;
            }
            sum[i] = s;
            carry = c;
        }
        if (out_cout) *out_cout = carry;
        return sum;
    }

    // Standard ripple-carry shift-add multiplier: sum_{i=0}^{w-1} (a * b[i]) << i
    std::vector<int> mul_shift_add(const std::vector<int>& a, const std::vector<int>& b) {
        std::size_t w = a.size();
        std::vector<int> acc(w, const_false());
        for (std::size_t i = 0; i < w; ++i) {
            std::vector<int> pp(w, const_false());
            for (std::size_t j = 0; j + i < w; ++j) {
                pp[j + i] = mk_and(a[j], b[i]);
            }
            if (i == 0) {
                acc = std::move(pp);
            } else {
                acc = ripple_add(acc, pp, const_false());
            }
        }
        return acc;
    }

    // Carry-Save Array (CSA) multiplier: compresses partial products in carry-save form
    // before a single final ripple-carry vector-merging adder.
    std::vector<int> mul_csa(const std::vector<int>& a, const std::vector<int>& b) {
        std::size_t w = a.size();
        if (w == 1) {
            return {mk_and(a[0], b[0])};
        }
        std::vector<int> sum_vec(w, const_false());
        std::vector<int> carry_vec(w, const_false());

        // Row 0 -> initial sum_vec
        for (std::size_t j = 0; j < w; ++j) {
            sum_vec[j] = mk_and(a[j], b[0]);
        }

        // Rows 1 .. w-1 compressed via Carry-Save Adders (3-to-2 compressors).
        for (std::size_t i = 1; i < w; ++i) {
            std::vector<int> next_sum(w, const_false());
            std::vector<int> next_carry(w, const_false());
            for (std::size_t col = 0; col < w; ++col) {
                int pp = (col >= i) ? mk_and(a[col - i], b[i]) : const_false();
                int s = 0, c = 0;
                full_adder(sum_vec[col], carry_vec[col], pp, s, c);
                next_sum[col] = s;
                if (col + 1 < w) {
                    next_carry[col + 1] = c;
                }
            }
            sum_vec = std::move(next_sum);
            carry_vec = std::move(next_carry);
        }

        // Final vector-merging adder.
        return ripple_add(sum_vec, carry_vec, const_false());
    }

    std::vector<int> compile_node(const BvContext& ctx, BvId id) {
        auto it = node_bits.find(id);
        if (it != node_bits.end()) {
            return it->second;
        }
        const auto& n = ctx.nodes()[static_cast<std::size_t>(id)];
        std::vector<int> bits;

        switch (n.op) {
            case BvOp::VAR: {
                bits.resize(static_cast<std::size_t>(n.width));
                for (int i = 0; i < n.width; ++i) {
                    bits[static_cast<std::size_t>(i)] = new_var();
                }
                break;
            }
            case BvOp::CONST: {
                bits.resize(static_cast<std::size_t>(n.width));
                for (int i = 0; i < n.width; ++i) {
                    bits[static_cast<std::size_t>(i)] = ((n.const_val >> i) & 1ULL) ? const_true() : const_false();
                }
                break;
            }
            case BvOp::NOT: {
                auto a = compile_node(ctx, n.a);
                bits.resize(a.size());
                for (std::size_t i = 0; i < a.size(); ++i) bits[i] = -a[i];
                break;
            }
            case BvOp::AND: {
                auto a = compile_node(ctx, n.a);
                auto b = compile_node(ctx, n.b);
                bits.resize(a.size());
                for (std::size_t i = 0; i < a.size(); ++i) bits[i] = mk_and(a[i], b[i]);
                break;
            }
            case BvOp::OR: {
                auto a = compile_node(ctx, n.a);
                auto b = compile_node(ctx, n.b);
                bits.resize(a.size());
                for (std::size_t i = 0; i < a.size(); ++i) bits[i] = mk_or(a[i], b[i]);
                break;
            }
            case BvOp::XOR: {
                auto a = compile_node(ctx, n.a);
                auto b = compile_node(ctx, n.b);
                bits.resize(a.size());
                for (std::size_t i = 0; i < a.size(); ++i) bits[i] = mk_xor(a[i], b[i]);
                break;
            }
            case BvOp::SHL: {
                auto a = compile_node(ctx, n.a);
                auto b = compile_node(ctx, n.b);
                std::size_t w = a.size();
                std::vector<int> cur = a;
                std::size_t stage = 0;
                for (std::size_t shift = 1; shift < w && stage < b.size(); shift <<= 1, ++stage) {
                    std::vector<int> next(w);
                    for (std::size_t i = 0; i < w; ++i) {
                        int shifted = (i >= shift) ? cur[i - shift] : const_false();
                        next[i] = mk_ite(b[stage], shifted, cur[i]);
                    }
                    cur = std::move(next);
                }
                // Any higher shift bits >= log2(w) zero out the result.
                int overflow = const_false();
                for (std::size_t k = stage; k < b.size(); ++k) {
                    overflow = mk_or(overflow, b[k]);
                }
                if (overflow != const_false()) {
                    for (std::size_t i = 0; i < w; ++i) {
                        cur[i] = mk_ite(overflow, const_false(), cur[i]);
                    }
                }
                bits = std::move(cur);
                break;
            }
            case BvOp::LSHR: {
                auto a = compile_node(ctx, n.a);
                auto b = compile_node(ctx, n.b);
                std::size_t w = a.size();
                std::vector<int> cur = a;
                std::size_t stage = 0;
                for (std::size_t shift = 1; shift < w && stage < b.size(); shift <<= 1, ++stage) {
                    std::vector<int> next(w);
                    for (std::size_t i = 0; i < w; ++i) {
                        int shifted = (i + shift < w) ? cur[i + shift] : const_false();
                        next[i] = mk_ite(b[stage], shifted, cur[i]);
                    }
                    cur = std::move(next);
                }
                int overflow = const_false();
                for (std::size_t k = stage; k < b.size(); ++k) {
                    overflow = mk_or(overflow, b[k]);
                }
                if (overflow != const_false()) {
                    for (std::size_t i = 0; i < w; ++i) {
                        cur[i] = mk_ite(overflow, const_false(), cur[i]);
                    }
                }
                bits = std::move(cur);
                break;
            }
            case BvOp::ASHR: {
                auto a = compile_node(ctx, n.a);
                auto b = compile_node(ctx, n.b);
                std::size_t w = a.size();
                int sign_bit = a.empty() ? const_false() : a.back();
                std::vector<int> cur = a;
                std::size_t stage = 0;
                for (std::size_t shift = 1; shift < w && stage < b.size(); shift <<= 1, ++stage) {
                    std::vector<int> next(w);
                    for (std::size_t i = 0; i < w; ++i) {
                        int shifted = (i + shift < w) ? cur[i + shift] : sign_bit;
                        next[i] = mk_ite(b[stage], shifted, cur[i]);
                    }
                    cur = std::move(next);
                }
                int overflow = const_false();
                for (std::size_t k = stage; k < b.size(); ++k) {
                    overflow = mk_or(overflow, b[k]);
                }
                if (overflow != const_false()) {
                    for (std::size_t i = 0; i < w; ++i) {
                        cur[i] = mk_ite(overflow, sign_bit, cur[i]);
                    }
                }
                bits = std::move(cur);
                break;
            }
            case BvOp::ADD: {
                auto a = compile_node(ctx, n.a);
                auto b = compile_node(ctx, n.b);
                bits = ripple_add(a, b, const_false());
                break;
            }
            case BvOp::SUB: {
                auto a = compile_node(ctx, n.a);
                auto b = compile_node(ctx, n.b);
                std::vector<int> nb(b.size());
                for (std::size_t i = 0; i < b.size(); ++i) nb[i] = -b[i];
                bits = ripple_add(a, nb, const_true());
                break;
            }
            case BvOp::ADD_BUGGY_CARRY: {
                auto a = compile_node(ctx, n.a);
                auto b = compile_node(ctx, n.b);
                bits = ripple_add(a, b, const_false(), nullptr, n.aux_param);
                break;
            }
            case BvOp::MUL: {
                auto a = compile_node(ctx, n.a);
                auto b = compile_node(ctx, n.b);
                bits = mul_shift_add(a, b);
                break;
            }
            case BvOp::MUL_CSA: {
                auto a = compile_node(ctx, n.a);
                auto b = compile_node(ctx, n.b);
                bits = mul_csa(a, b);
                break;
            }
            case BvOp::EQ: {
                auto a = compile_node(ctx, n.a);
                auto b = compile_node(ctx, n.b);
                int all_eq = const_true();
                for (std::size_t i = 0; i < a.size(); ++i) {
                    int bit_eq = -mk_xor(a[i], b[i]);
                    all_eq = mk_and(all_eq, bit_eq);
                }
                bits = {all_eq};
                break;
            }
            case BvOp::ULT: {
                auto a = compile_node(ctx, n.a);
                auto b = compile_node(ctx, n.b);
                std::vector<int> nb(b.size());
                for (std::size_t i = 0; i < b.size(); ++i) nb[i] = -b[i];
                int cout = 0;
                (void)ripple_add(a, nb, const_true(), &cout);
                bits = {-cout};
                break;
            }
            case BvOp::SLT: {
                auto a = compile_node(ctx, n.a);
                auto b = compile_node(ctx, n.b);
                // Flip MSB to convert two's complement order to unsigned order.
                a.back() = -a.back();
                b.back() = -b.back();
                std::vector<int> nb(b.size());
                for (std::size_t i = 0; i < b.size(); ++i) nb[i] = -b[i];
                int cout = 0;
                (void)ripple_add(a, nb, const_true(), &cout);
                bits = {-cout};
                break;
            }
            case BvOp::ITE: {
                auto c = compile_node(ctx, n.a);
                auto t = compile_node(ctx, n.b);
                auto e = compile_node(ctx, n.c);
                bits.resize(t.size());
                for (std::size_t i = 0; i < t.size(); ++i) {
                    bits[i] = mk_ite(c[0], t[i], e[i]);
                }
                break;
            }
        }

        node_bits[id] = bits;
        return bits;
    }

private:
    int const_true_ = 1;
};

} // namespace detail_bv

struct SmtResult {
    std::string name;
    oracle::SolveStatus status = oracle::SolveStatus::UNKNOWN;
    bool certified = false; // DRAT-verified if UNSAT; CNF+BV-eval verified if SAT
    int cnf_vars = 0;
    std::size_t cnf_clauses = 0;
    uint64_t conflicts = 0;
    uint64_t drat_steps = 0;
    uint64_t drat_deletions = 0;
    double solve_ms = 0.0;
    double verify_ms = 0.0;
    std::unordered_map<std::string, uint64_t> counterexample;
};

inline SmtResult solve_and_certify_bv(const std::string& name,
                                      const BvContext& ctx,
                                      double timeout_ms = 15000.0) {
    SmtResult out;
    out.name = name;

    detail_bv::BitBlaster bb;
    for (BvId a : ctx.assertions()) {
        auto bits = bb.compile_node(ctx, a);
        bb.add_clause({bits[0]});
    }

    out.cnf_vars = bb.cnf.num_vars;
    out.cnf_clauses = bb.cnf.clauses.size();

    solvers::SolverV4Config cfg;
    cfg.emit_drat_proof = true;
    auto res = solvers::solve_v4_cdcl_inproc(bb.cnf, cfg, timeout_ms);

    out.status = res.status;
    out.conflicts = res.conflicts;
    out.solve_ms = res.solve_ms;

    auto vstart = std::chrono::steady_clock::now();
    if (res.status == oracle::SolveStatus::UNSAT) {
        oracle::DratCheckStats stats;
        out.certified = oracle::verify_drat_proof(bb.cnf, res.drat_proof, &stats);
        out.drat_steps = stats.total_steps;
        out.drat_deletions = stats.deletions;
    } else if (res.status == oracle::SolveStatus::SAT) {
        bool cnf_ok = oracle::verify_sat_model(bb.cnf, res.model);
        for (BvId vid : ctx.var_ids()) {
            const auto& node = ctx.nodes()[static_cast<std::size_t>(vid)];
            auto it = bb.node_bits.find(vid);
            uint64_t val = 0;
            if (it != bb.node_bits.end()) {
                const auto& bits = it->second;
                for (std::size_t i = 0; i < bits.size(); ++i) {
                    int lit = bits[i];
                    int var = std::abs(lit);
                    int v = res.model[static_cast<std::size_t>(var)];
                    int bit_val = (lit > 0) ? v : (1 - v);
                    if (bit_val == 1) {
                        val |= (1ULL << i);
                    }
                }
            }
            out.counterexample[node.name] = val;
        }
        bool bv_ok = ctx.verify_bv_assignment(out.counterexample);
        out.certified = cnf_ok && bv_ok;
    }
    out.verify_ms = solvers::elapsed_ms(vstart);
    return out;
}

// ============================================================================
// Standard Hardware & Software Arithmetic Verification Theorems
// ============================================================================

inline SmtResult prove_adder_commutativity(int width) {
    BvContext ctx;
    auto a = ctx.mk_var("a", width);
    auto b = ctx.mk_var("b", width);
    ctx.assert_true(ctx.mk_neq(ctx.mk_add(a, b), ctx.mk_add(b, a)));
    return solve_and_certify_bv("Adder-Comm-" + std::to_string(width) + "bit", ctx);
}

inline SmtResult prove_adder_associativity(int width) {
    BvContext ctx;
    auto a = ctx.mk_var("a", width);
    auto b = ctx.mk_var("b", width);
    auto c = ctx.mk_var("c", width);
    auto lhs = ctx.mk_add(ctx.mk_add(a, b), c);
    auto rhs = ctx.mk_add(a, ctx.mk_add(b, c));
    ctx.assert_true(ctx.mk_neq(lhs, rhs));
    return solve_and_certify_bv("Adder-Assoc-" + std::to_string(width) + "bit", ctx);
}

inline SmtResult prove_multiplier_equivalence(int width) {
    BvContext ctx;
    auto x = ctx.mk_var("x", width);
    auto y = ctx.mk_var("y", width);
    auto m_shift = ctx.mk_mul(x, y);
    auto m_csa = ctx.mk_mul_csa(x, y);
    ctx.assert_true(ctx.mk_neq(m_shift, m_csa));
    return solve_and_certify_bv("Mul-CSA-vs-ShiftAdd-" + std::to_string(width) + "bit", ctx, 30000.0);
}

inline SmtResult check_buggy_alu_carry_flip(int width = 16, int bug_bit = 7) {
    BvContext ctx;
    auto a = ctx.mk_var("a", width);
    auto b = ctx.mk_var("b", width);
    auto ref_sum = ctx.mk_add(a, b);
    auto buggy_sum = ctx.mk_add_buggy_carry(a, b, bug_bit);
    ctx.assert_true(ctx.mk_neq(ref_sum, buggy_sum));
    return solve_and_certify_bv("Buggy-ALU-CarryFlip-" + std::to_string(width) + "bit", ctx);
}

inline SmtResult check_signed_overflow_bug(int width = 16) {
    BvContext ctx;
    auto a = ctx.mk_var("a", width);
    auto b = ctx.mk_var("b", width);
    auto zero = ctx.mk_const(0, width);
    auto sum = ctx.mk_add(a, b);
    auto cond = ctx.mk_and(ctx.mk_and(ctx.mk_sgt(a, zero), ctx.mk_sgt(b, zero)),
                           ctx.mk_slt(sum, zero));
    ctx.assert_true(cond);
    return solve_and_certify_bv("Signed-Overflow-Bug-" + std::to_string(width) + "bit", ctx);
}

inline SmtResult prove_saturating_adder_safety(int width = 16) {
    BvContext ctx;
    auto a = ctx.mk_var("a", width);
    auto b = ctx.mk_var("b", width);
    auto zero = ctx.mk_const(0, width);
    uint64_t smax_val = (1ULL << (width - 1)) - 1ULL;
    uint64_t smin_val = 1ULL << (width - 1);
    auto smax = ctx.mk_const(smax_val, width);
    auto smin = ctx.mk_const(smin_val, width);

    auto raw_sum = ctx.mk_add(a, b);
    auto pos_ovf = ctx.mk_and(ctx.mk_and(ctx.mk_sgt(a, zero), ctx.mk_sgt(b, zero)),
                              ctx.mk_slt(raw_sum, zero));
    auto neg_ovf = ctx.mk_and(ctx.mk_and(ctx.mk_slt(a, zero), ctx.mk_slt(b, zero)),
                              ctx.mk_sge(raw_sum, zero));
    auto sat_sum = ctx.mk_ite(pos_ovf, smax, ctx.mk_ite(neg_ovf, smin, raw_sum));

    // Assert safety violation: a > 0 && b > 0 && sat_add(a, b) < 0 (must be UNSAT!)
    auto bad = ctx.mk_and(ctx.mk_and(ctx.mk_sgt(a, zero), ctx.mk_sgt(b, zero)),
                          ctx.mk_slt(sat_sum, zero));
    ctx.assert_true(bad);
    return solve_and_certify_bv("Saturating-Adder-Safe-" + std::to_string(width) + "bit", ctx);
}

} // namespace northstar::smt

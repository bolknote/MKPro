#pragma once

#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace mkpro::core::detail {

// Value numbering for a straight-line slice with known stack entry/lift.
// Each arithmetic instruction creates a fresh node, even for equal operands:
// a proof may inspect its inputs but must not reassociate rounded operations.
// Callers supply control-flow edges and check the permitted memory effects.
class StackValueFlow {
public:
  using Value = std::size_t;
  using Lanes = std::array<Value, 4>;
  static constexpr Value x = 0, y = 1, z = 2, t = 3;
  static constexpr Value initial(int r) { return 4 + static_cast<Value>(r); }

  struct Operation {
    int opcode;
    Value left, right;
  };
  struct Access {
    int address, reg;
    Value value;
  };

  StackValueFlow() {
    for (std::size_t i = 0; i < homes_.size(); ++i)
      homes_[i] = initial(static_cast<int>(i));
  }

  const Lanes& lanes() const { return lanes_; }
  Value top() const { return lanes_.front(); }
  const auto& reads() const { return reads_; }
  const auto& writes() const { return writes_; }
  std::size_t operations() const { return nodes_.size(); }

  const Operation* definition(Value v) const {
    return v >= first_node && v - first_node < nodes_.size() ? &nodes_[v - first_node] : nullptr;
  }

  // This is a query about inputs, not an assertion of commutativity.
  bool has_operands(Value v, int opcode, Value left, Value right) const {
    const auto* op = definition(v);
    return op && op->opcode == opcode && op->left == left && op->right == right;
  }
  bool has_unordered_operands(Value v, int opcode, Value a, Value b) const {
    return has_operands(v, opcode, a, b) || has_operands(v, opcode, b, a);
  }

  static bool transport(int op) {
    return op == 0x54 || op == 0x14 || op == 0x0e;
  }

  // Summary of an independently proved signed-residue call. The return
  // creates a fresh X, preserves Y/Z and replicates the old Z into T.
  // Never infer that summary from a bare return in step().
  void residue_return() {
    lanes_[0] = make(0x52, top(), top());
    lanes_[3] = lanes_[2];
  }

  bool step(int pc, int op) {
    const auto [a, b, c, d] = lanes_;
    if (op == 0x54) return true;
    if (op == 0x14) {
      std::swap(lanes_[0], lanes_[1]);
    } else if (op == 0x0e) {
      lanes_ = {a, a, b, c};
    } else if (op >= 0x60 && op <= 0x6e) {
      const auto v = homes_[static_cast<std::size_t>(op & 15)];
      reads_.push_back({pc, op & 15, v});
      lanes_ = {v, a, b, c};
    } else if (op >= 0x40 && op <= 0x4e) {
      homes_[static_cast<std::size_t>(op & 15)] = a;
      writes_.push_back({pc, op & 15, a});
    } else if (op >= 0x10 && op <= 0x13) {
      lanes_ = {make(op, b, a), c, d, d};
    } else if (op == 0x15 || op == 0x34 || op == 0x35) {
      lanes_[0] = make(op, a, a);
    } else if (op == 0x36 || op == 0x37 || op == 0x38) {
      // Kmax, bitwise intersection and union leave Y below the result.
      // Keep operand order: in particular, do not assume mathematical max.
      lanes_[0] = make(op, b, a);
    } else {
      return false;
    }
    return true;
  }

private:
  static constexpr Value first_node = 4 + 15;
  Lanes lanes_{x, y, z, t};
  std::array<Value, 15> homes_{};
  std::vector<Operation> nodes_;
  std::vector<Access> reads_, writes_;

  Value make(int op, Value left, Value right) {
    nodes_.push_back({op, left, right});
    return first_node + nodes_.size() - 1;
  }
};

} // namespace mkpro::core::detail

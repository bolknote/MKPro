#pragma once

#include "mkpro/core/passes/cfg.hpp"

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <set>
#include <utility>
#include <vector>

namespace mkpro::core::passes {

using X2Values = std::vector<std::optional<X2ValueDataflowState>>;
using X2Registers = std::vector<std::optional<RegisterValueSet>>;

struct ExposureIndexes {
  std::map<std::string, int> labels;
  std::map<int, int> addresses;
  std::vector<int> returns;
};

struct LivenessInfo;
struct RegisterInterferenceGraph;
struct ContextualCopyIndex;

// Only pure facts of one immutable IR revision. Pass-local deletion sets,
// scheduling decisions and provisional answers inside a DFS never live here.
struct IrAnalysisFacts {
  std::shared_ptr<const ContextualCopyIndex> copy_index;
  std::shared_ptr<const LivenessInfo> default_liveness;
  std::shared_ptr<const RegisterInterferenceGraph> default_interference;
  std::array<std::shared_ptr<const X2Values>, 2> values;
  std::shared_ptr<const X2Registers> registers;
  std::optional<ExposureIndexes> exposure;
  std::map<std::tuple<int, int, std::optional<int>>, bool> stack_queries;
  std::map<std::tuple<int, std::optional<int>, std::optional<std::string>,
                      bool, bool, bool, bool>, bool> restore_queries;
  std::optional<CfgTargetIndexes> targets;
  std::map<std::tuple<bool, bool, bool, bool>, ControlFlowGraph> graphs;
  // A failure of helper selection depends only on the input, address
  // window and entry-repair mode, not on downstream selector sinking.
  std::set<std::pair<int, bool>> empty_hole_selections;
};

// The owner, not a caller-owned vector address, certifies immutability.
// A pass working on a speculative copy cannot use its parent's fast path.
class IrAnalysisScope {
 public:
  explicit IrAnalysisScope(std::vector<IrOp> ops)
      : ops_(std::move(ops)), parent_(active_) {
    active_ = this;
  }
  ~IrAnalysisScope() { active_ = parent_; }
  IrAnalysisScope(const IrAnalysisScope&) = delete;
  IrAnalysisScope& operator=(const IrAnalysisScope&) = delete;

  const std::vector<IrOp>& ops() const { return ops_; }
  void replace(std::vector<IrOp> next) {
    facts_.reset();
    ops_ = std::move(next);
  }
  std::vector<IrOp> release() {
    facts_.reset();
    return std::move(ops_);
  }

  static IrAnalysisFacts* current(const std::vector<IrOp>& ops);
  // Speculative IR has no revision owner: compare all ops and metadata.
  static std::shared_ptr<IrAnalysisFacts> for_input(const std::vector<IrOp>& ops);

 private:
  inline static thread_local IrAnalysisScope* active_ = nullptr;
  std::vector<IrOp> ops_;
  IrAnalysisScope* parent_;
  std::shared_ptr<IrAnalysisFacts> facts_;
};

std::shared_ptr<const LivenessInfo> shared_default_liveness(const std::vector<IrOp>& ops);
std::pair<std::shared_ptr<const LivenessInfo>, std::shared_ptr<const RegisterInterferenceGraph>>
shared_default_interference(const std::vector<IrOp>& ops);

std::shared_ptr<const X2Values> shared_x2_values(const std::vector<IrOp>& ops,
                                                X2ValueStatesOptions options);
std::shared_ptr<const X2Registers> shared_x2_registers(const std::vector<IrOp>& ops);

} // namespace mkpro::core::passes

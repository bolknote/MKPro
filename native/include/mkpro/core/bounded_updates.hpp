#pragma once

#include "mkpro/core/ast.hpp"
#include "mkpro/core/result.hpp"

#include "mkpro/core/flow_sensitive_call_domains.hpp"

#include <map>
#include <string>
#include <vector>

namespace mkpro::core {

struct BoundedUpdateOptions {
  bool sink_accumulators = false;
  const ScalarSiteDomains* input_sites = nullptr;

  // Only unobservable, uninitialized scalar formals with a unique owner.
  struct Argument {
    std::string slot;
    int calls;
    bool single_read = false;
  };
  std::map<std::string, Argument> private_arguments;
};

void fold_bounded_updates(V2Program& program, std::vector<OptimizationReport>& reports,
                          const BoundedUpdateOptions& options = {});

} // namespace mkpro::core

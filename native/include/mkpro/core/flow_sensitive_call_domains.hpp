#pragma once

#include "mkpro/core/ast.hpp"
#include "mkpro/core/helper_semantic_alias.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::core {

// A conservative, path-sensitive proof for the integral arguments delivered
// to direct rule invocations.  `valid` is false unless every syntactic call
// site for the rule is reachable from the program entry and every value seen
// at that site has a finite integral interval.
struct FlowSensitiveCallDomainProof {
  bool valid = false;
  int call_sites = 0;
  ExactIntegralDomain domain;
  // Every arithmetic step used to derive the call argument is exact in the
  // conservative eight-significant-digit MK-61 model.
  bool decimal_derivation_exact = false;
  // Relevant only when `domain` contains numeric zero. This distinguishes the
  // canonical +0 produced by proved arithmetic from an entered/refined -0.
  bool zero_canonical_positive = false;
};

std::map<std::string, FlowSensitiveCallDomainProof>
prove_flow_sensitive_call_domains(const V2Program& program,
                                  const std::set<std::string>& rule_names);

// Describes one family of expression-call sites whose value argument should
// be proved. Multiple targets may share a proof key, allowing aliases to
// contribute to one all-sites certificate. An optional literal discriminator
// keeps differently specialized calls independent; a missing discriminator
// may represent a language-level default.
struct FlowSensitiveExpressionCallTarget {
  std::string proof_key;
  std::string callee;
  std::size_t argument_index = 0;
  std::optional<std::size_t> literal_argument_index;
  std::optional<std::int64_t> literal_argument_value;
  bool accept_missing_literal_argument = false;
  std::optional<std::string> argument_name;
};

std::map<std::string, FlowSensitiveCallDomainProof>
prove_flow_sensitive_expression_call_domains(
    const V2Program& program,
    const std::vector<FlowSensitiveExpressionCallTarget>& targets);

// The value-lowering client has validated each function summary against
// every path through a side-effect-free tree of literal returns.
std::map<std::string, FlowSensitiveCallDomainProof>
prove_finite_expression_domains(
    const V2Program& program, const std::vector<FlowSensitiveExpressionCallTarget>& targets,
    const std::map<std::string, ExactIntegralDomain>& pure_results);

using FrameFieldDomains = std::map<std::pair<std::string, std::string>, std::pair<int, int>>;


// Valid until the next AST mutation. Keys are statement identities, not line
// numbers: several statements and even several calls can share a source line.
struct ScalarSiteBounds {
  std::map<std::string, ExactIntegralDomain> integers;
  std::map<std::string, ExactIntegralDomain> nonnegative_truncations;
};
using ScalarSiteDomains = std::map<const V2Statement*, ScalarSiteBounds>;
ScalarSiteDomains prove_scalar_site_domains(
    const V2Program& program, const std::map<std::string, ExactIntegralDomain>& pure_results = {});

struct FiniteReturnPlan {
  int synthesized = 0;
  ScalarSiteDomains input_sites;
};

int fold_finite_return_tables(V2Program& program, bool frames, FrameFieldDomains& fields,
                              FiniteReturnPlan* alternatives = nullptr);

} // namespace mkpro::core

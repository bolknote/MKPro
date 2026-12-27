#pragma once

#include "mkpro/core/detail/post_layout_proof_cache.hpp"
#include "mkpro/core/post_layout_numeric_ranges.hpp"

#include <functional>

namespace mkpro::core::detail {

enum class NumericDemand { Scalar, Stack, Bank, Bounded };

// Borrow only for lookup. A producer takes an owning snapshot on a miss.
struct NumericProofQuery {
  NumericDemand demand;
  const std::vector<MachineItem>& items;
  const AuthoritativePostLayoutControlFlow& flow;
  const std::vector<bool>& lift;
  const std::vector<std::size_t>& queries;
  const std::vector<PreloadReport>* preloads;
  std::size_t maximum_work;
  NumericRangeInputPolicy policy;
};

std::shared_ptr<const PostLayoutNumericRangeProof> shared_numeric_proof(
    PostLayoutProofCache& owner, const NumericProofQuery& query,
    const std::function<PostLayoutNumericRangeProof()>& compute);

} // namespace mkpro::core::detail

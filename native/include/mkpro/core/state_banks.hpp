#pragma once

#include "mkpro/core/ast.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mkpro::core {

std::optional<std::vector<std::string>> indexed_initializer_list_values(std::string_view initial,
                                                                        int expected);

struct AffineIndexIdentifierOffset {
  std::string name;
  int offset = 0;
  bool integer_part = false;
};

std::string bank_member_key(const std::string& base, const std::optional<std::string>& field);
std::string bank_selector_variable_name(const std::string& base,
                                        const std::optional<std::string>& field);
std::string state_bank_key(const V2StateField& field);
std::string state_bank_element_name(const V2StateField& field, int index);
std::string state_bank_storage_prefix(const V2StateField& field);
std::optional<std::string> indexed_setup_storage_name(const Expression& expression);
std::optional<int> numeric_index_value(const Expression& expression);
std::optional<AffineIndexIdentifierOffset> affine_index_identifier_offset(
    const Expression& expression);

}  // namespace mkpro::core

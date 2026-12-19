#pragma once

#include "mkpro/compiler.hpp"

#include <filesystem>

namespace mkpro::tests {

// Fixture metadata only. The compiler must not infer the keyboard contract
// from a source path or from its contents.
inline CompileOptions example_options(const std::filesystem::path& file, CompileOptions options = {}) {
  if (file.stem() == "tic-tac-toe-4x4") {
    options.ordinary_decimal_keyboard_input = true;
    options.budget = 105;
  }
  return options;
}

} // namespace mkpro::tests

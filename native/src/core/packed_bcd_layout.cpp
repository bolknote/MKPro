#include "mkpro/core/packed_bcd_popcount.hpp"

#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/post_layout_control_flow.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <sstream>
#include <string_view>

namespace mkpro::core {

std::optional<std::string> integer_quotient_multiplier(int minimum, int maximum, int divisor,
                                                       int address) {
  if (minimum < 0 || maximum < minimum || maximum > 99 || divisor < 10 || divisor > 99 ||
      address < 0 || address > 99)
    return std::nullopt;
  // Search eight-digit mantissas at order -2. For each n in the proved
  // domain require q <= n*m/scale < q+1, q = floor(n/divisor). Keep the
  // exact product strictly inside the bin, even with one unit of error at
  // the least significant digit of an eight-digit product below ten.
  constexpr std::int64_t scale = 1000000000;
  constexpr std::int64_t margin = 2 * (scale / 10000000);
  std::int64_t low = 10000000, high = 99999999;
  for (int n = std::max(1, minimum); n <= maximum; ++n) {
    const auto base = (n / divisor) * scale;
    low = std::max(low, (base + margin + n - 1) / n);
    high = std::min(high, (base + scale - margin) / n);
  }
  // Intersect that interval with m == address (mod 100).
  const auto first = (low - address + 99) / 100;
  const auto last = (high - address) / 100;
  if (first > last)
    return std::nullopt;
  const auto mantissa = ((first + last) / 2) * 100 + address;
  const auto digits = std::to_string(mantissa);
  return digits.substr(0, 1) + "." + digits.substr(1) + "E-2";
}

namespace {

using Items = std::vector<MachineItem>;

bool has_role(const MachineItem& item, std::string_view role) {
  return std::ranges::find(item.roles, role) != item.roles.end();
}

struct Quotient {
  int minimum, maximum, divisor;
  std::size_t first;
  std::optional<int> preload;
};

std::optional<Quotient> quotient_at(const Items& items, std::size_t index) {
  if (index < 3 || index + 1 >= items.size())
    return std::nullopt;
  const auto& divide = items[index];
  if (divide.opcode != 0x13 || items[index + 1].opcode != 0x34)
    return std::nullopt;
  for (const auto& role : divide.roles) {
    if (!role.starts_with(kPackedThresholdRole))
      continue;
    std::istringstream input(role.substr(std::string_view(kPackedThresholdRole).size()));
    Quotient range{};
    char a, b;
    if (!(input >> range.minimum >> a >> range.maximum >> b >> range.divisor) || !input.eof() ||
        a != ',' || b != ',' || range.divisor < 10 || range.divisor > 99)
      return std::nullopt;
    const int operand = items[index - 1].opcode;
    if (operand >= 0x67 && operand <= 0x6e) {
      range.first = index - 1;
      range.preload = operand - 0x60;
    } else if (items[index - 2].opcode == range.divisor / 10 && operand == range.divisor % 10 &&
               items[index - 3].opcode > 0x0c) {
      range.first = index - 2;
    } else {
      return std::nullopt;
    }
    for (auto i = range.first; i <= index + 1; ++i)
      if (items[i].kind != MachineItemKind::Op || items[i].manual_interaction)
        return std::nullopt;
    return range;
  }
  return std::nullopt;
}

MachineItem instruction(int code, const std::string& comment) {
  auto item = MachineItem::op(code, opcode_by_code(code).name);
  item.comment = comment;
  return item;
}

// A continuous resume admits the entered value directly in X. Only transfer
// the anchor across a store if the very next command closes digit entry and
// a direct overwrite kills the destination in the same straight-line block.
bool forward_entered_value(Items& items) {
  for (std::size_t i = 0; i + 1 < items.size(); ++i) {
    const auto& store = items[i];
    auto& next = items[i + 1];
    if (!store.manual_interaction ||
        store.manual_interaction->kind != ManualInteractionAnchorKind::ContinuousResume ||
        store.opcode < 0x40 || store.opcode > 0x4e || next.opcode < 0x60 || next.opcode > 0x6e ||
        next.manual_interaction)
      continue;
    for (auto j = i + 1; j < items.size(); ++j) {
      const auto& item = items[j];
      if (item.kind != MachineItemKind::Op || item.manual_interaction)
        break;
      const int op = item.opcode;
      if (op == store.opcode) {
        next.manual_interaction = store.manual_interaction;
        items.erase(items.begin() + static_cast<std::ptrdiff_t>(i));
        return true;
      }
      if (op == store.opcode + 0x20 || !((op >= 0x60 && op <= 0x6e) || (op >= 0x40 && op <= 0x4e) ||
                                         (op >= 0x10 && op <= 0x12) || (op >= 0x37 && op <= 0x39)))
        break;
    }
  }
  return false;
}

// Only symbolic, ordinary entries can follow an erasure/insertion here. The
// original compiler decisions for existing selectors must remain valid.
bool relocatable(const Items& items) {
  for (const auto& item : items) {
    if (item.raw || item.compiler_scheduled || item.formal_opcode ||
        item.indirect_flow_formal_targets || item.borrowed_entry_phase_selector ||
        has_role(item, "exec"))
      return false;
    if (item.kind == MachineItemKind::Address && !std::holds_alternative<std::string>(item.target))
      return false;
    if (item.indirect_flow_targets &&
        (item.indirect_flow_targets->size() != 1 ||
         !std::holds_alternative<std::string>(item.indirect_flow_targets->front())))
      return false;
  }
  return true;
}

std::map<std::string, int> labels(const Items& items) {
  std::map<std::string, int> result;
  int address = 0;
  for (const auto& item : items) {
    if (item.kind == MachineItemKind::Label)
      result.emplace(item.name, address);
    else
      ++address;
  }
  return result;
}

bool replaceable_literal(const PreloadReport& word) {
  return !word.setup_expression && !word.setup_target_name && !word.setup_expression_text &&
         !word.counts_against_program && !word.transposed_setup_home &&
         !word.retunable_natural_fractional_prefix && word.setup_input_values.empty();
}

// Check every observation of the proposed literal. An indexed register
// alias counts as a use even if the command has a different selector.
bool private_word(const CompileResult& program, const PreloadReport& word,
                  std::optional<std::size_t> recall, const std::string& call_label) {
  if (!replaceable_literal(word) || !is_stable_indirect_selector(word.register_name) ||
      std::ranges::count(program.preloads, word.register_name, &PreloadReport::register_name) != 1)
    return false;
  for (const auto& [name, reg] : program.registers)
    if (reg == word.register_name)
      return false;
  const int reg = register_index(word.register_name);
  for (std::size_t i = 0; i < program.items.size(); ++i) {
    const auto& item = program.items[i];
    if (item.kind != MachineItemKind::Op)
      continue;
    if (item.indirect_memory_targets && std::ranges::find(*item.indirect_memory_targets, reg) !=
                                            item.indirect_memory_targets->end())
      return false;
    if (item.opcode == 0x40 + reg || (item.opcode == 0x60 + reg && i != recall))
      return false;
    if (item.opcode >= 0x70 && (item.opcode & 15) == reg &&
        (call_label.empty() || item.opcode != 0xa0 + reg || !item.indirect_flow_targets ||
         item.indirect_flow_targets->front() != IrTarget{call_label}))
      return false;
  }
  return true;
}

bool valid_target(const PreloadReport& word, int address, bool data) {
  const auto decoded =
      evaluate_indirect_address(word.register_name, word.value, IndirectOperationKind::Flow);
  return decoded && decoded->actual_flow_target == address &&
         (data ? indirect_writeback_preserves_literal_word(*decoded, word.value)
               : indirect_writeback_preserves_literal_value(*decoded, word.value));
}

void make_call(MachineItem& call, int reg, const std::string& label) {
  call.opcode = 0xa0 + reg;
  call.mnemonic = opcode_by_code(call.opcode).name;
  call.indirect_flow_targets = std::vector<IrTarget>{label};
  call.comment = "packed BCD helper call";
}

std::optional<std::size_t> unique_role(const Items& items, std::string_view role) {
  std::optional<std::size_t> position;
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (!has_role(items[i], role))
      continue;
    if (position || items[i].kind != MachineItemKind::Op || items[i].manual_interaction)
      return std::nullopt;
    position = i;
  }
  return position;
}

// For one decimal lane the split helper clears the low bit, restores the
// logical anchor and halves the word. Prove a single counter seed for every
// admitted lane, including zero, before reusing the final shifted word.
bool shift_seeds_countdown(int shifts, int count) {
  if (shifts < 1 || shifts > kPackedBcdLaneBits)
    return false;
  constexpr int anchor = 1 << kPackedBcdLaneBits;
  for (int digit = 0; digit < anchor; ++digit) {
    int tenths = anchor * 10 + digit;
    for (int i = 0; i < shifts; ++i)
      tenths = (anchor * 10 + ((tenths % 10) & ~1)) / 2;
    if (tenths != (count + 1) * 10)
      return false;
  }
  return count > 0;
}

PreloadReport* preload(PackedBcdLayout& plan, int reg) {
  PreloadReport* found = nullptr;
  for (auto& word : plan.preloads) {
    if (register_index(word.register_name) != reg)
      continue;
    if (found || !replaceable_literal(word))
      return nullptr;
    found = &word;
  }
  return found;
}

// Tie the lifetime of a consumed packed digit to the counted-loop register.
// The descending loop then counts directly in its stable bank selector.
// The last shift supplies count+1, so FL both seeds the next iteration and
// takes the outer edge. Move the zero resets to that edge's destination.
std::optional<int> rotate_counters(PackedBcdLayout& plan, int mask_reg, const std::string& split,
                                   const std::string& callee) {
  auto& ops = plan.items;
  const auto head = unique_role(ops, kPackedHornerSeed);
  const auto digit = unique_role(ops, kPackedDigitStore);
  const auto seed = unique_role(ops, kPackedCountSeed);
  const auto tail = unique_role(ops, kPackedResetEdge);
  const auto fold = unique_role(ops, kPackedFoldEdge);
  if (!head || !digit || !seed || !tail || !fold || *head < 1 ||
      !(*head < *fold && *fold < *digit && *digit + 1 < *seed && *seed + 5 < *tail) ||
      ops[*head].opcode != 0x40 || ops[*seed].opcode != 0x40 || ops[*digit].opcode < 0x47 ||
      ops[*digit].opcode > 0x4e || ops[*tail].opcode < 0x87 || ops[*tail].opcode > 0x8e ||
      !ops[*tail].indirect_flow_targets)
    return std::nullopt;
  const bool direct_fold = ops[*fold].opcode == 0x5e;
  if (direct_fold ? ops[*fold + 1].kind != MachineItemKind::Address
                  : (!ops[*fold].indirect_flow_targets || ops[*fold].opcode < 0xe7 ||
                     ops[*fold].opcode > 0xee))
    return std::nullopt;
  const auto& entry = ops[*tail].indirect_flow_targets->front();
  const auto& fold_target =
      direct_fold ? ops[*fold + 1].target : ops[*fold].indirect_flow_targets->front();
  const auto original = labels(ops);
  const auto helper = [&](const std::string& label) {
    return std::any_of(ops.begin() + static_cast<std::ptrdiff_t>(*tail + 1), ops.end(),
                       [&](const auto& item) {
                         return item.kind == MachineItemKind::Label && item.name == label &&
                                item.procedure_boundary == "start";
                       });
  };
  if (!original.contains(std::get<std::string>(entry)) ||
      !original.contains(std::get<std::string>(fold_target)) || !helper(split) || !helper(callee) ||
      original.at(std::get<std::string>(entry)) != 0 ||
      !std::all_of(ops.begin(), ops.begin() + static_cast<std::ptrdiff_t>(*head - 1),
                   [](const auto& item) { return item.kind == MachineItemKind::Label; }))
    return std::nullopt;
  const int count = ops[*head - 1].opcode;
  const int shifts = ops[*seed - 1].opcode;
  const int work = ops[*digit].opcode - 0x40;
  if (!shift_seeds_countdown(shifts, count) || ops[*head - 1].kind != MachineItemKind::Op ||
      ops[*seed - 1].kind != MachineItemKind::Op || ops[*seed - 2].opcode <= 0x0c ||
      ops[*seed + 1].kind != MachineItemKind::Label || ops[*seed + 2].opcode != 0x60 ||
      ops[*seed + 3].opcode < 0x47 || ops[*seed + 3].opcode > 0x4e ||
      ops[*tail - 3].kind != MachineItemKind::Op || ops[*tail - 3].opcode != 0 ||
      ops[*head + 2].opcode < 0xd4 || ops[*head + 2].opcode > 0xd6 ||
      ops[*tail - 2].opcode != ops[*head + 2].opcode - 0x90 ||
      ops[*tail - 2].opcode != ops[*digit + 1].opcode ||
      ops[*tail - 1].opcode != ops[*tail].opcode - 0x40)
    return std::nullopt;
  const int bank = ops[*seed + 3].opcode - 0x40;
  const auto& loop = ops[*seed + 1].name;
  std::optional<std::size_t> shifted, end, counted;
  // The counted regions are single-entry. A second edge, an alias of
  // either home, or any other read of a shifted value invalidates the tie.
  for (std::size_t i = 0; i < ops.size(); ++i) {
    const auto& op = ops[i];
    if (op.kind == MachineItemKind::Label)
      continue;
    if (op.kind == MachineItemKind::Address) {
      if (direct_fold && i == *fold + 1)
        continue;
      if (i == 0 || ops[i - 1].opcode != 0x5d)
        return std::nullopt;
      continue;
    }
    if (op.manual_interaction &&
        (i <= *head || i >= *digit ||
         op.manual_interaction->kind == ManualInteractionAnchorKind::SingleStepCommand))
      return std::nullopt;
    const int code = op.opcode;
    if ((code == 0x50 && (i <= *head || i >= *digit)) || (code == 0x52 && i < *tail))
      return std::nullopt;
    if (code == 0x5d) {
      if (i + 1 >= ops.size() || ops[i + 1].kind != MachineItemKind::Address)
        return std::nullopt;
      if (i > *head && i < *digit && !counted && *head + 1 < ops.size() &&
          ops[*head + 1].kind == MachineItemKind::Label &&
          ops[i + 1].target == IrTarget{ops[*head + 1].name})
        counted = i;
      else if (i > *seed + 3 && i + 1 < *tail - 3 && !end && ops[i + 1].target == IrTarget{loop})
        end = i;
      else
        return std::nullopt;
    }
    if (op.indirect_flow_targets && i != *tail && i != *fold) {
      const auto& label = op.indirect_flow_targets->front();
      if ((code & 0xf0) != 0xa0 || (label != IrTarget{split} && label != IrTarget{callee}))
        return std::nullopt;
    }
    if (op.indirect_memory_targets)
      for (int target : *op.indirect_memory_targets)
        if (target == work || target == 0 || target == bank)
          return std::nullopt;
    if (code >= 0x70 && (code & 15) == bank &&
        (i <= *seed + 3 || end || (code != 0xd0 + bank && code != 0xb0 + bank)))
      return std::nullopt;
    if (code >= 0x70 && ((code & 15) == work || (code & 15) == 0))
      return std::nullopt;
    if ((code == 0x40 || code == 0x60) && i != *head && i != *seed && i != *seed + 2)
      return std::nullopt;
    if ((code == 0x40 + bank || code == 0x60 + bank) && i != *seed + 3)
      return std::nullopt;
    if (code == 0x40 + work && i != *digit) {
      if (shifted || i <= *seed + 5 || !has_role(op, kPackedShiftStore) ||
          ops[i - 2].opcode != 0x60 + work || !ops[i - 1].indirect_flow_targets ||
          ops[i - 1].indirect_flow_targets->front() != IrTarget{split})
        return std::nullopt;
      shifted = i;
    }
  }
  if (!shifted || !counted || !end || *shifted >= *end || *fold >= *counted ||
      ops[*seed + 4].opcode != 0xd0 + bank || ops[*end - 1].opcode != 0xb0 + bank)
    return std::nullopt;
  for (std::size_t i = 0; i < ops.size(); ++i)
    if (ops[i].opcode == 0x60 + work && i != *shifted - 2)
      return std::nullopt;
  auto* counter = preload(plan, 0);
  auto* released = preload(plan, work);
  auto* mask = preload(plan, mask_reg);
  if (!counter || !released || !mask || work == bank || work == mask_reg || released->value != "0")
    return std::nullopt;

  Items rotated;
  for (std::size_t i = 0; i < ops.size(); ++i) {
    if (i == *head - 1) {
      rotated.insert(rotated.end(), ops.begin() + static_cast<std::ptrdiff_t>(*tail - 3),
                     ops.begin() + static_cast<std::ptrdiff_t>(*tail));
      ++i;
    } else if (i == *seed) {
      // Initial X is the trip count. Subsequent visits carry the decremented
      // selector in X, so the same store serves both paths.
      rotated.push_back(ops[*seed + 1]);
      rotated.push_back(ops[*seed + 3]);
      i += 3;
    } else if (i == *end) {
      rotated.push_back(instruction(0x60 + bank, "recall descending bank selector"));
      rotated.push_back(instruction(1, "unit stride"));
      rotated.push_back(instruction(0x11, "decrement bank selector"));
      rotated.push_back(instruction(0x5e, "repeat while selector is nonzero"));
    } else if (i == *tail - 3) {
      rotated.push_back(instruction(0x5d, "seed next countdown from exhausted digit"));
      rotated.push_back(MachineItem::address(entry));
      i = *tail;
    } else if (i == *digit || i == *shifted || i == *shifted - 2) {
      rotated.push_back(instruction(ops[i].opcode - work, "packed digit in idle counter"));
    } else if (i == *fold) {
      auto branch = instruction(0xe0 + mask_reg, "horizontal fold through low-plane mask");
      branch.indirect_flow_targets = std::vector<IrTarget>{fold_target};
      rotated.push_back(std::move(branch));
      if (direct_fold)
        ++i;
    } else {
      rotated.push_back(ops[i]);
    }
  }
  // An eight-digit integer is invariant under stable indirect writeback.
  // K AND ignores the leading digit, and observes all seven other ones.
  auto combined = *mask;
  combined.value = std::string(kPackedBcdPayloadDigits + 1, '1');
  if (!valid_target(combined, labels(rotated).at(std::get<std::string>(fold_target)), true))
    return std::nullopt;
  mask->value = combined.value;
  counter->value = std::to_string(count);
  plan.share = RegisterShare{released->register_name, counter->register_name};
  plan.optimizations.push_back(
      {"packed-bcd-countdown-reuse", "Reused the exhausted digit to start the next countdown and "
                                     "the low mask to address the fold."});
  ops = std::move(rotated);
  return work;
}

// The divisor may be a two-digit literal or a dedicated preload. In the
// former case, reuse a call selector. In the latter, make the divisor
// preload serve as the selector and shorten the direct calls. A second
// repeated call may profit from the released digit or mask register.
std::optional<PackedBcdLayout> place_helpers(const CompileResult& program, std::size_t divide,
                                             Quotient range, std::size_t mask, std::size_t carrier,
                                             const std::string& split,
                                             const std::optional<std::string>& callee) {
  PackedBcdLayout plan{.preloads = program.preloads};
  auto& factor = plan.preloads[carrier];
  const int factor_reg = register_index(factor.register_name);
  const int mask_reg = program.items[mask].opcode - 0x60;
  auto* selector = preload(plan, mask_reg);
  if (callee && (!selector || selector->value != packed_bcd_plane_mask() ||
                 selector->lowered_data_value != selector->value ||
                 !private_word(program, *selector, mask, "")))
    return std::nullopt;
  if (range.preload) {
    if (factor_reg != *range.preload || factor.value != std::to_string(range.divisor) ||
        factor.lowered_data_value != factor.value ||
        !private_word(program, factor, range.first, ""))
      return std::nullopt;
  } else if (factor.lowered_data_value || !private_word(program, factor, std::nullopt, split)) {
    return std::nullopt;
  }
  const auto original = labels(program.items);
  for (std::size_t i = 0; i < program.items.size(); ++i) {
    const auto& item = program.items[i];
    if (i == range.first) {
      plan.items.push_back(instruction(0x60 + factor_reg, "packed threshold multiplier"));
      plan.items.push_back(instruction(0x12, "scale bounded integer before truncation"));
      i = divide;
    } else if (item.kind == MachineItemKind::Op && item.opcode == 0x53 &&
               i + 1 < program.items.size() &&
               program.items[i + 1].kind == MachineItemKind::Address &&
               (program.items[i + 1].target == IrTarget{split} ||
                (callee && program.items[i + 1].target == IrTarget{*callee}))) {
      if (item.manual_interaction || program.items[i + 1].manual_interaction)
        return std::nullopt;
      plan.items.push_back(item);
      const auto& label = std::get<std::string>(program.items[i + 1].target);
      make_call(plan.items.back(), label == split ? factor_reg : mask_reg, label);
      ++i;
    } else {
      plan.items.push_back(item);
      if (item.kind == MachineItemKind::Op && item.opcode == 0xa0 + factor_reg)
        make_call(plan.items.back(), factor_reg, split);
    }
  }
  if (forward_entered_value(plan.items))
    plan.optimizations.push_back(
        {"continuous-input-forwarding",
         "Kept entered X live up to a direct overwrite and moved the continuous resume."});
  const auto released = callee ? rotate_counters(plan, mask_reg, split, *callee) : std::nullopt;
  if (released) {
    selector = preload(plan, *released);
    for (auto& item : plan.items) {
      if (item.opcode == 0xa0 + mask_reg)
        make_call(item, *released, *callee);
      if (has_role(item, kPackedLowMaskRole))
        item.comment = "low-plane mask and fold address";
    }
  } else if (callee) {
    const auto plane = unique_role(plan.items, kPackedLowMaskRole);
    if (!plane)
      return std::nullopt;
    plan.items[*plane] = instruction(9, "construct low bit plane");
    plan.items.insert(plan.items.begin() + static_cast<std::ptrdiff_t>(*plane + 1),
                      instruction(0x23, "F 1/x repeated-one mask"));
  }
  const auto placed = labels(plan.items);
  if (!placed.contains(split))
    return std::nullopt;
  if (callee) {
    if (!selector || !placed.contains(*callee) || placed.at(*callee) > 99)
      return std::nullopt;
    selector->value = std::to_string(placed.at(*callee));
    if (!valid_target(*selector, placed.at(*callee), false))
      return std::nullopt;
  }
  for (const auto& item : plan.items) {
    if (!item.indirect_flow_targets)
      continue;
    const auto& name = std::get<std::string>(item.indirect_flow_targets->front());
    if (!placed.contains(name) || !original.contains(name))
      return std::nullopt;
    if (item.opcode != 0xa0 + factor_reg &&
        !(callee && item.opcode == 0xa0 + register_index(selector->register_name)) &&
        !(released && item.opcode == 0xe0 + mask_reg) && placed.at(name) != original.at(name))
      return std::nullopt;
  }
  const auto multiplier =
      integer_quotient_multiplier(range.minimum, range.maximum, range.divisor, placed.at(split));
  if (!multiplier)
    return std::nullopt;
  factor.value = *multiplier;
  if (!valid_target(factor, placed.at(split), true) || plan.items.size() >= program.items.size() ||
      !build_post_layout_control_flow(plan.items, {.empty_return_target = 1}).proved)
    return std::nullopt;
  plan.saved = program.items.size() - plan.items.size();
  plan.optimizations.push_back({"bounded-quotient-selector",
                                "Replaced division by " + std::to_string(range.divisor) + " on " +
                                    std::to_string(range.minimum) + ".." +
                                    std::to_string(range.maximum) + " with multiplication by " +
                                    *multiplier + " in R" + factor.register_name +
                                    ", also addressing " + std::to_string(placed.at(split)) + "."});
  if (callee && !released)
    plan.optimizations.push_back(
        {"packed-bcd-reciprocal-one-mask", "Synthesized the low plane with 9, F 1/x."});
  if (callee)
    plan.optimizations.push_back(
        {"packed-bcd-shared-calls",
         "Reused R" + selector->register_name + " for calls to " + selector->value + "."});
  return plan;
}

} // namespace

std::optional<PackedBcdLayout> compact_packed_bcd_layout(const CompileResult& program) {
  const auto& items = program.items;
  const auto mask = unique_role(items, kPackedLowMaskRole);
  if (!mask || !*mask || *mask + 1 >= items.size() ||
      items[*mask - 1].kind != MachineItemKind::Label || items[*mask].opcode < 0x67 ||
      items[*mask].opcode > 0x6e || items[*mask + 1].opcode != 0x37 ||
      !program.manual_setup_inputs.empty() ||
      std::ranges::any_of(program.preloads,
                          [](const auto& word) {
                            return word.setup_expression || word.setup_expression_text ||
                                   !word.setup_input_values.empty();
                          }) ||
      !relocatable(items) || !build_post_layout_control_flow(items).proved)
    return std::nullopt;
  const auto& split = items[*mask - 1].name;
  std::map<std::string, int> calls;
  std::map<int, std::string> selectors;
  for (std::size_t i = 0; i < items.size(); ++i) {
    const auto& item = items[i];
    if (item.kind != MachineItemKind::Op)
      continue;
    if (item.opcode == 0x53 && i + 1 < items.size() &&
        items[i + 1].kind == MachineItemKind::Address)
      ++calls[std::get<std::string>(items[i + 1].target)];
    if (item.opcode >= 0xa7 && item.opcode <= 0xae && item.indirect_flow_targets)
      selectors[item.opcode - 0xa0] = std::get<std::string>(item.indirect_flow_targets->front());
  }
  std::optional<PackedBcdLayout> best;
  for (std::size_t i = 0; i < items.size(); ++i) {
    const auto range = quotient_at(items, i);
    if (!range)
      continue;
    for (std::size_t j = 0; j < program.preloads.size(); ++j) {
      const auto reg = register_index(program.preloads[j].register_name);
      if (range->preload ? *range->preload != reg || !calls.contains(split)
                         : !selectors.contains(reg) || selectors.at(reg) != split)
        continue;
      auto consider = [&](const std::optional<std::string>& callee) {
        auto proposal = place_helpers(program, i, *range, *mask, j, split, callee);
        if (proposal && (!best || proposal->saved > best->saved))
          best = std::move(proposal);
      };
      consider(std::nullopt);
      for (const auto& [label, count] : calls) {
        if (label != split && count >= 2)
          consider(label);
      }
    }
  }
  return best;
}

} // namespace mkpro::core

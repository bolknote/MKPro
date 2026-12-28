#include "mkpro/core/emit/lowering/display.hpp"

#include "mkpro/core/emit/lowering_helpers.hpp"
#include "mkpro/core/integer_bounds.hpp"
#include "mkpro/core/machine_profile.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/core/rule_cfg.hpp"
#include "mkpro/core/state_banks.hpp"
#include "mkpro/core/v2_const.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace mkpro::core::emit {

namespace {

bool source_has_width(const DisplayItem& item, std::optional<int> width) {
  return item.kind == "source" && item.width == width;
}

std::string trim_ascii(std::string value) {
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())) != 0)
    value.erase(value.begin());
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())) != 0)
    value.pop_back();
  return value;
}

// The first VP in a first-cell splice already opens exponent entry. Issuing
// another VP reinitializes an all-zero restored mantissa to one. Keep entry
// and exponent digits separate; this is not a general VP/VP peephole rule.
void emit_open_display_exponent_digits(MachineEmitter& emitter, int exponent,
                                       int source_line, const std::string& comment) {
  for (char ch : std::to_string(exponent))
    emitter.emit_op(ch - '0', std::string(1, ch), comment, source_line);
}

int decimal_power10(int exponent) {
  int value = 1;
  for (int index = 0; index < exponent; ++index)
    value *= 10;
  return value;
}

std::optional<std::pair<int, int>> decimal_display_field_bounds(const LoweringContext& context,
                                                                const std::string& name) {
  const auto field_it = context.state_fields.find(name);
  if (field_it == context.state_fields.end())
    return std::nullopt;
  const V2StateField& field = *field_it->second;
  if (field.min.has_value() && field.max.has_value())
    return std::pair<int, int>{*field.min, *field.max};
  return coord_field_bounds(context, field);
}

struct FrameBinding {
  const std::string& field;
  int value;
};

// A bounded set, rather than just an interval, preserves holes in selectors
// such as k * (1 - sign(x)). With a binding we require an exact,
// side-effect-free result rather than just a conservative set.
std::optional<std::set<int>> frame_integer_values(const LoweringContext& context,
                                                  const Expression& expression,
                                                  unsigned depth = 0,
                                                  const FrameBinding* binding = nullptr) {
  if (depth > 16)
    return std::nullopt;
  if (expression.kind == "number") {
    const auto value = numeric_value_of_expression(expression, {});
    if (!value.has_value() || !std::isfinite(*value) || std::trunc(*value) != *value ||
        std::abs(*value) > 99999999)
      return std::nullopt;
    return std::set<int>{static_cast<int>(*value)};
  }
  if (expression.kind == "identifier") {
    if (const auto constant = context.constants.find(expression.name);
        constant != context.constants.end())
      return frame_integer_values(context, constant->second, depth + 1, binding);
    if (binding) {
      if (expression.name != binding->field)
        return std::nullopt;
      return std::set<int>{binding->value};
    }
    const auto field = context.state_fields.find(expression.name);
    if (field == context.state_fields.end() ||
        (field->second->type != "counter" && field->second->type != "coord"))
      return std::nullopt;
    const auto bounds = decimal_display_field_bounds(context, expression.name);
    if (!bounds.has_value() || bounds->second < bounds->first ||
        static_cast<long long>(bounds->second) - bounds->first > 31 ||
        bounds->first < -99999999 || bounds->second > 99999999)
      return std::nullopt;
    std::set<int> values;
    for (int value = bounds->first; value <= bounds->second; ++value)
      values.insert(value);
    return values;
  }
  const Expression* operand = nullptr;
  std::string operation;
  if (expression.kind == "unary" && expression.op == "-" && expression.expr != nullptr) {
    operand = expression.expr.get();
    operation = "negate";
  } else if (expression.kind == "call" && expression.args.size() == 1U &&
             !context.rules.contains(expression.callee)) {
    operation = expression.callee;
    std::transform(operation.begin(), operation.end(), operation.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (operation != "sign" && operation != "abs" && operation != "int")
      return std::nullopt;
    operand = &expression.args.front();
  }
  if (operand != nullptr) {
    const auto inputs = frame_integer_values(context, *operand, depth + 1, binding);
    if (!inputs.has_value()) {
      if (!binding && operation == "sign")
        return std::set<int>{-1, 0, 1};
      return std::nullopt;
    }
    std::set<int> values;
    for (const int input : *inputs)
      values.insert(operation == "sign" ? (input > 0) - (input < 0)
                    : operation == "negate" ? -input
                    : operation == "abs" ? std::abs(input) : input);
    return values;
  }
  if (expression.kind != "binary" || expression.left == nullptr ||
      expression.right == nullptr ||
      (expression.op != "+" && expression.op != "-" && expression.op != "*"))
    return std::nullopt;
  const auto left = frame_integer_values(context, *expression.left, depth + 1, binding);
  const auto right = frame_integer_values(context, *expression.right, depth + 1, binding);
  if (!left.has_value() || !right.has_value())
    return std::nullopt;
  std::set<int> values;
  for (const long long a : *left) {
    for (const long long b : *right) {
      const long long value = expression.op == "+" ? a + b
                           : expression.op == "-" ? a - b : a * b;
      // At most eight integer digits: every result is exactly representable
      // on the calculator, so host arithmetic cannot invent a selector.
      if (value < -99999999 || value > 99999999)
        return std::nullopt;
      values.insert(static_cast<int>(value));
      if (values.size() > 32U)
        return std::nullopt;
    }
  }
  return values;
}

// A position and a computed glyph overlap only when painting the body.
// The first-cell path consumes the position before computing its glyph.
// Order entry uses the same register strictly after the last overlay.
bool needs_frame_position(const LoweringContext& context, const Expression& frame) {
  for (std::size_t i = 2; i < frame.args.size(); ++i) {
    const auto& args = frame.args[i].args;
    if (args.size() != 2 || args[1].kind == "string")
      continue;
    const auto positions = frame_integer_values(context, args[0]);
    if (!positions || positions->lower_bound(2) != positions->upper_bound(8))
      return true;
  }
  return false;
}

bool display_field_fits_unsigned_width(const LoweringContext& context, const DisplayItem& item,
                                       int width) {
  if (item.kind != "source" || item.expr.has_value())
    return false;
  const std::optional<std::pair<int, int>> bounds =
      decimal_display_field_bounds(context, item.name);
  return bounds.has_value() && bounds->first >= 0 && bounds->second < decimal_power10(width);
}

struct DecimalDisplayField {
  const DisplayItem* item = nullptr;
  int width = 1;
};

std::optional<DecimalDisplayField> measure_decimal_display_field(const LoweringContext& context,
                                                                 const DisplayItem& item) {
  if (item.kind != "source")
    return std::nullopt;
  const std::optional<std::pair<int, int>> bounds =
      decimal_display_field_bounds(context, item.name);
  if (!bounds.has_value())
    return std::nullopt;
  const int magnitude = std::max(std::abs(bounds->first), std::abs(bounds->second));
  const int natural_width = std::max(1, static_cast<int>(std::to_string(magnitude).size()));
  const int width = item.width.value_or(natural_width);
  if (bounds->first < 0 || bounds->second >= decimal_power10(width))
    return std::nullopt;
  return DecimalDisplayField{.item = &item, .width = width};
}

bool lower_packed_decimal_display_fields(DisplayEmitApi& api,
                                         const std::vector<DecimalDisplayField>& fields,
                                         const std::string& display_name, int source_line) {
  if (fields.empty())
    return false;
  const std::string source_comment =
      display_name == "decimal-point display" ? "decimal-point display fraction"
                                              : "display " + display_name + " source";
  if (!api.lower_display_item_to_x(*fields.front().item, source_comment))
    return false;
  for (std::size_t index = 1; index < fields.size(); ++index) {
    const DecimalDisplayField& field = fields.at(index);
    api.emit_display_scale(std::to_string(decimal_power10(field.width)), source_line);
    api.emitter.emit_op(0x12, "*", "packed display field shift", source_line);
    if (!api.lower_display_item_to_x(*field.item, source_comment))
      return false;
    api.emitter.emit_op(0x10, "+", "packed display field append", source_line);
  }
  return true;
}

struct DisplayMaskBodyField {
  const DisplayItem* item = nullptr;
  bool literal = false;
  std::string value;
  int width = 1;
};

struct FixedDisplayMaskTemplate {
  const DisplayItem* leader_item = nullptr;
  std::optional<int> leader_cell;
  std::vector<DisplayMaskBodyField> body_fields;
  std::string mask;
  int width = 1;
};

struct VariableLeadingDisplayMaskBranch {
  std::vector<DisplayMaskBodyField> body_fields;
  std::string mask;
  int width = 1;
};

struct VariableLeadingDisplayMaskTemplate {
  const DisplayItem* source = nullptr;
  int split = 10;
  VariableLeadingDisplayMaskBranch low;
  VariableLeadingDisplayMaskBranch high;
};

struct MantissaExponentTemplate {
  struct Field {
    const DisplayItem* item;
    int places;
  };
  const DisplayItem* leader = nullptr;
  const DisplayItem* exponent = nullptr;
  std::vector<Field> fields;
  std::string mask = "8,";
};

bool is_one_digit_display_source(const LoweringContext& context, const DisplayItem& source) {
  if (source.kind != "source")
    return false;
  if (source.width.has_value())
    return *source.width == 1;
  const std::optional<std::pair<int, int>> bounds =
      decimal_display_field_bounds(context, source.name);
  if (!bounds.has_value())
    return true;
  const int magnitude = std::max(std::abs(bounds->first), std::abs(bounds->second));
  const int width = std::max(1, static_cast<int>(std::to_string(magnitude).size()));
  return bounds->first >= 0 && bounds->second <= 9 && width == 1;
}

bool source_field_fits_width(const LoweringContext& context, const DisplayItem& item,
                             int expected_width) {
  if (item.kind != "source" || item.expr.has_value())
    return false;
  const std::optional<DecimalDisplayField> measured = measure_decimal_display_field(context, item);
  return measured.has_value() && measured->width == expected_width;
}

// The indicator has one leading digit, seven fractional cells and a signed
// two-digit order. Derive both setup and code generation from those columns.
std::optional<MantissaExponentTemplate>
mantissa_layout(const std::vector<DisplayItem>& items) {
  if (items.size() < 5U || items.at(1).kind != "literal" ||
      (!source_has_width(items.front(), std::nullopt) && !source_has_width(items.front(), 1)) ||
      // The order is a hardware field: it always has two digits.
      !source_has_width(items.back(), 2) || items.back().pad == "space" ||
      items.at(items.size() - 2U).kind != "literal" ||
      normalize_display_template_literal(items.at(items.size() - 2U).text) != "-")
    return std::nullopt;
  MantissaExponentTemplate plan;
  plan.leader = &items.front();
  plan.exponent = &items.back();
  int places = 0;
  for (std::size_t i = 1; i + 2U < items.size(); ++i) {
    const auto& item = items.at(i);
    if (item.kind == "literal") {
      auto marks = normalize_display_template_literal(item.text);
      if (i == 1U) {
        if (!marks.starts_with('.')) return std::nullopt;
        marks.erase(0, 1);
      }
      if (marks.find_first_not_of('-') != std::string::npos ||
          marks.size() > static_cast<std::size_t>(7 - places))
        return std::nullopt;
      places += static_cast<int>(marks.size());
      plan.mask += marks;
    } else {
      const int width = item.width.value_or(0);
      if (item.kind != "source" || item.expr || width < 1 || width > 7 - places)
        return std::nullopt;
      places += width;
      plan.fields.push_back({&item, places});
      plan.mask.append(static_cast<std::size_t>(width), '0');
    }
  }
  if (places != 7 || plan.fields.empty()) return std::nullopt;
  return plan;
}

std::optional<MantissaExponentTemplate>
plan_mantissa_exponent_template(const LoweringContext& context,
                                const std::vector<DisplayItem>& items) {
  auto plan = mantissa_layout(items);
  if (!plan || !source_field_fits_width(context, *plan->leader, 1) ||
      !source_field_fits_width(context, *plan->exponent, 2))
    return std::nullopt;
  for (const auto& field : plan->fields)
    if (!source_field_fits_width(context, *field.item, *field.item->width))
      return std::nullopt;
  return plan;
}

// A counter may start at zero and reset to zero between turns, yet always
// be positive when displayed. Follow every path from entry and each reset
// up to the first increment. An intervening read needs the zero check.
bool counter_incremented_before_read(const V2Program& program, const std::string& name) {
  auto copy = program;
  const auto cfg = build_rule_cfg(copy);
  std::vector<int> pending{cfg.entry_node};
  std::vector<bool> seen(cfg.nodes.size());
  bool has_read = false;
  for (const auto& node : cfg.nodes) {
    if (std::find(node.defs.begin(), node.defs.end(), name) != node.defs.end()) {
      const auto* s = node.assign;
      if (s && s->kind == "v2_update" && s->op == "+=" && s->expr == "1")
        seen[static_cast<std::size_t>(node.id)] = true;
      else if (s && s->kind == "v2_assign" && s->expr == "0")
        pending.push_back(node.id);
      else
        return false;
    } else if (std::find(node.uses.begin(), node.uses.end(), name) != node.uses.end()) {
      has_read = true;
    }
  }
  while (!pending.empty()) {
    const auto id = static_cast<std::size_t>(pending.back());
    pending.pop_back();
    if (seen[id])
      continue;
    seen[id] = true;
    const auto& node = cfg.nodes[id];
    if (std::find(node.uses.begin(), node.uses.end(), name) != node.uses.end())
      return false;
    pending.insert(pending.end(), node.succ.begin(), node.succ.end());
  }
  return has_read;
}

bool display_source_can_be_zero(const LoweringContext& context, const DisplayItem& item) {
  const std::optional<std::pair<int, int>> bounds =
      decimal_display_field_bounds(context, item.name);
  if (!bounds || bounds->first < 0)
    return true;
  return bounds->first == 0 &&
         (!context.program || !counter_incremented_before_read(*context.program, item.name));
}

bool append_literal_display_mask_cells(std::vector<int>& mask_cells,
                                       std::vector<DisplayMaskBodyField>& body_fields, int& width,
                                       const std::vector<int>& literal_cells) {
  if (literal_cells.empty())
    return true;
  mask_cells.insert(mask_cells.end(), literal_cells.begin(), literal_cells.end());
  body_fields.push_back(DisplayMaskBodyField{
      .literal = true,
      .value = "0",
      .width = static_cast<int>(literal_cells.size()),
  });
  width += static_cast<int>(literal_cells.size());
  return width <= 8;
}

std::optional<FixedDisplayMaskTemplate>
plan_fixed_display_mask_template(const LoweringContext& context,
                                 const std::vector<DisplayItem>& items) {
  if (items.size() < 2U)
    return std::nullopt;

  const DisplayItem& first = items.front();
  FixedDisplayMaskTemplate result;
  std::vector<int> mask_cells{8};
  int width = 1;
  bool has_literal_cell = first.kind == "literal";
  std::vector<int> leading_literal_tail;

  if (first.kind == "source") {
    if (first.expr.has_value())
      return std::nullopt;
    const std::optional<DecimalDisplayField> field = measure_decimal_display_field(context, first);
    const std::optional<std::pair<int, int>> bounds =
        decimal_display_field_bounds(context, first.name);
    if (!field.has_value() || field->width != 1 || !bounds.has_value() || bounds->first < 0)
      return std::nullopt;
    result.leader_item = &first;
  } else if (first.kind == "literal") {
    const std::optional<std::vector<int>> cells = display_literal_mantissa_cells(first.text);
    if (!cells.has_value() || cells->empty() || cells->front() == 15)
      return std::nullopt;
    result.leader_cell = cells->front();
    leading_literal_tail.assign(cells->begin() + 1, cells->end());
  } else {
    return std::nullopt;
  }

  result.body_fields.push_back(DisplayMaskBodyField{
      .literal = true,
      .value = "9",
      .width = 1,
  });

  if (!append_literal_display_mask_cells(mask_cells, result.body_fields, width,
                                         leading_literal_tail)) {
    return std::nullopt;
  }

  for (std::size_t index = 1; index < items.size(); ++index) {
    const DisplayItem& item = items.at(index);
    if (item.kind == "source") {
      if (item.expr.has_value())
        return std::nullopt;
      const std::optional<DecimalDisplayField> field = measure_decimal_display_field(context, item);
      if (!field.has_value())
        return std::nullopt;
      result.body_fields.push_back(DisplayMaskBodyField{
          .item = &item,
          .literal = false,
          .width = field->width,
      });
      for (int digit = 0; digit < field->width; ++digit)
        mask_cells.push_back(0);
      width += field->width;
      if (width > 8)
        return std::nullopt;
      continue;
    }
    if (item.kind != "literal")
      return std::nullopt;
    const std::optional<std::vector<int>> cells = display_literal_mantissa_cells(item.text);
    if (!cells.has_value())
      return std::nullopt;
    if (!cells->empty())
      has_literal_cell = true;
    if (!append_literal_display_mask_cells(mask_cells, result.body_fields, width, *cells))
      return std::nullopt;
  }

  if (!has_literal_cell || width < 2 || width > 8)
    return std::nullopt;
  result.mask = display_cells_literal(mask_cells);
  result.width = width;
  return result;
}

std::optional<VariableLeadingDisplayMaskTemplate>
plan_variable_leading_display_mask_template(const LoweringContext& context,
                                            const std::vector<DisplayItem>& items) {
  if (items.size() < 2U)
    return std::nullopt;
  const DisplayItem& first = items.front();
  if (first.kind != "source" || first.expr.has_value())
    return std::nullopt;

  const std::optional<DecimalDisplayField> source = measure_decimal_display_field(context, first);
  const std::optional<std::pair<int, int>> bounds =
      decimal_display_field_bounds(context, first.name);
  if (!source.has_value() || source->width != 2 || !bounds.has_value() || bounds->first < 0 ||
      bounds->second < 10 || bounds->second >= 100) {
    return std::nullopt;
  }

  VariableLeadingDisplayMaskTemplate result;
  result.source = &first;
  result.low.body_fields.push_back(DisplayMaskBodyField{
      .literal = true,
      .value = "9",
      .width = 1,
  });
  std::vector<int> low_mask_cells{8};
  std::vector<int> high_mask_cells{8, 0};
  int low_width = 1;
  int high_width = 2;
  bool has_video_literal = false;

  for (std::size_t index = 1; index < items.size(); ++index) {
    const DisplayItem& item = items.at(index);
    if (item.kind == "source") {
      if (item.expr.has_value())
        return std::nullopt;
      const std::optional<DecimalDisplayField> field = measure_decimal_display_field(context, item);
      if (!field.has_value())
        return std::nullopt;
      const DisplayMaskBodyField body_field{
          .item = &item,
          .literal = false,
          .width = field->width,
      };
      result.low.body_fields.push_back(body_field);
      result.high.body_fields.push_back(body_field);
      for (int digit = 0; digit < field->width; ++digit) {
        low_mask_cells.push_back(0);
        high_mask_cells.push_back(0);
      }
      low_width += field->width;
      high_width += field->width;
      if (high_width > 8)
        return std::nullopt;
      continue;
    }

    if (item.kind != "literal")
      return std::nullopt;
    const std::optional<std::vector<int>> literal_cells = display_literal_mantissa_cells(item.text);
    if (!literal_cells.has_value())
      return std::nullopt;
    if (std::any_of(literal_cells->begin(), literal_cells->end(),
                    [](int cell) { return cell > 9; })) {
      has_video_literal = true;
    }
    if (literal_cells->empty())
      continue;
    const DisplayMaskBodyField gap_field{
        .literal = true,
        .value = "0",
        .width = static_cast<int>(literal_cells->size()),
    };
    result.low.body_fields.push_back(gap_field);
    result.high.body_fields.push_back(gap_field);
    low_mask_cells.insert(low_mask_cells.end(), literal_cells->begin(), literal_cells->end());
    high_mask_cells.insert(high_mask_cells.end(), literal_cells->begin(), literal_cells->end());
    low_width += static_cast<int>(literal_cells->size());
    high_width += static_cast<int>(literal_cells->size());
    if (high_width > 8)
      return std::nullopt;
  }

  if (!has_video_literal || low_width < 2 || high_width > 8)
    return std::nullopt;
  result.low.mask = display_cells_literal(low_mask_cells);
  result.low.width = low_width;
  result.high.mask = display_cells_literal(high_mask_cells);
  result.high.width = high_width;
  return result;
}

bool emit_display_mask_field_value(DisplayEmitApi& api, const DisplayMaskBodyField& field,
                                   const std::string& display_name) {
  if (field.literal) {
    api.emitter.emit_number(field.value);
    if (!api.emitter.items.empty())
      api.emitter.items.back().comment = "display " + display_name + " digit literal";
    return true;
  }
  return api.lower_display_item_to_x(*field.item, "display " + display_name + " source");
}

bool lower_display_mask_body_fields(DisplayEmitApi& api,
                                    const std::vector<DisplayMaskBodyField>& fields,
                                    const std::string& display_name, int source_line) {
  if (fields.empty())
    return false;

  if (!emit_display_mask_field_value(api, fields.front(), display_name))
    return false;
  for (std::size_t index = 1; index < fields.size(); ++index) {
    const DisplayMaskBodyField& field = fields.at(index);
    api.emit_display_scale(std::to_string(decimal_power10(field.width)), source_line);
    api.emitter.emit_op(0x12, "*", "packed display field shift", source_line);
    if (field.literal && field.value == "0")
      continue;
    if (!emit_display_mask_field_value(api, field, display_name))
      return false;
    api.emitter.emit_op(0x10, "+", "packed display field append", source_line);
  }
  return true;
}

void emit_mantissa_mask_body_merge(DisplayEmitApi& api, const std::string& mask_register,
                                   const std::string& scratch, const std::string& display_name,
                                   int source_line) {
  api.emit_recall(mask_register);
  api.emitter.items.back().comment = "display " + display_name + " literal mask";
  api.emitter.emit_op(0x38, "К ∨", "display mask body merge", source_line);
  api.emit_store(scratch, "display " + display_name + " body");
}

void emit_mantissa_mask_leader_splice(DisplayEmitApi& api, const std::string& scratch, int width,
                                      const std::string& display_name, int source_line,
                                      const std::string& comment_prefix) {
  api.emit_recall(scratch);
  api.emitter.items.back().comment = "display " + display_name + " body";
  api.emitter.emit_op(0x14, "<->", comment_prefix + " leader merge", source_line);
  api.emitter.emit_op(0x54, "К НОП", comment_prefix + " leader preserve", source_line, true);
  api.emitter.emit_op(0x0c, "ВП", comment_prefix + " leader restore", source_line);
  emit_open_display_exponent_digits(api.emitter, width - 1, source_line, comment_prefix + " exponent");
  api.emitter.emit_stop(api.stop_disposition, "С/П", "show " + display_name, source_line);
}

void emit_variable_leading_tail_digit(DisplayEmitApi& api, const DisplayItem& source, int split,
                                      int source_line) {
  api.emit_recall(source.name);
  api.emitter.items.back().comment = "display mask trailing digit";
  api.emit_display_scale(std::to_string(split), source_line);
  api.emitter.emit_op(0x13, "/", "display mask trailing digit quotient", source_line);
  api.emitter.emit_op(0x35, "К {x}", "display mask trailing digit fraction", source_line);
  api.emit_display_scale(std::to_string(split), source_line);
  api.emitter.emit_op(0x12, "*", "display mask trailing digit", source_line);
}

bool emit_variable_leading_high_body(DisplayEmitApi& api,
                                     const VariableLeadingDisplayMaskTemplate& template_plan,
                                     const std::string& scratch, const std::string& display_name,
                                     int source_line) {
  emit_variable_leading_tail_digit(api, *template_plan.source, template_plan.split, source_line);
  api.emit_store(scratch, "display " + display_name + " trailing digit");

  api.emitter.emit_number("9");
  if (!api.emitter.items.empty())
    api.emitter.items.back().comment = "display " + display_name + " numeric anchor";
  api.emit_display_scale(std::to_string(template_plan.split), source_line);
  api.emitter.emit_op(0x12, "*", "packed display field shift", source_line);
  api.emit_recall(scratch);
  api.emitter.items.back().comment = "display " + display_name + " trailing digit";
  api.emitter.emit_op(0x10, "+", "packed display field append", source_line);

  for (const DisplayMaskBodyField& field : template_plan.high.body_fields) {
    api.emit_display_scale(std::to_string(decimal_power10(field.width)), source_line);
    api.emitter.emit_op(0x12, "*", "packed display field shift", source_line);
    if (field.literal && field.value == "0")
      continue;
    if (!emit_display_mask_field_value(api, field, display_name))
      return false;
    api.emitter.emit_op(0x10, "+", "packed display field append", source_line);
  }
  return true;
}

void emit_variable_leading_high_leader(DisplayEmitApi& api, const DisplayItem& source, int split,
                                       int source_line) {
  api.emit_recall(source.name);
  api.emitter.items.back().comment = "display mask high leader";
  api.emit_display_scale(std::to_string(split), source_line);
  api.emitter.emit_op(0x13, "/", "display mask high leader quotient", source_line);
  api.emitter.emit_op(0x34, "К [x]", "display mask high leader", source_line);
}

bool looks_like_mantissa_exponent_display_template(const std::vector<DisplayItem>& items) {
  return mantissa_layout(items).has_value();
}

std::string display_template_name(const V2Statement& statement) {
  if (statement.inline_name.has_value())
    return *statement.inline_name;
  if (statement.name.has_value())
    return *statement.name;
  return std::to_string(statement.line);
}

std::string display_template_value_scratch_name(const std::string& name) {
  return "__display_value_" + name;
}

std::string display_template_loop_scratch_name(const std::string& name) {
  return "__display_loop_" + name;
}

std::string display_template_mask_scratch_name(const std::string& name) {
  return "__display_mask_" + name;
}

std::optional<std::pair<int, std::string>> display_loop_opcode(std::string_view register_name) {
  if (register_name == "0")
    return std::pair{0x5d, std::string{"F L0"}};
  if (register_name == "1")
    return std::pair{0x5b, std::string{"F L1"}};
  if (register_name == "2")
    return std::pair{0x58, std::string{"F L2"}};
  if (register_name == "3")
    return std::pair{0x5a, std::string{"F L3"}};
  return std::nullopt;
}

std::optional<int> display_mask_literal_width(const DisplayItem& item) {
  if (item.kind != "literal")
    return std::nullopt;
  const std::optional<std::vector<int>> cells = display_literal_mantissa_cells(item.text);
  if (!cells.has_value())
    return std::nullopt;
  return static_cast<int>(cells->size());
}

bool looks_like_fixed_display_mask_template(const std::vector<DisplayItem>& items) {
  if (items.size() < 2U || items_match_formatted_coord_report_shape(items))
    return false;

  int width = 1;
  bool has_literal_cell = items.front().kind == "literal";

  if (items.front().kind == "source") {
    if (items.front().expr.has_value() || items.front().width.value_or(1) != 1)
      return false;
  } else if (items.front().kind == "literal") {
    const std::optional<std::vector<int>> cells = display_literal_mantissa_cells(items.front().text);
    if (!cells.has_value() || cells->empty() || cells->front() == 15)
      return false;
    width += static_cast<int>(cells->size()) - 1;
  } else {
    return false;
  }

  for (std::size_t index = 1; index < items.size(); ++index) {
    const DisplayItem& item = items.at(index);
    if (item.kind == "source") {
      if (item.expr.has_value())
        return false;
      width += item.width.value_or(1);
    } else if (item.kind == "literal") {
      const std::optional<int> literal_width = display_mask_literal_width(item);
      if (!literal_width.has_value())
        return false;
      has_literal_cell = has_literal_cell || *literal_width > 0;
      width += *literal_width;
    } else {
      return false;
    }
    if (width > 8)
      return false;
  }

  return has_literal_cell && width >= 2 && width <= 8;
}

struct FormattedCoordReportTemplate {
  const DisplayItem* cell = nullptr;
  const DisplayItem* bearing = nullptr;
  int cell_scale_exp = 0;
  int video_anchor_exp = 7;
};

bool formatted_coord_report_body_matches(const std::optional<FormattedCoordReportBodyFact>& body,
                                         const FormattedCoordReportTemplate& template_plan) {
  return body.has_value() && template_plan.cell != nullptr && template_plan.bearing != nullptr &&
         body->cell == template_plan.cell->name &&
         body->cell_width == template_plan.cell->width.value_or(2) &&
         body->bearing == template_plan.bearing->name &&
         body->bearing_width == template_plan.bearing->width.value_or(1);
}

std::optional<FormattedCoordReportTemplate>
plan_formatted_coord_report_template(const LoweringContext& context,
                                     const std::vector<DisplayItem>& items) {
  const auto layout = formatted_coord_report_layout(items);
  if (!layout || !context.uses_formatted_coord_report)
    return std::nullopt;
  const DisplayItem& cell = items.at(1);
  const DisplayItem& bearing = items.at(3);
  if (!display_field_fits_unsigned_width(context, cell, cell.width.value_or(2)) ||
      !display_field_fits_unsigned_width(context, bearing, 1)) {
    return std::nullopt;
  }
  return FormattedCoordReportTemplate{
      .cell = &cell,
      .bearing = &bearing,
      .cell_scale_exp = layout->cell_scale_exp,
  };
}

std::optional<std::string> literal_only_display_text(const std::vector<DisplayItem>& items) {
  std::string literal;
  for (const DisplayItem& item : items) {
    if (item.kind != "literal")
      return std::nullopt;
    literal += item.text;
  }
  // The ROM trims trailing fractional zeroes from a numeric preload.
  // Literal text needs the same invisible last cell as a fixed field.
  if (literal.ends_with('0') && literal.find_first_of(".,") != std::string::npos &&
      literal.find_first_not_of("0123456789.,") != std::string::npos)
    return std::nullopt;
  return literal;
}

bool literal_needs_first_splice_scratch(const std::string& literal) {
  if (should_use_preloaded_display_literal(literal))
    return true;
  if (decimal_display_literal_number(literal).has_value())
    return false;
  if (zero_digit_tail_display_program(literal).has_value())
    return false;
  if (sign_digit_literal_display_program(literal).has_value())
    return false;
  const std::optional<DisplayLiteralProgram> direct = display_literal_program(literal);
  if (direct.has_value() && direct->kind != "error")
    return false;
  return signed_first_splice_display_literal_program(literal).has_value() ||
         exponent_tail_display_literal_program(literal).has_value() ||
         first_splice_display_literal_program(literal).has_value();
}

void collect_display_scratch_register_names(const LoweringContext& shape,
                                            const V2Statement& statement,
                                            std::vector<std::string>& names) {
  if (statement.kind == "v2_preview" && statement.expr.has_value()) {
    const Expression expression = parse_expression(*statement.expr, statement.line);
    if (expression.kind == "call" && expression.callee == "frame") {
      const std::string suffix = std::to_string(statement.line);
      if (!shape.defer_temporary_registers)
        names.push_back(display_template_value_scratch_name(suffix));
      names.push_back(display_template_loop_scratch_name(suffix));
      if (!shape.defer_temporary_registers) {
        names.push_back("__display_leader_" + suffix);
        if (needs_frame_position(shape, expression))
          names.push_back("__display_position_" + suffix);
      }
    }
  }
  if (statement.items && looks_like_mantissa_exponent_display_template(*statement.items)) {
    const std::string name = display_template_name(statement);
    names.push_back(display_template_value_scratch_name(name));
    names.push_back(display_template_loop_scratch_name(name));
    names.push_back(display_template_mask_scratch_name(name));
  }
  if (statement.items && looks_like_fixed_display_mask_template(*statement.items)) {
    names.push_back(display_template_value_scratch_name(display_template_name(statement)));
  }
  if ((statement.kind == "v2_show" || statement.kind == "v2_preview") && statement.items) {
    const std::optional<std::string> literal = literal_only_display_text(*statement.items);
    if (literal.has_value() && literal_needs_first_splice_scratch(*literal))
      names.push_back(first_splice_display_scratch_name());
  }
  for (const V2Statement& child : statement.body)
    collect_display_scratch_register_names(shape, child, names);
  for (const V2Statement& child : statement.then_body)
    collect_display_scratch_register_names(shape, child, names);
  for (const V2Statement& child : statement.else_body)
    collect_display_scratch_register_names(shape, child, names);
  for (const V2MatchCase& match_case : statement.cases) {
    if (match_case.action != nullptr)
      collect_display_scratch_register_names(shape, *match_case.action, names);
  }
  if (statement.otherwise != nullptr)
    collect_display_scratch_register_names(shape, *statement.otherwise, names);
}

void collect_display_template_masks(const V2Statement& statement,
                                    std::map<std::string, std::string>& masks) {
  if (statement.items) {
    if (const auto layout = mantissa_layout(*statement.items))
      masks[display_template_mask_scratch_name(display_template_name(statement))] = layout->mask;
  }
  for (const V2Statement& child : statement.body)
    collect_display_template_masks(child, masks);
  for (const V2Statement& child : statement.then_body)
    collect_display_template_masks(child, masks);
  for (const V2Statement& child : statement.else_body)
    collect_display_template_masks(child, masks);
  for (const V2MatchCase& match_case : statement.cases) {
    if (match_case.action != nullptr)
      collect_display_template_masks(*match_case.action, masks);
  }
  if (statement.otherwise != nullptr)
    collect_display_template_masks(*statement.otherwise, masks);
}

std::optional<std::string> frame_body_word(const std::vector<int>& cells) {
  // Register literals use Cyrillic E for nibble 14; Latin E is reserved for
  // the exponent marker. Keep the numeric anchor and the order explicit.
  static const std::string glyphs[] = {
      "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "-", "L", "С", "Г", "Е", "_"};
  std::string value = "8,";
  for (std::size_t i = 1; i < cells.size(); ++i) {
    const int cell = cells.at(i);
    if (cell < 0 || cell > 15)
      return std::nullopt;
    value += glyphs[cell];
  }
  return value;
}

std::optional<std::string> running_frame_background_preload(const Expression& frame) {
  if (frame.kind != "call" || frame.callee != "frame" || frame.args.size() < 2U ||
      frame.args.front().kind != "string")
    return std::nullopt;
  const auto cells = display_literal_mantissa_cells(frame.args.front().text);
  if (!cells.has_value() || cells->size() != 8U || cells->front() == 15)
    return std::nullopt;
  return frame_body_word(*cells);
}

// A leading cell is spliced separately from the other seven nibbles. It
// can be a literal or the unchanged selector, even when each input would
// otherwise need its own display word.
struct FramePlane {
  std::vector<int> cells;
  bool forward_leader = false;
  std::string preload;
};

struct FramePrefix {
  std::string selector;
  int pivot = 0;
  bool equality = false;
  FramePlane taken;
  FramePlane other;
  std::size_t end = 2;
  int cost = 0;
};

using FrameRows = std::map<int, std::vector<int>>;

std::optional<FramePlane> merge_frame_rows(const FrameRows& rows, int pivot, bool equality,
                                           bool taken) {
  FramePlane plane;
  bool fixed = true;
  bool forward = true;
  for (const auto& [key, cells] : rows) {
    if ((equality ? key == pivot : key >= pivot) != taken)
      continue;
    if (plane.cells.empty())
      plane.cells = cells;
    if (!std::equal(cells.begin() + 1, cells.end(), plane.cells.begin() + 1))
      return std::nullopt;
    fixed &= cells.front() == plane.cells.front();
    forward &= cells.front() == key;
    if (!fixed && !forward)
      return std::nullopt;
  }
  if (plane.cells.empty())
    return std::nullopt;
  plane.forward_leader = forward && (!fixed || pivot == 0);
  return plane;
}

// Evaluate only closed, exact expressions of one bounded field. A hidden
// glyph is never evaluated. In particular, sign(random()) has a small
// range but is not a closed expression and cannot be removed.
bool apply_frame_layer(const LoweringContext& context, const std::string& field,
                       const Expression& overlay, FrameRows& rows) {
  // Preload planning can run before lower_running_frame validates the source.
  if (overlay.kind != "call" || overlay.callee != "at" || overlay.args.size() != 2U)
    return false;
  const auto& glyph = overlay.args.at(1);
  std::optional<int> literal;
  if (glyph.kind == "string") {
    const auto cells = display_literal_mantissa_cells(glyph.text);
    if (!cells || cells->size() != 1U || cells->front() == 15)
      return false;
    literal = cells->front();
  }
  for (auto& [key, cells] : rows) {
    const FrameBinding binding{field, key};
    const auto sample = [&](const Expression& expression) -> std::optional<int> {
      const auto values = frame_integer_values(context, expression, 0, &binding);
      if (!values || values->size() != 1)
        return std::nullopt;
      return *values->begin();
    };
    const auto position = sample(overlay.args.front());
    if (!position)
      return false;
    if (*position < 1 || *position > 8)
      continue;
    auto& cell = cells.at(static_cast<std::size_t>(*position - 1));
    if (literal) {
      cell = *literal;
    } else {
      const auto digit = sample(glyph);
      if (!digit || *digit < 0 || *digit > 9)
        return false;
      cell = *digit;
    }
  }
  return true;
}

std::optional<FramePrefix> frame_prefix(const LoweringContext& context, const Expression& frame,
                                        const std::vector<int>& background) {
  if (frame.args.size() < 3 || !context.deferred_values.empty())
    return std::nullopt;
  std::optional<FramePrefix> best;
  for (const auto& [name, field] : context.state_fields) {
    if (field->bank || !context.register_index_by_name.contains(name) ||
        context.stack_only_state_fields.contains(name) || context.scaled_coord_variables.contains(name))
      continue;
    const auto domain = frame_integer_values(context, identifier_expression(name));
    if (!domain || domain->size() < 2)
      continue;
    FrameRows rows;
    for (const int key : *domain)
      rows.emplace(key, background);
    for (std::size_t i = 2; i < frame.args.size(); ++i) {
      if (!apply_frame_layer(context, name, frame.args[i], rows))
        break;
      // Try both point and interval partitions. Never merge across a
      // different body, or substitute a varying leader by a constant.
      for (const int pivot : *domain) {
        for (const bool equality : {true, false}) {
          const auto taken = merge_frame_rows(rows, pivot, equality, true);
          if (!taken)
            continue;
          const auto other = merge_frame_rows(rows, pivot, equality, false);
          if (!other || (taken->cells == other->cells &&
                         taken->forward_leader == other->forward_leader))
            continue;
          const auto leader_cost = [&](const FramePlane& plane) {
            if (plane.forward_leader)
              return pivot == 0 ? 0 : 1;
            return plane.cells.front() < 10 ? 1 : 4;
          };
          const int cost = (pivot == 0 ? 0 : 1 + static_cast<int>(std::to_string(pivot).size())) +
                           leader_cost(*taken) + leader_cost(*other);
          if (!best || i + 1 > best->end || (i + 1 == best->end && cost < best->cost))
            best = FramePrefix{name, pivot, equality, *taken, *other, i + 1, cost};
        }
      }
    }
  }
  return best;
}

bool emit_frame_leader(DisplayEmitApi& api, LoweringContext& context,
                       const std::vector<int>& cells, const std::string& preload, int line,
                       bool body_in_x = false) {
  // The fractional part of an anchored word starts with its second
  // nibble. A nonzero nibble cannot be lost to normalization.
  if (cells.front() >= 10 && cells.front() == cells[1]) {
    if (body_in_x)
      api.emitter.emit_op(0x0e, "В↑", "preserve frame body", line);
    else
      api.emit_recall(preload);
    api.emitter.emit_op(0x35, "К {x}", "frame leader from body", line);
    return true;
  }
  return emit_display_first_digit(context, cells.front(), line, "frame plane leader");
}

bool emit_frame_prefix(DisplayEmitApi& api, LoweringContext& context, const FramePrefix& plan,
                       const std::string& leader, int line) {
  const auto join = api.emitter.fresh_label("frame_selected");
  if (leader.empty() && plan.pivot == 0 &&
      plan.taken.forward_leader != plan.other.forward_leader) {
    // The test preserves X, so the forwarded arm is already complete in
    // (Y, X) = (body, selector). Only the other arm overwrites the pair.
    // The common exchange costs one cell instead of a two-cell join jump.
    const bool invert = plan.taken.forward_leader;
    const auto& forwarded = invert ? plan.taken : plan.other;
    const auto& replacement = invert ? plan.other : plan.taken;
    api.emit_recall(forwarded.preload);
    api.emit_recall(plan.selector);
    if (plan.equality)
      api.emitter.emit_jump(invert ? 0x57 : 0x5e, invert ? "F x!=0" : "F x=0",
                            join, "keep forwarded frame pair", line);
    else
      api.emitter.emit_jump(invert ? 0x5c : 0x59, invert ? "F x<0" : "F x>=0",
                            join, "keep forwarded frame pair", line);
    api.emit_recall(replacement.preload);
    if (!emit_frame_leader(api, context, replacement.cells, replacement.preload, line, true))
      return false;
    api.emitter.emit_label(join, {.hidden = true});
    api.emitter.emit_op(0x14, "<->", "exchange selected frame pair", line);
    context.optimizations.push_back(OptimizationReport{
        .name = "running-frame-forwarded-pair",
        .detail = "Kept the selector above its display word and replaced only the other pair.",
    });
  } else {
    const auto alternative = api.emitter.fresh_label("frame_alternative");
    api.emit_recall(plan.selector);
    if (plan.pivot != 0) {
      api.emitter.emit_number(std::to_string(plan.pivot));
      api.emitter.emit_op(0x11, "-", "frame selector comparison", line);
    }
    api.emitter.emit_jump(plan.equality ? 0x5e : 0x59, plan.equality ? "F x=0" : "F x>=0",
                          alternative, "select frame plane", line);
    const auto emit_arm = [&](const FramePlane& arm) {
      if (arm.forward_leader) {
        if (plan.pivot != 0)
          api.emit_recall(plan.selector);
      } else if (!emit_frame_leader(api, context, arm.cells, arm.preload, line)) {
        return false;
      }
      if (!leader.empty())
        api.emit_store(leader, "frame plane leader");
      api.emit_recall(arm.preload);
      return true;
    };
    if (!emit_arm(plan.taken))
      return false;
    api.emitter.emit_jump(0x51, "БП", join, "frame plane ready", line);
    api.emitter.emit_label(alternative, {.hidden = true});
    if (!emit_arm(plan.other))
      return false;
    api.emitter.emit_label(join, {.hidden = true});
  }
  context.optimizations.push_back(OptimizationReport{
      .name = "running-frame-plane-selection",
      .detail = "Folded " + std::to_string(plan.end - 2) +
                " ordered layers into a choice of display words over the full domain of " +
                plan.selector + ".",
  });
  return true;
}

void collect_display_constant_preload_values(const LoweringContext& context,
                                             const V2Statement& statement,
                                             std::vector<std::string>& values) {
  if (statement.kind == "v2_preview" && statement.expr.has_value()) {
    const auto expression = parse_expression(*statement.expr, statement.line);
    if (const auto value = running_frame_background_preload(expression)) {
      values.push_back(*value);
      if (context.defer_temporary_registers) {
        // Rank the actual words used by the folded layers alongside ordinary
        // literals, instead of trying to allocate them after all other uses.
        const auto cells = display_literal_mantissa_cells(expression.args.front().text);
        if (const auto prefix = frame_prefix(context, expression, *cells)) {
          for (const auto* plane : {&prefix->taken, &prefix->other}) {
            if (const auto word = frame_body_word(plane->cells))
              values.push_back(*word);
          }
        }
      }
    }
  }
  if (statement.items) {
    if (const auto plan = plan_mantissa_exponent_template(context, *statement.items)) {
      for (const auto& field : plan->fields)
        values.push_back(std::to_string(decimal_power10(field.places)));
    }
    if (const std::optional<FixedDisplayMaskTemplate> fixed =
            plan_fixed_display_mask_template(context, *statement.items)) {
      values.push_back(fixed->mask);
    }
    if (const std::optional<VariableLeadingDisplayMaskTemplate> variable =
            plan_variable_leading_display_mask_template(context, *statement.items)) {
      values.push_back(variable->low.mask);
      values.push_back(variable->high.mask);
    }
  }
  for (const V2Statement& child : statement.body)
    collect_display_constant_preload_values(context, child, values);
  for (const V2Statement& child : statement.then_body)
    collect_display_constant_preload_values(context, child, values);
  for (const V2Statement& child : statement.else_body)
    collect_display_constant_preload_values(context, child, values);
  for (const V2MatchCase& match_case : statement.cases) {
    if (match_case.action != nullptr)
      collect_display_constant_preload_values(context, *match_case.action, values);
  }
  if (statement.otherwise != nullptr)
    collect_display_constant_preload_values(context, *statement.otherwise, values);
}

} // namespace

std::string first_splice_display_scratch_name() {
  // Literal rendering is straight-line: every splice writes its temporary
  // before reading it, without a call or stop in between. Its value is
  // dead before the next display, even along a different control-flow path.
  return "__display_first_scratch";
}

std::optional<CoordReportLayout>
formatted_coord_report_layout(const std::vector<DisplayItem>& items) {
  if (items.size() != 4U || items[0].kind != "literal" || items[1].kind != "source" ||
      items[2].kind != "literal" || items[3].kind != "source" ||
      items[3].width.value_or(1) != 1)
    return std::nullopt;
  const auto prefix = normalize_display_template_literal(items[0].text);
  const auto middle = normalize_display_template_literal(items[2].text);
  const int width = items[1].width.value_or(2);
  // A fixed XOR mask cannot distinguish a leading zero from a blank.
  // Let the general field formatter handle these reports instead.
  if (width > 1 && items[1].pad == "space")
    return std::nullopt;
  // One minus is the machine sign. The last two columns hold a blank
  // and a one-digit reading; the leading 8 is stripped by K {x}.
  if (prefix.empty() || middle.empty() || prefix.find_first_not_of('-') != std::string::npos ||
      middle.find_first_not_of('-') != std::string::npos || width < 1 || width > 7 ||
      prefix.size() - 1U + static_cast<std::size_t>(width) + middle.size() + 2U != 7U)
    return std::nullopt;
  return CoordReportLayout{
      .cell_scale_exp = static_cast<int>(middle.size()) + 2,
      .mask = "8," + prefix.substr(1) + std::string(static_cast<std::size_t>(width), '0') +
              middle + "_",
  };
}

bool items_match_formatted_coord_report_shape(const std::vector<DisplayItem>& items) {
  return formatted_coord_report_layout(items).has_value();
}

std::optional<std::string> formatted_coord_report_mask(const V2Program& program) {
  // A single shared register must not acquire two different meanings.
  std::optional<std::string> mask;
  const auto collect = [&](const auto& self, const V2Statement& statement) -> bool {
    if (statement.kind == "v2_show" && statement.items) {
      if (const auto layout = formatted_coord_report_layout(*statement.items)) {
        if (mask && *mask != layout->mask) return false;
        mask = layout->mask;
      }
    }
    for (const auto* block : {&statement.body, &statement.then_body, &statement.else_body})
      for (const auto& child : *block)
        if (!self(self, child)) return false;
    for (const auto& arm : statement.cases)
      if (arm.action && !self(self, *arm.action)) return false;
    return !statement.otherwise || self(self, *statement.otherwise);
  };
  for (const auto& statement : program.body)
    if (!collect(collect, statement)) return std::nullopt;
  for (const auto& rule : program.rules)
    for (const auto& statement : rule.body)
      if (!collect(collect, statement)) return std::nullopt;
  return mask;
}

bool program_uses_formatted_coord_report(const V2Program& program) {
  return formatted_coord_report_mask(program).has_value();
}

std::vector<std::string> display_scratch_register_names_for_program(
    const V2Program& program, bool defer_temporaries) {
  std::vector<std::string> names;
  LoweringContext shape;
  shape.defer_temporary_registers = defer_temporaries;
  for (const auto& rule : program.rules)
    shape.rules.emplace(rule.name, &rule);
  for (const V2Statement& statement : program.body)
    collect_display_scratch_register_names(shape, statement, names);
  for (const V2Rule& rule : program.rules) {
    for (const V2Statement& statement : rule.body)
      collect_display_scratch_register_names(shape, statement, names);
  }
  return names;
}

std::map<std::string, std::string> display_template_masks_for_program(const V2Program& program) {
  std::map<std::string, std::string> masks;
  for (const V2Statement& statement : program.body)
    collect_display_template_masks(statement, masks);
  for (const V2Rule& rule : program.rules)
    for (const V2Statement& statement : rule.body)
      collect_display_template_masks(statement, masks);
  return masks;
}

std::vector<std::string> display_template_mask_scratch_names_for_program(
    const V2Program& program) {
  std::vector<std::string> names;
  for (const auto& entry : display_template_masks_for_program(program))
    names.push_back(entry.first);
  return names;
}

std::vector<std::string> display_constant_preload_values_for_program(
    const LoweringContext& context, const V2Program& program) {
  std::vector<std::string> values;
  for (const V2Statement& statement : program.body)
    collect_display_constant_preload_values(context, statement, values);
  for (const V2Rule& rule : program.rules) {
    for (const V2Statement& statement : rule.body)
      collect_display_constant_preload_values(context, statement, values);
  }
  return values;
}

std::optional<std::string> collapse_literal_only_display(const std::vector<DisplayItem>& items) {
  return literal_only_display_text(items);
}

bool emit_display_literal_program_to_x(MachineEmitter& emitter,
                                       const DisplayLiteralProgram& program, int source_line,
                                       std::string comment) {
  if (program.kind == "kinv") {
    emitter.emit_number(program.digits);
    emitter.emit_op(0x3a, "К ИНВ", std::move(comment), source_line);
  } else if (program.kind == "xor") {
    emitter.emit_number(program.left);
    emitter.emit_op(0x0e, "В↑", comment + " x/y split", source_line);
    emitter.emit_number(program.right);
    emitter.emit_op(0x39, "К ⊕", std::move(comment), source_line);
  } else {
    return false;
  }
  if (program.negative)
    emitter.emit_op(0x0b, "/-/", "display literal sign", source_line);
  return true;
}

bool emit_direct_display_literal_program(MachineEmitter& emitter,
                                         const DisplayLiteralProgram& program, int source_line) {
  if (program.kind == "terminal-word") {
    emitter.emit_number(program.digits);
    emitter.emit_op(0x5f, "5F", "terminal word display", source_line);
    emitter.items.back().stop_disposition = StopDisposition::Terminal;
    return true;
  }
  if (program.kind == "error") {
    emitter.emit_error_stop(StopDisposition::Resumable, "К ÷", "show literal error",
                            source_line, true);
    emitter.emit_op(0x54, "К НОП", "show literal error padding", source_line, true);
    emitter.items.back().roles.push_back(kResumableErrorPaddingRole);
    return true;
  }
  if (!emit_display_literal_program_to_x(emitter, program, source_line,
                                         "display literal video bytes")) {
    return false;
  }
  emitter.emit_stop(StopDisposition::Resumable, "С/П", "show literal", source_line);
  return true;
}

bool emit_display_first_digit(LoweringContext& context, int cell, int source_line,
                              std::string comment) {
  if (cell >= 0 && cell <= 9) {
    context.emitter.emit_number(std::to_string(cell));
    if (!context.emitter.items.empty())
      context.emitter.items.back().comment = std::move(comment);
    return true;
  }
  if (cell >= 10 && cell <= 14) {
    // Only the second mantissa digit survives INV, fractional part and
    // the first-digit splice. Pi supplies a 1 there in a single cell.
    const int seed = 15 - cell;
    if (seed == 1)
      context.emitter.emit_op(0x20, "F π", comment, source_line);
    else
      context.emitter.emit_number("1" + std::to_string(seed));
    context.emitter.emit_op(0x3a, "К ИНВ", comment, source_line);
    context.emitter.emit_op(0x35, "К {x}", std::move(comment), source_line);
    return true;
  }
  context.diagnostics.push_back(Diagnostic{
      .severity = DiagnosticSeverity::Error,
      .code = "native-unsupported",
      .message = "Unsupported display first digit " + std::to_string(cell),
  });
  return false;
}

void emit_display_exponent(MachineEmitter& emitter, int exponent, int source_line,
                           std::string comment) {
  emitter.emit_op(0x0c, "ВП", comment, source_line);
  emit_open_display_exponent_digits(emitter, exponent, source_line, comment);
}

void emit_first_digit_splice(MachineEmitter& emitter, int source_line) {
  emitter.emit_op(0x14, "<->", "display first-cell splice", source_line);
  emitter.emit_op(0x54, "К НОП", "display first-cell splice", source_line, true);
  emitter.emit_op(0x0c, "ВП", "display first-cell splice", source_line);
}

bool emit_first_splice_display_literal_program(DisplayEmitApi& api, LoweringContext& context,
                                               const FirstSpliceDisplayLiteralProgram& program,
                                               const std::string& scratch, int source_line) {
  if (!emit_display_literal_program_to_x(api.emitter, program.body, source_line,
                                         "display literal video bytes body"))
    return false;
  api.emit_store(scratch, "display literal body scratch");

  if (program.first == 8) {
    api.emit_recall(scratch);
    api.emitter.items.back().comment = "display literal body scratch";
    if (program.negative)
      api.emitter.emit_op(0x0b, "/-/", "display literal sign", source_line);
    api.emitter.emit_op(0x54, "К НОП", "display literal first digit reuse", source_line, true);
    api.emitter.emit_op(0x0c, "ВП", "display literal first digit reuse", source_line);
    emit_open_display_exponent_digits(api.emitter, program.exponent, source_line, "display literal exponent");
    context.optimizations.push_back(OptimizationReport{
        .name = "display-literal-first-digit-reuse",
        .detail = "Reused the literal body's leading 8 while restoring X2.",
    });
    return true;
  }

  if (program.first == 10 && program.second.has_value() && *program.second == 10) {
    api.emitter.emit_op(0x35, "К {x}", "display literal first digit from body", source_line);
    api.emit_recall(scratch);
    api.emitter.items.back().comment = "display literal body scratch";
    if (program.negative)
      api.emitter.emit_op(0x0b, "/-/", "display literal sign", source_line);
    emit_first_digit_splice(api.emitter, source_line);
    emit_open_display_exponent_digits(api.emitter, program.exponent, source_line, "display literal exponent");
    context.optimizations.push_back(OptimizationReport{
        .name = "display-literal-minus-source-reuse",
        .detail = "Derived a leading '-' from the literal body's fractional tail.",
    });
    return true;
  }

  if (!emit_display_first_digit(context, program.first, source_line, "display literal first digit"))
    return false;
  api.emit_recall(scratch);
  api.emitter.items.back().comment = "display literal body scratch";
  if (program.negative)
    api.emitter.emit_op(0x0b, "/-/", "display literal sign", source_line);
  emit_first_digit_splice(api.emitter, source_line);
  emit_open_display_exponent_digits(api.emitter, program.exponent, source_line, "display literal exponent");
  return true;
}

namespace {

// Keep the ordinary glyph for B whenever the label is already valid.
// A word such as BEEr needs the alternative seven-segment spelling.
std::string display_label_text(std::string text) {
  if (text.find('r') != std::string::npos && !display_literal_cells(text)) {
    std::replace(text.begin(), text.end(), 'B', '8');
    std::replace(text.begin(), text.end(), 'r', 'D');
  }
  return text;
}

// A field occupies the same columns before and after instruction selection.
// The decimal point sets the display order and consumes no column.
struct DisplayColumns {
  const DisplayItem* item;
  int start;
  int width;
};

struct DisplayLayout {
  std::vector<int> cells;
  std::vector<DisplayColumns> fields;
  int point = -1;
  bool spaces = false;
  bool fixed = false;
  bool text = false;
  bool expression = false;
};

int field_width(const LoweringContext& context, const DisplayItem& item) {
  if (item.width)
    return *item.width;
  if (const auto bounds = decimal_display_field_bounds(context, item.name)) {
    const auto magnitude = std::max(std::abs(static_cast<long long>(bounds->first)),
                                    std::abs(static_cast<long long>(bounds->second)));
    return static_cast<int>(std::to_string(magnitude).size());
  }
  return 1;
}

bool load_display_mask(DisplayEmitApi& api, std::vector<int> cells, int line,
                       const std::string& accumulator = {}) {
  // K INV supplies F in all omitted columns. An explicit trailing
  // zero selects XOR and keeps the units (and later fields) intact.
  if (cells.size() < 8 && cells.back() == 15)
    cells.push_back(0);
  const auto word = display_cells_literal(cells);
  if (const auto reg = api.ensure_preloaded_number(word)) {
    api.emit_recall(*reg);
    return true;
  }
  const auto raw = display_literal_program_from_cells(cells, false);
  // Constructing a missing mask inline uses the stack. Preserve the
  // packed digits across that calculation when they are still in X.
  if (!accumulator.empty())
    api.emit_store(accumulator, "save display columns");
  if (!raw || !emit_display_literal_program_to_x(api.emitter, *raw, line, "display mask"))
    return false;
  if (!accumulator.empty())
    api.emit_recall(accumulator);
  return true;
}

struct DisplayPadding {
  int start;
  int width;
  std::string value;
  // A literal blank run has no digits. A field uses only the masks its
  // range can need, e.g. two masks for a 0..99 counter formatted as :7.
  int least = 0;
  int most = 0;
};

bool pad_display_field(DisplayEmitApi& api, const DisplayPadding& field,
                       const std::map<int, std::string>& prefix, const std::string& body,
                       int line) {
  const auto& [start, width, value, least, most] = field;
  if (least >= width)
    return true;
  auto& emitter = api.emitter;
  const auto padded = emitter.fresh_label("display_spaces_done");
  const auto merge = emitter.fresh_label("display_spaces_merge");
  // A zero in the first field only hides spaces up to the first visible
  // digit. Subsequent fields still need their own alignment.
  if (!prefix.empty()) {
    const auto visible = emitter.fresh_label("display_visible_prefix");
    const auto stop = prefix.lower_bound(start);
    for (auto p = prefix.begin(); p != stop; ++p) {
      api.emit_recall(p->second);
      if (std::next(p) == stop)
        emitter.emit_jump(0x57, "F x!=0", padded, "omit leading spaces", line);
      else
        emitter.emit_jump(0x5e, "F x=0", visible, "visible prefix", line);
    }
    emitter.emit_label(visible, {.hidden = true});
  }
  std::vector<std::string> labels;
  for (int n = least; n < most; ++n) {
    labels.push_back(emitter.fresh_label("display_spaces"));
    api.emit_recall(value);
    api.emit_display_scale(std::to_string(decimal_power10(n)), line);
    emitter.emit_op(0x11, "-", "display space threshold", line);
    emitter.emit_jump(0x59, "F x>=0", labels.back(), "short display field", line);
  }
  for (int n = most; n >= least; --n) {
    if (n < most)
      emitter.emit_label(labels.at(static_cast<std::size_t>(n - least)), {.hidden = true});
    if (n == width) {
      emitter.emit_jump(0x51, "БП", padded, "full display field", line);
      continue;
    }
    std::vector<int> cells(static_cast<std::size_t>(start + width - n), 0);
    cells.front() = 8;
    std::fill(cells.begin() + start, cells.end(), 15);
    if (!load_display_mask(api, std::move(cells), line))
      return false;
    if (n > least)
      emitter.emit_jump(0x51, "БП", merge, "merge padding", line);
  }
  emitter.emit_label(merge, {.hidden = true});
  api.emit_recall(body);
  emitter.emit_op(0x38, "К ∨", "right-align with spaces", line);
  api.emit_store(body, "padded display columns");
  emitter.emit_label(padded, {.hidden = true});
  return true;
}

bool emit_compact_zero_prefix(DisplayEmitApi& api, const DisplayLayout& layout,
                              const std::string& first_value, const std::string& body,
                              const std::string& splice, const std::string& done, int line) {
  auto& emitter = api.emitter;
  const int width = static_cast<int>(layout.cells.size());
  const int point = layout.point < 0 ? width : layout.point;
  const auto paint = emitter.fresh_label("fields_paint");
  api.emit_store(body, "unmasked display digits");
  api.emit_recall(first_value);
  emitter.emit_jump(0x5e, "F x=0", paint, "nonempty display prefix", line);
  api.emit_recall(body);
  if (std::ranges::any_of(layout.cells.begin() + 1, layout.cells.end(),
                          [](int cell) { return cell != 0 && cell != 15; })) {
    auto compact = layout.cells;
    std::replace(compact.begin(), compact.end(), 15, 0);
    if (!load_display_mask(api, std::move(compact), line, body))
      return false;
    emitter.emit_op(0x38, "К ∨", "compact display prefix", line);
    api.emit_store(body, "display columns");
    emitter.emit_jump(0x51, "БП", splice, "omit leading blanks", line);
  } else {
    api.emit_number_or_preload(std::to_string(9 * decimal_power10(width - 1)), "display anchor",
                               line);
    emitter.emit_op(0x11, "-", "drop display anchor", line);
    if (point < width) {
      api.emit_display_scale(std::to_string(decimal_power10(width - point)), line);
      emitter.emit_op(0x13, "/", "compact fraction", line);
      if (point == layout.fields.front().width) {
        const auto zero = api.ensure_preloaded_number("A.0E0");
        if (!zero)
          return false;
        api.emit_recall(*zero);
        emitter.emit_op(0x10, "+", "retain the zero before the decimal point", line, true);
      }
    }
    emitter.emit_jump(0x51, "БП", done, "compact numeric display", line);
  }
  emitter.emit_label(paint, {.hidden = true});
  api.emit_recall(body);
  return true;
}

// Construct a video word with an anchor in the first position. OR merges
// only its seven remaining cells. The first digit is restored separately.
bool paint_fields(DisplayEmitApi& api, LoweringContext& context, DisplayLayout layout, int line) {
  auto& emitter = api.emitter;
  const auto body = display_template_value_scratch_name("fields");
  const std::string leader = "__display_fields_leader";
  if (!api.ensure_hidden_register(body) || !api.ensure_hidden_register(leader))
    return false;
  const int width = static_cast<int>(layout.cells.size());
  const int point = layout.point < 0 ? width : layout.point;
  const auto scale = [&](int digits) {
    if (digits > 0) {
      api.emit_display_scale(std::to_string(decimal_power10(digits)), line);
      emitter.emit_op(0x12, "*", "shift display columns", line);
    }
  };
  const bool initial_source = !layout.fields.empty() && layout.fields.front().start == 0;
  if (!initial_source) {
    if (!emit_display_first_digit(context, layout.cells.front(), line, "display prefix"))
      return false;
    api.emit_store(leader, "display prefix");
  }
  // F means a blank only inside a mantissa. Normalizing a leading F
  // can corrupt the program counter on resume. If the first field is
  // zero, omit leading blanks just as on a compact numeric screen.
  bool guard = false;
  std::string first_value = leader;
  if (initial_source) {
    const auto& first = layout.fields.front();
    const auto marker =
        std::find_if(layout.cells.begin(), layout.cells.end(), [](int cell) { return cell != 0; });
    const auto before_marker = [&](const DisplayColumns& f) {
      return f.start > 0 && f.width > 1 && f.item->pad == "space" &&
             f.start < marker - layout.cells.begin();
    };
    guard = ((marker != layout.cells.end() && *marker == 15) ||
             std::ranges::any_of(layout.fields, before_marker)) &&
            display_source_can_be_zero(context, *first.item);
    if (guard && first.width > 1) {
      first_value = "__display_fields_first";
      if (!api.ensure_hidden_register(first_value))
        return false;
    }
  }
  const bool compact_fraction = guard && point < width;
  std::vector<DisplayPadding> blanks;
  std::map<int, std::string> prefix;
  int marker_column = 0;
  if (guard && !compact_fraction) {
    prefix.emplace(0, first_value);
    // Defer blanks that could normalize into the leading cell. Once a
    // fixed nonzero glyph is present, all later spaces are safe.
    while (marker_column < width) {
      const auto cell = static_cast<std::size_t>(marker_column);
      if (layout.cells[cell] != 0 && layout.cells[cell] != 15)
        break;
      if (layout.cells[cell] == 15) {
        const int start = marker_column;
        while (marker_column < width && layout.cells[static_cast<std::size_t>(marker_column)] == 15)
          layout.cells[static_cast<std::size_t>(marker_column++)] = 0;
        blanks.push_back({.start = start, .width = marker_column - start});
      } else {
        ++marker_column;
      }
    }
  }
  layout.cells.front() = 8;
  bool packed = false;
  int end = 1;
  for (const auto& field : layout.fields) {
    const DisplayItem& item = *field.item;
    const bool need_spaces = field.start > 0 && item.pad == "space" && field.width > 1;
    if (field.start > 0) {
      if (!packed)
        emitter.emit_number("9");
      scale(field.start + field.width - end);
    }
    const bool save_prefix = field.start > 0 && item.expr.has_value();
    if (save_prefix)
      api.emit_store(body, "save preceding display fields");
    if (!api.lower_display_item_to_x(item, "display value"))
      return false;
    const bool prefix_value = field.start > 0 && field.start < marker_column;
    if (need_spaces || prefix_value) {
      std::string reg = item.name;
      if (item.expr || !context.register_index_by_name.contains(reg)) {
        reg = "__display_spaces_" + std::to_string(field.start);
        if (!api.ensure_hidden_register(reg))
          return false;
        api.emit_store(reg, "save display value");
      }
      if (prefix_value)
        prefix.emplace(field.start, reg);
      if (need_spaces) {
        DisplayPadding pad{.start = field.start,
                           .width = field.width,
                           .value = reg,
                           .least = 1,
                           .most = field.width};
        if (const auto bounds = decimal_display_field_bounds(context, item.name);
            bounds && bounds->first >= 0) {
          pad.least = static_cast<int>(std::to_string(bounds->first).size());
          pad.most = static_cast<int>(std::to_string(bounds->second).size());
        }
        blanks.push_back(std::move(pad));
      }
    }
    if (save_prefix)
      api.emit_recall(body);
    if (field.start == 0) {
      if (field.width == 1) {
        api.emit_store(leader, "display first digit");
        continue;
      }
      if (guard)
        api.emit_store(first_value, "save first field before padding");
      // Split once, without applying the MK-61 [x] operation to a draw.
      api.emit_store(body, "save first field");
      api.emit_display_scale(std::to_string(decimal_power10(field.width - 1)), line);
      emitter.emit_op(0x13, "/", "first display digit", line);
      emitter.emit_op(0x0e, "В↑", "copy first field", line, true);
      emitter.emit_op(0x35, "К {x}", "remaining digits", line);
      emitter.emit_op(0x11, "-", "first display digit", line);
      api.emit_store(leader, "display first digit");
      emitter.emit_number("9");
      emitter.emit_op(0x14, "<->", "anchor before first field", line);
      emitter.emit_op(0x11, "-", "replace first digit", line);
      scale(field.width - 1);
      api.emit_recall(body);
    }
    emitter.emit_op(0x10, "+", "append display field", line);
    packed = true;
    end = field.start + field.width;
  }
  if (!packed)
    emitter.emit_number("9");
  scale(width - end);
  const auto done = emitter.fresh_label("fields_done");
  const auto splice = emitter.fresh_label("fields_splice");
  if (compact_fraction &&
      !emit_compact_zero_prefix(api, layout, first_value, body, splice, done, line))
    return false;
  if (std::ranges::any_of(layout.cells.begin() + 1, layout.cells.end(),
                          [](int cell) { return cell != 0; })) {
    if (!load_display_mask(api, layout.cells, line, body))
      return false;
    emitter.emit_op(0x38, "К ∨", "display fixed columns", line);
  } else {
    // Blue operations set order zero. Scaling a decimal anchor alone
    // to the same order avoids reserving a blank mask in a register.
    api.emit_display_scale(std::to_string(decimal_power10(width - 1)), line);
    emitter.emit_op(0x13, "/", "normalize display columns", line);
  }
  api.emit_store(body, "display columns");

  const std::map<int, std::string> unconditional;
  for (const auto& pad : blanks) {
    if (!pad_display_field(api, pad, pad.start < marker_column ? prefix : unconditional, body,
                           line))
      return false;
  }
  if (compact_fraction)
    emitter.emit_label(splice, {.hidden = true});
  api.emit_recall(leader);
  api.emit_recall(body);
  emit_first_digit_splice(emitter, line);
  emit_open_display_exponent_digits(emitter, point - 1, line, "display exponent");
  if (compact_fraction)
    emitter.emit_label(done, {.hidden = true});
  emitter.emit_stop(api.stop_disposition, "С/П", "show formatted fields", line);
  return true;
}

// Decompose each video nibble into decimal operands. The last decimal
// position is reserved for the input so addition cannot carry into a glyph.
std::optional<std::pair<std::string, std::string>>
dynamic_line_operands(const LoweringContext& context, const std::vector<DisplayItem>& items) {
  if (items.size() != 2U || items.front().kind != "literal" ||
      items.back().kind != "source" || items.back().width.value_or(1) != 1 ||
      !is_one_digit_display_source(context, items.back()))
    return std::nullopt;
  const auto prefix = normalize_display_template_literal(items.front().text);
  if (!prefix.starts_with("8.") || prefix.find('.', 2) != std::string::npos)
    return std::nullopt;
  const auto cells = display_literal_mantissa_cells(prefix.substr(2));
  if (!cells || cells->empty() || cells->size() > 6U ||
      std::none_of(cells->begin(), cells->end(), [](int code) { return code > 9; }))
    return std::nullopt;
  std::string left = "9", right = "1";
  for (int code : *cells) {
    left += static_cast<char>('0' + (code & 8));
    right += static_cast<char>('0' + (code & 7));
  }
  return std::pair{left + '0', right + '0'};
}

} // namespace

std::optional<bool> lower_formatted_fields(DisplayEmitApi& api, LoweringContext& context,
                                           const std::vector<DisplayItem>& items, int line) {
  if (items.empty() || (items.size() == 1 && items.front().kind != "literal") ||
      (context.uses_formatted_coord_report && items_match_formatted_coord_report_shape(items)) ||
      dynamic_line_operands(context, items) || looks_like_mantissa_exponent_display_template(items))
    return std::nullopt;
  const auto fail = [&](const std::string& message) {
    context.diagnostics.push_back(
        Diagnostic{.severity = DiagnosticSeverity::Error,
                   .code = "display-width",
                   .message = message + " at line " + std::to_string(line)});
    return false;
  };
  DisplayLayout layout;
  for (const auto& item : items) {
    if (item.kind == "source") {
      const auto width = field_width(context, item);
      layout.fixed |= item.pad.has_value();
      layout.expression |=
          item.expr.has_value() || !decimal_display_field_bounds(context, item.name);
      layout.spaces |= !layout.cells.empty() && item.pad == "space" && width > 1;
      layout.fields.push_back({&item, static_cast<int>(layout.cells.size()), width});
      layout.cells.resize(layout.cells.size() + static_cast<std::size_t>(width), 0);
    } else {
      const auto text = normalize_display_literal_text(display_label_text(item.text));
      if (!text)
        return std::nullopt;
      for (char ch : *text) {
        if (ch == '.' || ch == ',') {
          if (layout.point >= 0)
            return std::nullopt;
          layout.point = static_cast<int>(layout.cells.size());
          continue;
        }
        const auto cells = display_literal_mantissa_cells(std::string(1, ch));
        if (!cells || cells->empty())
          return std::nullopt;
        layout.fixed |= layout.point >= 0;
        layout.text |= cells->front() > 9;
        layout.cells.push_back(cells->front());
      }
    }
  }
  const int width = static_cast<int>(layout.cells.size());
  if (width > 8 && (!layout.fields.empty() || layout.fixed))
    return fail("Display fields exceed the eight digits of the MK-61");
  if (width < 2 || width > 8)
    return std::nullopt;
  const bool decimal = layout.point > 0 && layout.point < width;
  const bool leading_zeros = items.front().pad == "zero" && items.front().width.value_or(1) > 1;
  const bool blank = std::ranges::find(layout.cells, 15) != layout.cells.end();
  // A quoted fraction such as "0.02" needs the same raw A prefix as
  // a zero-padded integer. The order is the number of integer places.
  if (decimal && layout.fields.empty() && !layout.text && layout.cells.front() == 0 &&
      layout.cells.back() != 0) {
    auto number = display_cells_literal(layout.cells);
    number.insert(static_cast<std::size_t>(layout.point), 1, '.');
    api.emitter.emit_number(number);
    const auto first = DisplayItem{.kind = "literal", .text = number, .width = layout.point};
    return emit_zero_padded_decimal_display(api, context, layout.point, first, line);
  }
  const bool video = layout.spaces || layout.text || decimal;
  if (video &&
      (leading_zeros || (items.front().kind == "literal" && items.front().text.starts_with("0")))) {
    const auto bounds = decimal_display_field_bounds(context, items.front().name);
    if (!bounds || bounds->first < decimal_power10(items.front().width.value_or(1) - 1))
      return fail("The MK-61 drops leading zeroes on a mixed display. Add a visible prefix or omit "
                  "zero padding on the first field");
  }
  const bool wide_first = layout.text && items.front().kind == "source" &&
                          layout.fields.front().width > 1 &&
                          !plan_variable_leading_display_mask_template(context, items);
  const bool safe_blanks =
      blank && items.front().kind == "source" && display_source_can_be_zero(context, items.front());
  // Only a list of ordinary fields and one decimal point can use
  // the packed decimal path. A label, a literal integer part or an
  // internal space must keep its cells even when all widths are inferred.
  const bool mixed_decimal = decimal && (layout.text || items.front().kind == "literal");
  if (!layout.spaces && !(blank && layout.fields.empty()) && !(decimal && layout.fixed) &&
      !mixed_decimal &&
      !(layout.text && (wide_first || leading_zeros || layout.expression || safe_blanks)))
    return std::nullopt;
  // Keep the comma of a compact 8.xxx label in the same position when
  // its numeric suffix needs a computed value or space padding.
  if (layout.point < 0 && width < 8 && layout.text && layout.cells.front() == 8 &&
      items.size() == 2 && items.front().kind == "literal" && items.back().kind == "source")
    layout.point = 1;
  // A nonzero blank beyond the fraction prevents the ROM from dropping
  // its trailing zeroes. It is invisible on the indicator.
  if (layout.point > 0 && layout.point < width && layout.cells.back() == 0) {
    if (width == 8)
      return fail("Fixed fractional digits need a spare display cell for a trailing blank");
    layout.cells.push_back(15);
  }
  return paint_fields(api, context, std::move(layout), line);
}

bool emit_zero_padded_decimal_display(DisplayEmitApi& api, LoweringContext& context, int width,
                                      const DisplayItem& first, int source_line) {
  if (width > 8) {
    context.diagnostics.push_back(
        Diagnostic{.severity = DiagnosticSeverity::Error,
                   .code = "display-width",
                   .message = "A zero-padded numeric display fits at most eight digits at line " +
                              std::to_string(source_line)});
    return false;
  }
  // With the raw digit A in X, the MK-61 adds 2 + A00 as 002. Order matters.
  // A leading 6..9 would carry, so bypass the addition for full-width
  // numbers unless the declared range rules out that carry.
  const auto bounds = decimal_display_field_bounds(context, first.name);
  const int place = decimal_power10(*first.width - 1);
  const bool fixed_zero = first.kind == "literal" && first.text.starts_with("0");
  const bool nonnegative = fixed_zero || (bounds && bounds->first >= 0);
  const bool needs_guard = !fixed_zero && (!bounds || bounds->second >= 6 * place);
  auto& emitter = api.emitter;
  const auto stop = emitter.fresh_label("padded_display");
  if (!bounds || bounds->first < place) {
    const auto mask = api.ensure_preloaded_number("A.0E" + std::to_string(width - 1));
    if (!mask) {
      context.diagnostics.push_back(
          Diagnostic{.severity = DiagnosticSeverity::Error,
                     .code = "display-register",
                     .message = "Leading zero padding needs a free register"});
      return false;
    }
    if (!nonnegative)
      emitter.emit_jump(0x59, "F x>=0", stop, "display signed value", source_line);
    if (needs_guard) {
      emitter.emit_op(0x0e, "В↑", "preserve display digits", source_line, true);
      const auto limit = std::to_string(decimal_power10(width - 1));
      if (const auto reg = api.ensure_preloaded_number(limit))
        api.emit_recall(*reg);
      else
        api.emit_number_or_preload(limit, "display width", source_line);
      emitter.emit_op(0x11, "-", "display width check", source_line);
      const auto pad = emitter.fresh_label("pad_digits");
      emitter.emit_jump(0x59, "F x>=0", pad, "short field", source_line);
      emitter.emit_op(0x14, "<->", "full-width field", source_line);
      emitter.emit_jump(0x51, "БП", stop, "skip leading zeroes", source_line);
      emitter.emit_label(pad, {.hidden = true});
      emitter.emit_op(0x14, "<->", "short field", source_line);
    }
    api.emit_recall(*mask);
    emitter.emit_op(0x10, "+", "preserve leading zeroes", source_line, true);
    context.optimizations.push_back(OptimizationReport{
        .name = "display-leading-zero-padding",
        .detail = "Preserved leading zeroes in a " + std::to_string(width) + "-digit display."});
  }
  emitter.emit_label(stop, {.hidden = true});
  emitter.emit_stop(api.stop_disposition, "С/П", "show padded digits", source_line);
  return true;
}

bool lower_decimal_point_display_statement(DisplayEmitApi& api, LoweringContext& context,
                                           const std::vector<DisplayItem>& items,
                                           const std::string& display_name, int source_line) {
  int dot_index = -1;
  for (std::size_t index = 0; index < items.size(); ++index) {
    const DisplayItem& item = items.at(index);
    if (item.kind == "literal" && trim_ascii(item.text) == ".") {
      if (dot_index != -1)
        return false;
      dot_index = static_cast<int>(index);
      continue;
    }
    if (item.kind != "source" || (item.expr && !item.width))
      return false;
  }
  if (dot_index <= 0 || dot_index == static_cast<int>(items.size()) - 1)
    return false;

  std::vector<DecimalDisplayField> integer_fields;
  std::vector<DecimalDisplayField> fractional_fields;
  int fractional_width = 0;
  for (std::size_t index = 0; index < items.size(); ++index) {
    if (static_cast<int>(index) == dot_index)
      continue;
    const auto& item = items.at(index);
    // An expression materialized in a temporary still carries its inferred
    // width. Only explicit padding requests a fixed fractional display.
    const std::optional<DecimalDisplayField> measured =
        item.width && !item.pad ? std::optional(DecimalDisplayField{&item, *item.width})
                                : measure_decimal_display_field(context, item);
    if (!measured.has_value())
      return false;
    if (static_cast<int>(index) < dot_index) {
      integer_fields.push_back(*measured);
    } else {
      fractional_fields.push_back(*measured);
      fractional_width += measured->width;
    }
  }
  if (fractional_width == 0)
    return false;

  if (integer_fields.size() == 1U) {
    if (!lower_packed_decimal_display_fields(api, fractional_fields, display_name, source_line))
      return false;
    api.emit_display_scale(std::to_string(decimal_power10(fractional_width)), source_line);
    api.emitter.emit_op(0x13, "/", "display " + display_name + " decimal point", source_line);
    if (!api.lower_display_item_to_x(*integer_fields.front().item,
                                     "display " + display_name + " integer part"))
      return false;
    const std::string append_comment = display_name == "decimal-point display"
                                           ? "decimal-point display append"
                                           : "display " + display_name + " integer append";
    api.emitter.emit_op(0x10, "+", append_comment,
                        source_line);
  } else {
    std::vector<DecimalDisplayField> fields = integer_fields;
    fields.insert(fields.end(), fractional_fields.begin(), fractional_fields.end());
    if (!lower_packed_decimal_display_fields(api, fields, display_name, source_line))
      return false;
    api.emit_display_scale(std::to_string(decimal_power10(fractional_width)), source_line);
    api.emitter.emit_op(0x13, "/", "display " + display_name + " decimal point", source_line);
  }
  api.emitter.emit_stop(api.stop_disposition, "С/П", "show " + display_name, source_line);
  context.optimizations.push_back(OptimizationReport{
      .name = "decimal-point-display",
      .detail = "Displayed screen " + display_name + " as a fixed-point number with " +
                std::to_string(fractional_width) + " fractional digit(s).",
  });
  return true;
}

bool lower_dynamic_line_report_display_statement(DisplayEmitApi& api, LoweringContext& context,
                                                 const std::vector<DisplayItem>& items,
                                                 int source_line) {
  if (!machine_supports(mk61_profile(), "display-bytes"))
    return false;
  const auto operands = dynamic_line_operands(context, items);
  if (!operands) return false;
  const DisplayItem& source = items.back();

  if (!api.lower_display_item_to_x(source, "display dynamic line report source"))
    return false;
  api.emitter.emit_op(0x0e, "В↑", "display dynamic line report source", source_line);
  api.emit_number_or_preload(operands->first, std::nullopt, source_line);
  api.emitter.emit_op(0x14, "<->", "display dynamic line report digit operand order", source_line);
  api.emitter.emit_op(0x10, "+", "display dynamic line report digit", source_line);
  api.emitter.emit_op(0x0e, "В↑", "display dynamic line report right value", source_line);
  api.emit_number_or_preload(operands->second, std::nullopt, source_line);
  api.emitter.emit_op(0x14, "<->", "display dynamic line report operand order", source_line);
  api.emitter.emit_op(0x39, "К ⊕", "display dynamic line report video bytes", source_line);
  api.emitter.emit_stop(api.stop_disposition, "С/П", "show dynamic line report",
                        source_line);
  context.optimizations.push_back(OptimizationReport{
      .name = "screen-dynamic-line-report-lowering",
      .detail = "Lowered screen at line " + std::to_string(source_line) +
                " as a dynamic " + items.front().text + "n calculator line report.",
  });
  return true;
}

bool lower_floor_packed_row_display_statement(DisplayEmitApi& api, LoweringContext& context,
                                              const std::vector<DisplayItem>& items,
                                              const std::string& display_name, int source_line) {
  if (items.size() != 3U)
    return false;
  const DisplayItem& floor = items.at(0);
  const DisplayItem& separator = items.at(1);
  const DisplayItem& row = items.at(2);
  if (floor.kind != "source" || floor.expr.has_value() || separator.kind != "literal" ||
      separator.text != "." || row.kind != "source" || row.width.has_value()) {
    return false;
  }
  const auto floor_it = context.state_fields.find(floor.name);
  const auto row_it =
      row.expr.has_value() ? context.state_fields.end() : context.state_fields.find(row.name);
  if (floor_it == context.state_fields.end() ||
      (!row.expr.has_value() && row_it == context.state_fields.end()))
    return false;
  const V2StateField& floor_field = *floor_it->second;
  const int floor_min = floor_field.min.value_or(0);
  const int floor_max = floor_field.max.value_or(floor_min);
  const int floor_width = floor.width.value_or(std::max(
      1,
      static_cast<int>(std::to_string(std::max(std::abs(floor_min), std::abs(floor_max))).size())));
  if (floor_width != 1 || floor_min < 0 || floor_max > 9)
    return false;
  if (!row.expr.has_value()) {
    const V2StateField& row_field = *row_it->second;
    if (row_field.type != "packed")
      return false;
  }

  if (row.expr.has_value()) {
    std::optional<std::string> indexed_row_key;
    if (row.expr->kind == "indexed") {
      const std::string key = ::mkpro::core::bank_member_key(row.expr->base, row.expr->field);
      if (context.state_banks.contains(key))
        indexed_row_key = key;
    }
    if (!api.lower_expression_to_x(*row.expr))
      return false;
    if (!api.emitter.items.empty() && !api.emitter.items.back().comment.has_value())
      api.emitter.items.back().comment = "display packed row expression";
    api.emit_recall(floor.name);
    api.emitter.items.back().comment = "display " + display_name + " floor";
    api.emitter.emit_op(0x14, "<->", "display packed row expression merge", source_line);
    api.emitter.emit_op(0x0e, "В↑", "display packed row expression copy", source_line);
    api.emitter.emit_op(0x25, "F reverse", "display packed row expression rotate", source_line);
    api.emitter.emit_op(0x14, "<->", "display packed row floor restore", source_line);
    if (indexed_row_key.has_value()) {
      context.optimizations.push_back(OptimizationReport{
          .name = "indexed-packed-row-table",
          .detail = "Read " + *indexed_row_key + "[" + floor.name +
                    "] through indirect memory for a packed-row display.",
      });
    }
  } else {
    api.emit_recall(floor.name);
    api.emitter.items.back().comment = "display " + display_name + " floor";
    api.emit_recall(row.name);
    api.emitter.items.back().comment = "display " + display_name + " packed row";
    api.emitter.emit_op(0x14, "<->", "display packed row floor merge", source_line);
  }
  api.emitter.emit_op(0x25, "F reverse", "display packed row preserve", source_line);
  api.emitter.emit_op(0x0c, "ВП", "display packed row restore", source_line);
  api.emitter.emit_stop(api.stop_disposition, "С/П", "show " + display_name, source_line);
  context.optimizations.push_back(OptimizationReport{
      .name =
          row.expr.has_value() ? "floor-packed-row-expression-display" : "floor-packed-row-display",
      .detail = row.expr.has_value()
                    ? "Spliced one-digit floor into a packed row expression display."
                    : "Spliced one-digit floor into a packed row display.",
  });
  return true;
}

bool lower_mantissa_exponent_display_statement(DisplayEmitApi& api, LoweringContext& context,
                                               const std::vector<DisplayItem>& items,
                                               const std::string& display_name, int source_line) {
  const std::optional<MantissaExponentTemplate> template_plan =
      plan_mantissa_exponent_template(context, items);
  if (!template_plan.has_value())
    return false;

  const std::string value_scratch = display_template_value_scratch_name(display_name);
  const std::string loop_scratch = display_template_loop_scratch_name(display_name);
  const std::string mask_scratch = display_template_mask_scratch_name(display_name);
  if (!api.ensure_hidden_register(value_scratch) || !api.ensure_hidden_register(loop_scratch) ||
      !api.ensure_hidden_register(mask_scratch)) {
    return false;
  }
  const std::optional<std::pair<int, std::string>> loop_opcode =
      display_loop_opcode(api.register_text_for(loop_scratch));
  if (!loop_opcode.has_value())
    return false;

  for (std::size_t i = 0; i < template_plan->fields.size(); ++i) {
    const auto& field = template_plan->fields.at(i);
    const auto role = i == 0 ? std::string("score") : i == 1 ? std::string("total")
                                                            : "field " + std::to_string(i + 1);
    if (!api.lower_display_item_to_x(*field.item, "display " + display_name + " " + role))
      return false;
    api.emit_display_scale(std::to_string(decimal_power10(field.places)), source_line);
    api.emitter.emit_op(0x13, "/", "display template " + role + " shift", source_line);
    if (i != 0)
      api.emitter.emit_op(0x10, "+", "display template " + role + " append", source_line);
  }
  api.emitter.emit_op(0x09, "9", "display template numeric anchor", source_line);
  api.emitter.emit_op(0x10, "+", "display template numeric body", source_line);
  api.emit_recall(mask_scratch);
  api.emitter.items.back().comment = "display " + display_name + " separator mask";
  api.emitter.emit_op(0x38, "К ∨", "display template body merge", source_line);
  // The static mask has zeroes in all numeric columns. For a space-padded
  // field, blank exactly those higher places for which value < 10^place.
  // The two OR operands set one nibble to 8 | 7 (the blank glyph) without
  // modifying any other column. Both paths rejoin with the body in Y.
  for (const auto& field : template_plan->fields) {
    if (field.item->pad != "space" || *field.item->width < 2)
      continue;
    const auto done = api.emitter.fresh_label("display_padding_done");
    for (int place = *field.item->width - 1; place > 0; --place) {
      if (!api.lower_display_item_to_x(*field.item, "display padding value"))
        return false;
      api.emit_display_scale(std::to_string(decimal_power10(place)), source_line);
      api.emitter.emit_op(0x11, "-", "display padding threshold", source_line);
      api.emitter.emit_jump(0x5c, "F x<0", done, "display significant digit", source_line);
      api.emitter.emit_op(0x14, "X↔Y", "display padding body", source_line);
      const std::string offset(static_cast<std::size_t>(field.places - place - 1), '0');
      api.emitter.emit_number("8" + offset + "8");
      api.emitter.emit_op(0x38, "К ∨", "display blank high bit", source_line);
      api.emitter.emit_number("1" + offset + "7");
      api.emitter.emit_op(0x38, "К ∨", "display blank low bits", source_line);
    }
    api.emitter.emit_op(0x14, "X↔Y", "display padded body to Y", source_line);
    api.emitter.emit_label(done, {.hidden = true});
    api.emitter.emit_op(0x14, "X↔Y", "display padded body", source_line);
  }
  api.emit_store(value_scratch, "display " + display_name + " body");

  const std::string exponent_zero_label = api.emitter.fresh_label("display_exponent_zero");
  const bool exponent_can_be_zero = display_source_can_be_zero(context, *template_plan->exponent);
  if (!api.lower_display_item_to_x(*template_plan->exponent,
                                   "display " + display_name + " exponent"))
    return false;
  if (exponent_can_be_zero) {
    api.emitter.emit_jump(0x57, "F x!=0", exponent_zero_label, "display template zero exponent",
                          source_line);
  }
  api.emit_store(loop_scratch, "display " + display_name + " exponent counter");
  api.emit_recall(value_scratch);
  api.emitter.items.back().comment = "display " + display_name + " body";

  const std::string loop_label = api.emitter.fresh_label("display_exponent_loop");
  api.emitter.emit_label(loop_label, {.hidden = true});
  api.emitter.emit_op(0x0c, "ВП", "display template exponent entry", source_line);
  api.emitter.emit_op(0x01, "1", "display template exponent digit", source_line);
  api.emitter.emit_op(0x0b, "/-/", "display template exponent sign", source_line);
  api.emitter.emit_jump(loop_opcode->first, loop_opcode->second, loop_label,
                        "display template exponent loop", source_line);
  api.emitter.items.back().logical_register_name = loop_scratch;
  api.emit_store(value_scratch, "display " + display_name + " exponent body");

  if (exponent_can_be_zero)
    api.emitter.emit_label(exponent_zero_label, {.hidden = true});

  if (!api.lower_display_item_to_x(*template_plan->leader, "display " + display_name + " leader"))
    return false;
  api.emit_recall(value_scratch);
  api.emitter.items.back().comment = "display " + display_name + " body";
  api.emitter.emit_op(0x14, "<->", "display template leader merge", source_line);
  api.emitter.emit_op(0x54, "К НОП", "display template leader preserve", source_line, true);
  api.emitter.emit_op(0x0c, "ВП", "display template leader restore", source_line);
  api.emitter.emit_stop(api.stop_disposition, "С/П", "show " + display_name, source_line);
  context.optimizations.push_back(OptimizationReport{
      .name = "display-byte-x2-lowering",
      .detail = "Built literal-separated screen " + display_name +
                " through a mantissa/exponent video template.",
  });
  return true;
}

bool lower_variable_leading_display_mask_statement(DisplayEmitApi& api, LoweringContext& context,
                                                   const std::vector<DisplayItem>& items,
                                                   const std::string& display_name,
                                                   int source_line) {
  const std::optional<VariableLeadingDisplayMaskTemplate> template_plan =
      plan_variable_leading_display_mask_template(context, items);
  if (!template_plan.has_value())
    return false;

  const std::optional<std::string> low_mask = api.ensure_preloaded_number(template_plan->low.mask);
  const std::optional<std::string> high_mask =
      api.ensure_preloaded_number(template_plan->high.mask);
  if (!low_mask.has_value() || !high_mask.has_value())
    return false;

  const std::string scratch = display_template_value_scratch_name(display_name);
  if (!api.ensure_hidden_register(scratch))
    return false;

  const std::string low_label = api.emitter.fresh_label("display_mask_low");
  const std::string end_label = api.emitter.fresh_label("display_mask_end");
  api.emit_recall(template_plan->source->name);
  api.emitter.items.back().comment = "display " + display_name + " leading field";
  api.emit_display_scale(std::to_string(template_plan->split), source_line);
  api.emitter.emit_op(0x11, "-", "display mask leading width test", source_line);
  api.emitter.emit_jump(0x59, "F x>=0", low_label, "display mask low branch", source_line);

  if (!emit_variable_leading_high_body(api, *template_plan, scratch, display_name, source_line))
    return false;
  emit_mantissa_mask_body_merge(api, *high_mask, scratch, display_name, source_line);
  emit_variable_leading_high_leader(api, *template_plan->source, template_plan->split, source_line);
  emit_mantissa_mask_leader_splice(api, scratch, template_plan->high.width, display_name,
                                   source_line,
                                   "display mask high");
  api.emitter.emit_jump(0x51, "БП", end_label, "display mask end", source_line);

  api.emitter.emit_label(low_label, {.hidden = true});
  if (!lower_display_mask_body_fields(api, template_plan->low.body_fields, display_name,
                                      source_line))
    return false;
  emit_mantissa_mask_body_merge(api, *low_mask, scratch, display_name, source_line);
  api.emit_recall(template_plan->source->name);
  api.emitter.items.back().comment = "display " + display_name + " leader";
  emit_mantissa_mask_leader_splice(api, scratch, template_plan->low.width, display_name,
                                   source_line,
                                   "display mask");
  api.emitter.emit_label(end_label, {.hidden = true});
  context.optimizations.push_back(OptimizationReport{
      .name = "display-byte-variable-mask-lowering",
      .detail = "Built variable-width literal-separated screen " + display_name +
                " through calculator video masks.",
  });
  return true;
}

bool lower_text_display_statement(DisplayEmitApi& api, LoweringContext& context,
                                  const std::vector<DisplayItem>& items, int source_line) {
  if (items.size() < 2U)
    return false;
  const DisplayItem& source = items.back();
  if (source.kind != "source" || source.expr.has_value())
    return false;

  std::string prefix;
  for (std::size_t i = 0; i + 1U < items.size(); ++i) {
    if (items[i].kind != "literal")
      return false;
    prefix += items[i].text;
  }
  if (prefix.empty() || prefix.find_first_of(".,") != std::string::npos)
    return false;

  auto cells = display_literal_cells(display_label_text(prefix));
  // K OR forces the leading digit to 8. Other leaders need the normal splice.
  if (!cells || cells->empty() || cells->front() != 8 ||
      std::none_of(cells->begin(), cells->end(), [](int cell) { return cell > 9; }))
    return false;

  const auto bounds = decimal_display_field_bounds(context, source.name);
  const auto field = measure_decimal_display_field(context, source);
  if (!bounds || !field || bounds->first < 0 || bounds->second < bounds->first ||
      field->width < 1 || field->width > 7 ||
      std::to_string(bounds->second).size() > static_cast<std::size_t>(field->width))
    return false;

  // Leave a blank nibble after the field: the ROM suppresses trailing
  // *zeroes*, but not a zero preceding a blank. With the bound above the
  // shifted integer cannot carry into the prefix or alter those blanks.
  constexpr std::size_t digits = 8;
  const auto used = cells->size() + static_cast<std::size_t>(field->width);
  if (used >= digits)
    return false;
  cells->resize(used, 0);
  cells->resize(digits, 15);
  const std::string scale = "1" + std::string(digits - used, '0');

  // Split every glyph into two ordinary decimal operands. Both are normalized
  // to eight digits, so bitwise OR aligns the nibbles without a video preload.
  std::string bias = "8";
  std::string mask = "8";
  for (std::size_t i = 1; i < digits; ++i) {
    bias.push_back(static_cast<char>('0' + (cells->at(i) & 8)));
    mask.push_back(static_cast<char>('0' + (cells->at(i) & 7)));
  }

  if (!api.lower_display_item_to_x(source, "text display field"))
    return false;
  // Prefer loading the expensive words. On a full register file emit the
  // decimal operands inline rather than overwriting a live register.
  const auto bias_home = api.ensure_preloaded_number(bias);
  const auto mask_home = api.ensure_preloaded_number(mask);
  const auto scale_home = api.ensure_preloaded_number(scale);
  const auto operand = [&](const std::string& value, const std::optional<std::string>& home) {
    if (home)
      api.emit_recall(*home);
    else
      api.emit_number_or_preload(value, "text display operand", source_line);
  };
  operand(scale, scale_home);
  api.emitter.emit_op(0x12, "*", "text display field shift", source_line);
  operand(bias, bias_home);
  api.emitter.emit_op(0x10, "+", "text display high bits", source_line);
  operand(mask, mask_home);
  api.emitter.emit_op(0x38, "К ∨", "text display glyph merge", source_line);
  api.emitter.emit_stop(api.stop_disposition, "С/П", "show text", source_line);
  context.optimizations.push_back(OptimizationReport{
      .name = "screen-text-lowering",
      .detail = "Merged a literal prefix with " + source.name + " using aligned decimal masks.",
  });
  return true;
}

bool lower_fixed_display_mask_statement(DisplayEmitApi& api, LoweringContext& context,
                                        const std::vector<DisplayItem>& items,
                                        const std::string& display_name, int source_line) {
  const std::optional<FixedDisplayMaskTemplate> template_plan =
      plan_fixed_display_mask_template(context, items);
  if (!template_plan.has_value())
    return false;

  const std::string scratch = display_template_value_scratch_name(display_name);
  if (!api.ensure_hidden_register(scratch))
    return false;
  if (!lower_display_mask_body_fields(api, template_plan->body_fields, display_name, source_line))
    return false;
  const std::optional<std::string> mask_register = api.ensure_preloaded_number(template_plan->mask);
  if (!mask_register.has_value())
    return false;
  emit_mantissa_mask_body_merge(api, *mask_register, scratch, display_name, source_line);

  if (template_plan->leader_item != nullptr) {
    if (!api.lower_display_item_to_x(*template_plan->leader_item,
                                     "display " + display_name + " leader"))
      return false;
  } else if (template_plan->leader_cell.has_value()) {
    if (!emit_display_first_digit(context, *template_plan->leader_cell, source_line,
                                  "display " + display_name + " leader"))
      return false;
  } else {
    return false;
  }

  api.emit_recall(scratch);
  api.emitter.items.back().comment = "display " + display_name + " body";
  api.emitter.emit_op(0x14, "<->", "display mask leader merge", source_line);
  api.emitter.emit_op(0x54, "К НОП", "display mask leader preserve", source_line, true);
  api.emitter.emit_op(0x0c, "ВП", "display mask leader restore", source_line);
  emit_open_display_exponent_digits(api.emitter, template_plan->width - 1, source_line,
                        "display mask exponent");
  api.emitter.emit_stop(api.stop_disposition, "С/П", "show " + display_name, source_line);
  context.optimizations.push_back(OptimizationReport{
      .name = "display-byte-mask-lowering",
      .detail = "Built literal-separated screen " + display_name +
                " through a calculator video mask.",
  });
  return true;
}

bool lower_formatted_coord_report_display_statement(DisplayEmitApi& api, LoweringContext& context,
                                                    const std::vector<DisplayItem>& items,
                                                    const std::string& display_name,
                                                    int source_line) {
  const std::optional<FormattedCoordReportTemplate> template_plan =
      plan_formatted_coord_report_template(context, items);
  if (!template_plan.has_value())
    return false;
  const auto mask_it = context.register_index_by_name.find(std::string(k_coord_list_dx));
  if (mask_it == context.register_index_by_name.end())
    return false;
  const std::string mask_register_text = api.register_text_for(std::string(k_coord_list_dx));

  if (formatted_coord_report_body_matches(api.emitter.current_x_formatted_coord_report_body,
                                          *template_plan)) {
    api.emitter.emit_number(std::to_string(template_plan->video_anchor_exp));
    api.emitter.emit_op(0x15, "F 10^x", "display formatted video anchor", source_line);
    api.emitter.emit_op(0x10, "+", "display formatted video body", source_line);
    api.emitter.emit_op(0x60 + mask_it->second, "П->X " + mask_register_text,
                        "display " + display_name + " formatted mask", source_line);
    api.emitter.items.back().logical_register_name = std::string(k_coord_list_dx);
    api.emitter.emit_op(0x39, "К ⊕", "display formatted mask merge", source_line);
    api.emitter.emit_op(0x35, "К {x}", "display formatted video fraction", source_line);
    api.emitter.emit_op(0x0b, "/-/", "display formatted sign", source_line);
    api.emitter.emit_op(0x0c, "ВП", "display formatted exponent entry", source_line);
    api.emitter.emit_op(0x00 + template_plan->video_anchor_exp,
                        std::to_string(template_plan->video_anchor_exp),
                        "display formatted exponent", source_line);
    api.emitter.emit_stop(api.stop_disposition, "С/П", "show " + display_name,
                          source_line);
    context.optimizations.push_back(OptimizationReport{
        .name = "formatted-coord-report-packed-body",
        .detail = "Reused packed --CC-- N body already in X for formatted coord report.",
    });
    context.optimizations.push_back(OptimizationReport{
        .name = "formatted-coord-report-lowering",
        .detail = "Lowered formatted coord report as --CC-- N calculator video output.",
    });
    if (context.pending_coord_list_line_count_formatted_report_fusion.has_value()) {
      context.optimizations.push_back(
          *context.pending_coord_list_line_count_formatted_report_fusion);
      context.pending_coord_list_line_count_formatted_report_fusion.reset();
    }
    return true;
  }
  context.pending_coord_list_line_count_formatted_report_fusion.reset();

  if (api.emitter.current_x_variable != template_plan->bearing->name) {
    api.emit_recall(template_plan->bearing->name);
    api.emitter.items.back().comment = "display " + display_name + " bearing";
  }
  api.emit_recall(template_plan->cell->name);
  api.emitter.items.back().comment = "display " + display_name + " cell";
  if (context.scaled_coord_variables.contains(template_plan->cell->name)) {
    api.emitter.emit_number("10");
    api.emitter.emit_op(0x12, "*", "display formatted scaled cell restore", source_line);
  }
  api.emitter.emit_number(std::to_string(template_plan->cell_scale_exp));
  api.emitter.emit_op(0x15, "F 10^x", "display formatted cell scale", source_line);
  api.emitter.emit_op(0x12, "*", "display formatted cell shift", source_line);
  api.emitter.emit_op(0x10, "+", "display formatted bearing append", source_line);
  api.emitter.emit_number(std::to_string(template_plan->video_anchor_exp));
  api.emitter.emit_op(0x15, "F 10^x", "display formatted video anchor", source_line);
  api.emitter.emit_op(0x10, "+", "display formatted video body", source_line);
  api.emitter.emit_op(0x60 + mask_it->second, "П->X " + mask_register_text,
                      "display " + display_name + " formatted mask", source_line);
  api.emitter.items.back().logical_register_name = std::string(k_coord_list_dx);
  api.emitter.emit_op(0x39, "К ⊕", "display formatted mask merge", source_line);
  api.emitter.emit_op(0x35, "К {x}", "display formatted video fraction", source_line);
  api.emitter.emit_op(0x0b, "/-/", "display formatted sign", source_line);
  api.emitter.emit_op(0x0c, "ВП", "display formatted exponent entry", source_line);
  api.emitter.emit_op(0x00 + template_plan->video_anchor_exp,
                      std::to_string(template_plan->video_anchor_exp), "display formatted exponent",
                      source_line);
  api.emitter.emit_stop(api.stop_disposition, "С/П", "show " + display_name, source_line);
  api.emitter.current_x_variable.reset();
  api.emitter.current_x_aliases.clear();
  context.optimizations.push_back(OptimizationReport{
      .name = "formatted-coord-report-lowering",
      .detail = "Lowered screen " + display_name + " as --CC-- N calculator video output.",
  });
  return true;
}

namespace {

using FrameCells = std::vector<std::set<int>>;
using FrameMask = std::pair<int, int>; // opcode, bits to set or clear

// Refine the selector only with the proof for this operation. In particular
// the declared range alone may still include positions beyond the display.
std::optional<std::set<int>> frame_positions(const LoweringContext& context,
                                             const Expression& selector) {
  auto values = frame_integer_values(context, selector);
  if (!values || values->empty() || selector.kind != "identifier" ||
      context.scaled_coord_variables.contains(selector.name))
    return values;
  const auto it = context.frame_field_domains.find({"at", selector.name});
  if (it == context.frame_field_domains.end())
    return values;
  const auto [low, high] = it->second;
  if (low >= *values->begin() && high <= *values->rbegin()) {
    values->erase(values->begin(), values->lower_bound(low));
    values->erase(values->upper_bound(high), values->end());
    if (values->empty())
      return std::nullopt;
  }
  return values;
}

// Every alternative of every earlier layer must admit the same mask.
// OR can supply missing bits, AND can remove excess ones. The first
// cell has its own representation and does not participate in this proof.
std::optional<FrameMask> frame_mask(const FrameCells& cells, const std::set<int>& positions,
                                    int glyph) {
  int possible = 0;
  int common = 15;
  if (positions.lower_bound(2) == positions.end())
    return std::nullopt;
  for (const int p : positions) {
    if (p < 2)
      continue;
    for (const int old : cells.at(static_cast<std::size_t>(p - 1))) {
      possible |= old;
      common &= old;
    }
  }
  if ((possible & glyph) == possible)
    return FrameMask{0x38, glyph & ~common};
  if ((common & glyph) == glyph)
    return FrameMask{0x37, possible & ~glyph};
  return std::nullopt;
}

void paint_frame_cells(FrameCells& cells, const std::set<int>& positions, bool definite,
                       const std::set<int>& glyphs) {
  for (const int p : positions) {
    if (p < 1)
      continue;
    auto& old = cells.at(static_cast<std::size_t>(p - 1));
    if (definite)
      old = glyphs;
    else
      old.insert(glyphs.begin(), glyphs.end());
  }
}

// The bitwise ops consume the seven digits after the leading digit.
// For p=2..8, a + m*10^(1-p) puts the one-digit mask at p for any
// a=1..9. For p=0 and p=1, normalization of the two-digit integer can
// only spill into cell 2. Accept that spill only if it is an identity
// on every possible prior glyph there, including preceding overlays.
std::optional<int> neutral_frame_anchor(const FrameCells& cells, const std::set<int>& positions,
                                        FrameMask mask) {
  const auto [opcode, bits] = mask;
  if (!bits || (!positions.contains(0) && !positions.contains(1)))
    return std::nullopt;
  const auto harmless = [&](int value) {
    const int spill = value < 10 ? 0 : value % 10;
    return std::all_of(cells[1].begin(), cells[1].end(), [&](int old) {
      return opcode == 0x37 ? (old & spill) == 0 : (old | spill) == old;
    });
  };
  for (int anchor = 1; anchor <= 9; ++anchor) {
    if ((!positions.contains(0) || harmless(anchor + 10 * bits)) &&
        (!positions.contains(1) || harmless(anchor + bits)))
      return anchor;
  }
  return std::nullopt;
}

enum class FrameShift { Fractional, Integral, TruncatedIntegral };

// For 2 <= p <= 8 and a single nonzero decimal mask m, 10^(p-1) + m
// has exactly p digits. Its seven trailing mantissa positions match
// anchor + m * 10^(1-p), without the multiply. At p=1, 1+m has a zero
// tail even when it carries to 10. At p=0, m+0.1 would spill a one into
// cell 2: truncate the power first unless that bit is already neutral.
FrameShift frame_shift(const FrameCells& cells, const std::set<int>& positions,
                       FrameMask mask, std::optional<int> anchor) {
  const auto [opcode, bits] = mask;
  if (bits <= 0 || bits > 9)
    return FrameShift::Fractional;
  const bool truncate = positions.contains(0) &&
      std::any_of(cells[1].begin(), cells[1].end(), [&](int old) {
        return opcode == 0x37 ? (old & 1) != 0 : (old | 1) != old;
      });
  // Both forms use a power, a digit, addition and the same logical op.
  // A fixed negative exponent also needs a sign change.
  const int fractional_extra = (bits == 1 ? 0 : 2) +
      (!anchor && (positions.contains(0) || positions.contains(1)) ? 1 : 0) +
      (positions.size() == 1 ? 1 : 0);
  if (fractional_extra <= static_cast<int>(truncate))
    return FrameShift::Fractional;
  return truncate ? FrameShift::TruncatedIntegral : FrameShift::Integral;
}

struct StackLayer {
  const Expression* selector;
  std::set<int> positions;
  int glyph;
  FrameMask mask;
  std::optional<int> neutral_anchor;
  FrameShift shift;
};

bool frame_register(const LoweringContext& context, const Expression& e) {
  if (e.kind != "identifier" || !context.register_index_by_name.contains(e.name) ||
      context.stack_only_state_fields.contains(e.name) ||
      context.scaled_coord_variables.contains(e.name))
    return false;
  const auto field = context.state_fields.find(e.name);
  return field != context.state_fields.end() && !field->second->bank &&
         integer_bounds(e, context.constants, context.state_fields, &context).has_value();
}

// Plan all the way to the order splice before emitting anything. A call,
// a deferred value, an out-of-range shift or a multi-mask replacement can
// consume the live stack pair; the register-backed renderer handles those.
std::optional<std::vector<StackLayer>> stack_layers(const LoweringContext& context,
                                                    const Expression& frame,
                                                    std::size_t begin, FrameCells cells) {
  if (!context.deferred_values.empty())
    return std::nullopt;
  std::vector<StackLayer> layers;
  for (std::size_t i = begin; i < frame.args.size(); ++i) {
    const auto& args = frame.args[i].args;
    const auto& selector = args.front();
    if (args[1].kind != "string" ||
        (selector.kind != "number" && !frame_register(context, selector)))
      return std::nullopt;
    auto positions = frame_positions(context, selector);
    if (!positions || positions->empty() || *positions->begin() < 0 ||
        *positions->rbegin() > 8)
      return std::nullopt;
    const int glyph = display_literal_mantissa_cells(args[1].text)->front();
    auto mask = frame_mask(cells, *positions, glyph);
    if (*positions->rbegin() >= 2 && (!mask || mask->second > 9))
      return std::nullopt;
    const auto anchor = mask ? neutral_frame_anchor(cells, *positions, *mask) : std::nullopt;
    const auto shift = mask ? frame_shift(cells, *positions, *mask, anchor)
                            : FrameShift::Fractional;
    paint_frame_cells(cells, *positions, positions->size() == 1, {glyph});
    if (positions->contains(1) || (mask && mask->second != 0))
      layers.push_back({&selector, std::move(*positions), glyph, mask.value_or(FrameMask{}),
                        anchor, shift});
  }
  return layers;
}

void emit_frame_mask(MachineEmitter& emitter, const FrameMask& mask, int line,
                     std::optional<int> anchor = std::nullopt) {
  const auto [opcode, bits] = mask;
  if (bits != 1) {
    emitter.emit_number(std::to_string(bits));
    emitter.emit_op(0x12, "*", "frame bit offset", line);
  }
  emitter.emit_number(std::to_string(anchor.value_or(opcode == 0x37 ? 7 : 8)));
  emitter.emit_op(0x10, "+", "frame mask anchor", line);
  if (opcode == 0x37)
    emitter.emit_op(0x3a, "К ИНВ", "frame clear mask", line);
}

void emit_frame_order_loop(MachineEmitter& emitter, const std::pair<int, std::string>& opcode,
                           const std::string& counter, int line) {
  const auto loop = emitter.fresh_label("frame_order_loop");
  emitter.emit_label(loop, {.hidden = true});
  emitter.emit_op(0x0c, "ВП", "frame order entry", line, true);
  emitter.emit_op(0x01, "1", "frame order increment", line, true);
  emitter.emit_jump(opcode.first, opcode.second, loop, "frame order loop", line);
  emitter.items.back().logical_register_name = counter;
}

// Entry: X = anchored body, Y = leader. An AND/OR on this machine leaves
// its second operand in Y; retain it only when the order splice is next.
bool emit_stack_layers(DisplayEmitApi& api, LoweringContext& context,
                       const std::vector<StackLayer>& layers, const std::string& counter,
                       std::optional<int> fixed_order, int line) {
  auto& out = api.emitter;
  const auto rotate = [&] { out.emit_op(0x25, "F ↻", "rotate frame stack", line); };
  const auto swap = [&] { out.emit_op(0x14, "<->", "exchange frame operands", line); };
  bool retained_body = false;
  for (const auto& layer : layers) {
    const auto& positions = layer.positions;
    const bool dynamic = positions.size() > 1;
    const bool leader = positions.contains(1);
    const bool integral = layer.shift != FrameShift::Fractional;
    if (dynamic) {
      if (!integral)
        out.emit_number("1");
      api.emit_recall(layer.selector->name);
      if (integral)
        out.emit_number("1");
      out.emit_op(0x11, "-", "frame position exponent", line);
      context.optimizations.push_back(OptimizationReport{
          .name = "running-frame-position-forwarding",
          .detail = "Used the proved position directly as a frame shift without a scratch register.",
      });
    }
    if (leader) {
      const auto merge = out.fresh_label("frame_leader_join");
      if (dynamic) {
        out.emit_jump(0x5e, "F x=0", merge, "keep existing frame leader", line);
        rotate(); // drop the zero exponent, exposing the old body
      }
      if (!emit_display_first_digit(context, layer.glyph, line, "frame overlay first cell"))
        return false;
      swap();
      if (dynamic) {
        out.emit_number("0");
        out.emit_label(merge, {.hidden = true});
      }
    }
    if (!layer.mask.second) {
      if (dynamic)
        rotate();
      continue;
    }
    if (!dynamic) {
      const int power = *positions.begin() - 1;
      out.emit_number(std::to_string(integral ? power : -power));
    }
    out.emit_op(0x15, "F 10^x", "frame position scale", line);
    if (layer.neutral_anchor) {
      context.optimizations.push_back(OptimizationReport{
          .name = "neutral-frame-mask-anchor",
          .detail = "Proved a neutral mask spill for every clipped or leading position.",
      });
    }
    if (integral) {
      if (layer.shift == FrameShift::TruncatedIntegral)
        out.emit_op(0x34, "К [x]", "exclude clipped frame position", line);
      out.emit_number(std::to_string(layer.mask.second));
      out.emit_op(0x10, "+", "place frame mask by decimal order", line);
      if (layer.mask.first == 0x37)
        out.emit_op(0x3a, "К ИНВ", "frame clear mask", line);
      context.optimizations.push_back(OptimizationReport{
          .name = "running-frame-integral-mask",
          .detail = "Aligned a one-digit mask by the order of an exact decimal sum.",
      });
    } else {
      if (!layer.neutral_anchor && (leader || positions.contains(0)))
        out.emit_op(0x35, "К {x}", "exclude non-body positions", line);
      emit_frame_mask(out, layer.mask, line, layer.neutral_anchor);
    }
    out.emit_op(layer.mask.first, layer.mask.first == 0x37 ? "К ∧" : "К ∨",
                "replace frame cell using known bits", line);
    retained_body = &layer == &layers.back();
    if (!retained_body) {
      swap();
      rotate();
    }
  }

  // Enter commits X2. The order loop leaves the other levels untouched.
  // With the old body retained, T is the leader; otherwise restore Y.
  out.emit_op(0x0e, "В↑", "commit frame body to X2", line, true);
  if (!retained_body)
    rotate();
  if (fixed_order)
    emit_display_exponent(out, *fixed_order, line, "frame literal order");
  else
    emit_frame_order_loop(out, display_loop_opcode(api.register_text_for(counter)).value(),
                          counter, line);
  if (retained_body) {
    rotate();
    rotate();
    rotate();
    out.emit_op(0x54, "К НОП", "display first-cell splice", line, true);
    out.emit_op(0x0c, "ВП", "display first-cell splice", line);
  } else {
    emit_first_digit_splice(out, line);
  }
  out.current_x_variable.reset();
  out.current_x_aliases.clear();
  out.current_x_expression.reset();
  out.current_x_known_zero = false;
  context.current_x_memory_aliases.clear();
  context.current_y_variable.reset();
  context.optimizations.push_back(OptimizationReport{
      .name = "running-frame-stack-pair",
      .detail = "Kept both frame words on X/Y/Z/T across " + std::to_string(layers.size()) +
                " layer(s) and restored the order through X2.",
  });
  return true;
}

} // namespace

bool lower_running_frame(DisplayEmitApi& api, LoweringContext& context,
                         const Expression& frame, int source_line) {
  const auto reject = [&](const std::string& message) {
    context.diagnostics.push_back(Diagnostic{
        .severity = DiagnosticSeverity::Error,
        .code = "running-frame",
        .message = message,
    });
    return false;
  };
  if (frame.args.size() < 2U || frame.args.front().kind != "string")
    return reject("frame() expects an eight-cell background, an order and optional at(position, glyph) overlays");
  const auto background = display_literal_mantissa_cells(frame.args.front().text);
  if (!background.has_value() || background->size() != 8U || background->front() == 15)
    return reject("frame() background must contain exactly eight supported display cells, without a decimal point");
  // A literal order has no runtime effects or rounding ambiguity. Enter it
  // directly rather than reserving an FL counter and incrementing the order.
  std::optional<int> fixed_order;
  if (frame.args.at(1).kind == "number") {
    const auto value = numeric_value_of_expression(frame.args.at(1), {});
    if (!value.has_value() || !std::isfinite(*value) || std::trunc(*value) < 0 ||
        std::trunc(*value) > 99)
      return reject("frame() order must be between 0 and 99");
    fixed_order = static_cast<int>(std::trunc(*value));
  }
  for (std::size_t i = 2; i < frame.args.size(); ++i) {
    const Expression& overlay = frame.args.at(i);
    if (overlay.kind != "call" || overlay.callee != "at" || overlay.args.size() != 2U)
      return reject("A frame overlay must be at(position, glyph)");
    if (overlay.args.at(1).kind == "string") {
      const auto glyph = display_literal_mantissa_cells(overlay.args.at(1).text);
      if (!glyph.has_value() || glyph->size() != 1U || glyph->front() == 15)
        return reject("at() expects one display character, or a numeric digit");
    }
  }

  const std::string suffix = std::to_string(source_line);
  const std::string body = display_template_value_scratch_name(suffix);
  const std::string counter = display_template_loop_scratch_name(suffix);
  const std::string leader = "__display_leader_" + suffix;
  const std::string position = needs_frame_position(context, frame)
      ? "__display_position_" + suffix : counter;
  // Only the order loop has a restricted register class. The stack
  // schedule does not materialize the body, leader or position.
  if (!api.ensure_hidden_register(counter))
    return false;
  const auto loop_opcode = display_loop_opcode(api.register_text_for(counter));
  if (!fixed_order.has_value() && !loop_opcode.has_value())
    return reject("The running frame order counter needs an available register R0..R3");

  const std::size_t begin = api.emitter.items.size();
  const std::string invalid = api.emitter.fresh_label("frame_invalid");
  const std::string done = api.emitter.fresh_label("frame_done");
  auto prefix = frame_prefix(context, frame, *background);
  if (prefix) {
    for (auto* plane : {&prefix->taken, &prefix->other}) {
      const auto word = frame_body_word(plane->cells);
      const auto home = word && api.ensure_preloaded_number
          ? api.ensure_preloaded_number(*word) : std::nullopt;
      if (!home) {
        prefix.reset();
        break;
      }
      plane->preload = *home;
    }
  }
  const auto background_value = prefix ? std::nullopt : running_frame_background_preload(frame);
  const auto background_preload = background_value && api.ensure_preloaded_number
      ? api.ensure_preloaded_number(*background_value) : std::nullopt;

  bool may_fail = false;
  const auto field_bounds = [&](const Expression& e) -> std::optional<IntegerBounds> {
    if (e.kind != "identifier" || context.scaled_coord_variables.contains(e.name))
      return std::nullopt;
    return integer_bounds(e, context.constants, context.state_fields, &context);
  };
  const auto proved_field = [&](const std::string& operation, const Expression& e)
      -> std::optional<std::pair<int, int>> {
    if (e.kind != "identifier" || context.scaled_coord_variables.contains(e.name))
      return std::nullopt;
    const auto it = context.frame_field_domains.find({operation, e.name});
    if (it == context.frame_field_domains.end())
      return std::nullopt;
    return it->second;
  };
  auto order = field_bounds(frame.args.at(1));
  if (const auto range = proved_field("frame", frame.args.at(1)); range && order &&
      range->first >= order->first && range->second <= order->second &&
      (range->first > order->first || range->second < order->second)) {
    order = *range;
    context.optimizations.push_back(OptimizationReport{
        .name = "running-frame-order-domain",
        .detail = "Proved the order interval [" + std::to_string(range->first) + ", " +
                  std::to_string(range->second) + "] on every path to the running display.",
    });
  }
  // Track possible nibbles, not just the initial background: an earlier
  // conditional overlay may have changed any one of its reachable cells.
  FrameCells cell_values;
  for (std::size_t j = 0; j < background->size(); ++j) {
    if (prefix && j > 0)
      cell_values.push_back({prefix->taken.cells[j], prefix->other.cells[j]});
    else
      cell_values.push_back({background->at(j)});
  }

  const auto finish = [&](bool pure_schedule = false) {
    for (int i = 0; i < 3; ++i)
      api.emitter.emit_op(0x0e, "В↑", "running frame presentation", source_line, true);
    if (may_fail) {
      api.emitter.emit_jump(0x51, "БП", done, "frame complete", source_line);
      api.emitter.emit_label(invalid, {.hidden = true});
      api.emitter.emit_error_stop(StopDisposition::Terminal, "К ÷", "invalid frame field", source_line, true);
      api.emitter.emit_label(done, {.hidden = true});
    }
    // The live indicator and entry state are observable inside this sequence.
    // Keep its internal instruction order until there is a dedicated proof
    // that a replacement preserves the complete live-frame contract.
    for (std::size_t i = begin; i < api.emitter.items.size(); ++i) {
      auto& item = api.emitter.items.at(i);
      if (item.kind != MachineItemKind::Label)
        item.raw = true;
      if (pure_schedule && item.kind == MachineItemKind::Op)
        item.compiler_scheduled = true;
    }
    context.optimizations.push_back(OptimizationReport{
        .name = "running-frame-lowering",
        .detail = "Built an eight-cell live frame with ordered overlays and a separate order field.",
    });
    return true;
  };

  const auto& order_expr = frame.args[1];
  const bool simple_order = fixed_order || (order && order->first >= 1 && order->second <= 99 &&
                                             frame_register(context, order_expr));
  if (simple_order && (prefix || background_preload)) {
    if (const auto layers = stack_layers(context, frame, prefix ? prefix->end : 2, cell_values)) {
      // Only pure, directly addressed inputs can reach this schedule.
      // Set up the loop before the stack pair becomes live.
      if (!fixed_order) {
        api.emit_recall(order_expr.name);
        api.emit_store(counter, "frame order counter");
      }
      if (prefix) {
        if (!emit_frame_prefix(api, context, *prefix, {}, source_line))
          return false;
      } else {
        if (!emit_frame_leader(api, context, *background, *background_preload, source_line))
          return false;
        api.emit_recall(*background_preload);
      }
      if (!emit_stack_layers(api, context, *layers, counter, fixed_order, source_line))
        return false;
      return finish(true);
    }
  }

  for (const auto& name : {body, leader, position}) {
    if (!api.ensure_hidden_register(name))
      return false;
  }
  if (prefix) {
    if (!emit_frame_prefix(api, context, *prefix, leader, source_line))
      return false;
    api.emit_store(body, "frame body");
  } else {
    std::vector<int> body_cells = *background;
    body_cells.front() = 8;
    if (background_preload.has_value()) {
      api.emit_recall(*background_preload);
      context.optimizations.push_back(OptimizationReport{
          .name = "running-frame-background-preload",
          .detail = "Reused a compiler-owned order-zero background word; preserved its display nibbles without arithmetic.",
      });
    } else {
      const auto body_program = display_literal_program_from_cells(body_cells, false);
      if (!body_program.has_value() ||
          !emit_display_literal_program_to_x(api.emitter, *body_program, source_line, "frame background"))
        return reject("Cannot encode the frame background");
      api.emitter.emit_op(0x0e, "В↑", "commit frame background to X2", source_line, true);
      emit_display_exponent(api.emitter, 0, source_line, "frame body order");
    }
    api.emit_store(body, "frame body");
    if (!emit_display_first_digit(context, background->front(), source_line, "frame first cell"))
      return false;
    api.emit_store(leader, "frame first cell");
  }

  const auto load_integer = [&](const Expression& expression, const std::string& target) {
    if (!api.lower_expression_to_x(expression))
      return false;
    if (!field_bounds(expression))
      api.emitter.emit_op(0x34, "К [x]", "frame integer field", source_line);
    if (!target.empty())
      api.emit_store(target, "frame field");
    return true;
  };
  const auto upper_guard = [&](const std::string& name, int exclusive) {
    may_fail = true;
    api.emit_recall(name);
    api.emitter.emit_number(std::to_string(exclusive));
    api.emitter.emit_op(0x11, "-", "frame field bound", source_line);
    api.emitter.emit_jump(0x5c, "F x<0", invalid, "frame field out of range", source_line);
  };

  for (std::size_t i = prefix ? prefix->end : 2; i < frame.args.size(); ++i) {
    const Expression& overlay = frame.args.at(i);
    const Expression& glyph = overlay.args.at(1);
    const std::string skip = api.emitter.fresh_label("frame_overlay_skip");
    const std::string first = api.emitter.fresh_label("frame_overlay_first");
    auto positions = frame_positions(context, overlay.args.front());
    std::set<int> visible_positions;
    if (positions.has_value()) {
      for (const int cell : *positions) {
        if (cell >= 1 && cell <= 8)
          visible_positions.insert(cell);
      }
    } else {
      for (int cell = 1; cell <= 8; ++cell)
        visible_positions.insert(cell);
    }
    const std::optional<int> fixed_cell = visible_positions.size() == 1U
        ? std::optional<int>(*visible_positions.begin()) : std::nullopt;
    // A literal glyph never consumes X between clipping and the position
    // calculation. A computed glyph still needs its separate position home.
    const bool carry_position = glyph.kind == "string" && !fixed_cell;
    const bool upper_clip = !positions || *positions->rbegin() > 8;
    if (!load_integer(overlay.args.front(), carry_position ? std::string{} : position))
      return false;
    if (positions.has_value() && visible_positions.empty()) {
      // Even an invisible overlay can have an effectful position expression.
      // Do not evaluate its glyph, matching the ordinary clipping path.
      api.emitter.emit_label(skip, {.hidden = true});
      continue;
    }
    if (fixed_cell.has_value()) {
      if (positions->size() != 1U) {
        api.emitter.emit_number(std::to_string(*fixed_cell));
        api.emitter.emit_op(0x11, "-", "frame visible-position test", source_line);
        api.emitter.emit_jump(0x5e, "F x=0", skip, "off-screen overlay", source_line);
      }
      context.optimizations.push_back(OptimizationReport{
          .name = "running-frame-finite-position",
          .detail = "Specialized an overlay with one proved visible cell; preserved selector evaluation and clipping.",
      });
    } else {
      if (!positions || positions->contains(0))
        api.emitter.emit_jump(0x57, "F x!=0", skip, "off-screen overlay", source_line);
      if (!positions || *positions->begin() < 0)
        api.emitter.emit_jump(0x59, "F x>=0", skip, "off-screen overlay", source_line);
      if (upper_clip) {
        api.emitter.emit_number("9");
        api.emitter.emit_op(0x11, "-", "frame position bound", source_line);
        api.emitter.emit_jump(0x5c, "F x<0", skip, "off-screen overlay", source_line);
      }
    }

    std::optional<int> literal_glyph;
    std::set<int> glyph_values;
    if (glyph.kind == "string") {
      literal_glyph = display_literal_mantissa_cells(glyph.text)->front();
      glyph_values.insert(*literal_glyph);
    } else {
      if (!load_integer(glyph, counter))
        return false;
      const auto digits = frame_integer_values(context, glyph);
      if (!digits.has_value() || *digits->begin() < 0 || *digits->rbegin() > 9) {
        api.emitter.emit_jump(0x59, "F x>=0", invalid, "negative frame digit", source_line);
        upper_guard(counter, 10);
        for (int digit = 0; digit <= 9; ++digit)
          glyph_values.insert(digit);
      } else {
        glyph_values = *digits;
      }
    }

    const auto bit_update = literal_glyph
        ? frame_mask(cell_values, visible_positions, *literal_glyph) : std::nullopt;
    paint_frame_cells(cell_values, visible_positions, positions && positions->size() == 1,
                      glyph_values);
    if (fixed_cell == 1) {
      if (literal_glyph.has_value()) {
        if (!emit_display_first_digit(context, *literal_glyph, source_line, "frame overlay first cell"))
          return false;
      } else {
        api.emit_recall(counter);
      }
      api.emit_store(leader, "frame overlay first cell");
      api.emitter.emit_label(skip, {.hidden = true});
      continue;
    }
    // For positions 2..8 the scale is 10^(1-position). The anchor digit
    // stays 8 throughout the bitwise operations; no hexadecimal arithmetic
    // or normalization is applied to the seven stored character cells.
    if (fixed_cell.has_value()) {
      api.emitter.emit_number(std::to_string(1 - *fixed_cell));
    } else {
      if (!carry_position)
        api.emit_recall(position);
      if (carry_position && upper_clip) {
        // The fallthrough of the upper clip holds p-9. Recover p-1
        // exactly in place, without a second evaluation of p.
        api.emitter.emit_number("8");
        api.emitter.emit_op(0x10, "+", "frame first-cell test", source_line);
      } else {
        api.emitter.emit_number("1");
        api.emitter.emit_op(0x11, "-", "frame first-cell test", source_line);
      }
      if (carry_position) {
        context.optimizations.push_back(OptimizationReport{
            .name = "running-frame-position-forwarding",
            .detail = "Kept the clipped position in X through a literal overlay.",
        });
      }
      api.emitter.emit_jump(0x57, "F x!=0", first, "frame first-cell overlay", source_line);
      api.emitter.emit_op(0x0b, "/-/", "frame position scale", source_line);
    }
    api.emitter.emit_op(0x15, "F 10^x", "frame position scale", source_line);
    const bool direct_mask = bit_update && bit_update->second < 10;
    if (!direct_mask)
      api.emit_store(position, "frame position scale");
    const auto scaled = [&](int anchor, Expression digit) {
      return add_expression(number_expression(std::to_string(anchor)),
                            multiply_expression(std::move(digit), identifier_expression(position)));
    };
    const auto constant_mask = [&](int anchor, int bits) {
      if (bits >= 10) {
        return call_expression("bit_or", {
            scaled(anchor, number_expression("8")),
            scaled(anchor, number_expression(std::to_string(bits - 8)))});
      }
      return scaled(anchor, number_expression(std::to_string(bits)));
    };
    if (bit_update.has_value()) {
      const auto [opcode, bits] = *bit_update;
      if (bits != 0) {
        if (direct_mask) {
          emit_frame_mask(api.emitter, *bit_update, source_line);
        } else {
          Expression mask = constant_mask(opcode == 0x37 ? 7 : 8, bits);
          if (opcode == 0x37)
            mask = call_expression("bit_not", {std::move(mask)});
          if (!api.lower_expression_to_x(mask))
            return false;
        }
        api.emit_recall(body);
        api.emitter.emit_op(opcode, opcode == 0x37 ? "К ∧" : "К ∨",
                            "replace frame cell using known bits", source_line);
        api.emit_store(body, "frame body with overlay");
      }
      context.optimizations.push_back(OptimizationReport{
          .name = "running-frame-known-cell-bits",
          .detail = "Replaced generic cell clearing with " +
                    std::string(opcode == 0x37 ? "AND" : "OR") + " mask " +
                    std::to_string(bits) + " proved for all possible prior cell values.",
      });
    } else {
      const Expression clear = call_expression("bit_not", {call_expression("bit_or", {
          scaled(7, number_expression("7")), scaled(7, number_expression("8"))})});
      if (!api.lower_expression_to_x(clear))
        return false;
      api.emit_recall(body);
      api.emitter.emit_op(0x37, "К ∧", "clear frame cell", source_line);
      api.emit_store(body, "frame body without overlay cell");
      const Expression mask = literal_glyph.has_value()
          ? constant_mask(8, *literal_glyph) : scaled(8, identifier_expression(counter));
      if (!api.lower_expression_to_x(mask))
        return false;
      api.emit_recall(body);
      api.emitter.emit_op(0x38, "К ∨", "paint frame cell", source_line);
      api.emit_store(body, "frame body with overlay");
    }
    if (!fixed_cell.has_value()) {
      api.emitter.emit_jump(0x51, "БП", skip, "frame overlay complete", source_line);
      api.emitter.emit_label(first, {.hidden = true});
      if (literal_glyph.has_value()) {
        if (!emit_display_first_digit(context, *literal_glyph, source_line, "frame overlay first cell"))
          return false;
      } else {
        api.emit_recall(counter);
      }
      api.emit_store(leader, "frame overlay first cell");
    }
    api.emitter.emit_label(skip, {.hidden = true});
  }

  // The order is edited while running, not formatted by STOP. In particular,
  // orders 01..07 must not shift the mantissa's point or hide the order field.
  if (fixed_order.has_value()) {
    api.emit_recall(body);
    api.emitter.emit_op(0x0e, "В↑", "frame order entry", source_line, true);
    emit_display_exponent(api.emitter, *fixed_order, source_line, "frame literal order");
    api.emit_store(body, "frame body with order");
  } else {
    if (!load_integer(frame.args.at(1), counter))
      return false;
    if (!order || order->first < 0) {
      may_fail = true;
      api.emitter.emit_jump(0x59, "F x>=0", invalid, "negative frame order", source_line);
    }
    if (!order || order->second > 99)
      upper_guard(counter, 100);
    const std::string zero = api.emitter.fresh_label("frame_zero_order");
    if (!order || (order->first <= 0 && order->second >= 0)) {
      if (!order || order->second > 99)
        api.emit_recall(counter);
      api.emitter.emit_jump(0x57, "F x!=0", zero, "zero frame order", source_line);
    }
    api.emit_recall(body);
    api.emitter.emit_op(0x0e, "В↑", "frame order entry", source_line, true);
    emit_frame_order_loop(api.emitter, *loop_opcode, counter, source_line);
    api.emit_store(body, "frame body with order");
    api.emitter.emit_label(zero, {.hidden = true});
  }
  api.emit_recall(leader);
  api.emit_recall(body);
  emit_first_digit_splice(api.emitter, source_line);
  return finish();
}

} // namespace mkpro::core::emit

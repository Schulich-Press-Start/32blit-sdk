#include "../numeric_expression.hpp"
#include "check.hpp"

#include <cmath>
#include <string>
#include <string_view>

namespace {
  bool accepts(std::string_view expression, double expected) {
    double actual = 0;
    if(!editor::evaluate_numeric_expression(expression, actual)) return false;
    const double scale = std::abs(expected) > 1.0 ? std::abs(expected) : 1.0;
    return std::abs(actual - expected) < 1e-10 * scale;
  }

  bool normalizes(sdk::FieldType type, std::string_view expression, std::string_view expected) {
    std::string actual;
    return editor::normalize_numeric_expression(type, expression, actual) && actual == expected;
  }

  bool rejects(std::string_view expression) {
    double actual = 0;
    return !editor::evaluate_numeric_expression(expression, actual);
  }

  void arithmetic_follows_precedence() {
    CHECK(accepts("1 + 2 * 3", 7));
    CHECK(accepts("(1 + 2) * 3", 9));
    CHECK(accepts("10 / 4", 2.5));
    CHECK(accepts("7 % 4", 3));
    CHECK(accepts("5.5 % 2", 1.5));
    CHECK(accepts("--2 + -3", -1));
    CHECK(accepts("1e2 / 4", 25));
  }

  void results_normalize_to_the_field_type() {
    CHECK(normalizes(sdk::FieldType::Float, "", "0"));
    CHECK(normalizes(sdk::FieldType::Int32, "2 + 3 * 4", "14"));
    CHECK(normalizes(sdk::FieldType::UInt32, "(2 + 3) * 4", "20"));
    std::string ignored;
    CHECK(!editor::normalize_numeric_expression(sdk::FieldType::Int32, "1 / 2", ignored));
    CHECK(!editor::normalize_numeric_expression(sdk::FieldType::UInt32, "-1", ignored));
  }

  void malformed_or_non_finite_expressions_are_rejected() {
    for(const char *expression : {"", "1+", "2 / 0", "2 % 0", "(1 + 2", "1 + words", "1e9999"})
      CHECK(rejects(expression));
  }
}

int main() {
  arithmetic_follows_precedence();
  results_normalize_to_the_field_type();
  malformed_or_non_finite_expressions_are_rejected();
  std::puts("Numeric expression tests passed");
  return EXIT_SUCCESS;
}

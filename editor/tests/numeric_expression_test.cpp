#include "../numeric_expression.hpp"

#include <cmath>
#include <string>
#include <string_view>

namespace {
  bool accepts(std::string_view expression,double expected) {
    double actual=0;
    if(!editor::evaluate_numeric_expression(expression,actual)) return false;
    const double scale=std::abs(expected)>1.0?std::abs(expected):1.0;
    return std::abs(actual-expected)<1e-10*scale;
  }

  bool normalizes(sdk::FieldType type,std::string_view expression,std::string_view expected) {
    std::string actual;
    return editor::normalize_numeric_expression(type,expression,actual) && actual==expected;
  }

  bool rejects(std::string_view expression) {
    double actual=0;
    return !editor::evaluate_numeric_expression(expression,actual);
  }
}

int main() {
  if(!accepts("1 + 2 * 3",7) || !accepts("(1 + 2) * 3",9) || !accepts("10 / 4",2.5) ||
     !accepts("7 % 4",3) || !accepts("5.5 % 2",1.5) || !accepts("--2 + -3",-1) ||
     !accepts("1e2 / 4",25)) return 1;
  if(!normalizes(sdk::FieldType::Float,"", "0") ||
     !normalizes(sdk::FieldType::Int32,"2 + 3 * 4","14") ||
     !normalizes(sdk::FieldType::UInt32,"(2 + 3) * 4","20")) return 2;
  std::string ignored;
  if(editor::normalize_numeric_expression(sdk::FieldType::Int32,"1 / 2",ignored) ||
     editor::normalize_numeric_expression(sdk::FieldType::UInt32,"-1",ignored)) return 3;
  if(!rejects("") || !rejects("1+") || !rejects("2 / 0") || !rejects("2 % 0") ||
     !rejects("(1 + 2") || !rejects("1 + words") || !rejects("1e9999")) return 4;
  return 0;
}

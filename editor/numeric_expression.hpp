#pragma once

#include "../libs/world/registry.hpp"
#include <charconv>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>

namespace editor {
  /// @brief Evaluates the arithmetic typed into numeric boxes: + - * / %, unary signs, parentheses and decimal or
  /// exponent numbers.
  ///
  /// Every step must stay finite, and parentheses nest at most 32 deep, so typed text can never overflow the stack.
  class NumericExpressionParser {
  public:
    /// @param text Expression; must outlive the parser.
    explicit NumericExpressionParser(std::string_view text) : text_(text) {}

    /// @brief Evaluates the whole text.
    /// @param value Receives the result.
    /// @return False for malformed text, trailing characters, division or modulo by zero, or a non-finite result.
    bool evaluate(double &value) {
      if(!expression(value)) return false;
      skip_space();
      return position_==text_.size() && std::isfinite(value);
    }

  private:
    std::string_view text_;
    std::size_t position_=0;
    unsigned nesting_=0;

    void skip_space() {
      while(position_<text_.size() && (text_[position_]==' ' || text_[position_]=='\t' ||
            text_[position_]=='\r' || text_[position_]=='\n')) ++position_;
    }

    bool expression(double &value) {
      if(!term(value)) return false;
      for(;;) {
        skip_space();
        if(position_==text_.size() || (text_[position_]!='+' && text_[position_]!='-')) return true;
        const char operation=text_[position_++];double right=0;
        if(!term(right)) return false;
        value=operation=='+'?value+right:value-right;
        if(!std::isfinite(value)) return false;
      }
    }

    bool term(double &value) {
      if(!factor(value)) return false;
      for(;;) {
        skip_space();
        if(position_==text_.size() || (text_[position_]!='*' && text_[position_]!='/' && text_[position_]!='%')) return true;
        const char operation=text_[position_++];double right=0;
        if(!factor(right)) return false;
        if((operation=='/' || operation=='%') && right==0.0) return false;
        if(operation=='*') value*=right;
        else if(operation=='/') value/=right;
        else value=std::fmod(value,right);
        if(!std::isfinite(value)) return false;
      }
    }

    bool factor(double &value) {
      skip_space();bool negative=false;
      while(position_<text_.size() && (text_[position_]=='+' || text_[position_]=='-')) {
        if(text_[position_]=='-') negative=!negative;
        ++position_;skip_space();
      }
      if(!primary(value)) return false;
      if(negative) value=-value;
      return std::isfinite(value);
    }

    bool primary(double &value) {
      skip_space();
      if(position_==text_.size()) return false;
      if(text_[position_]=='(') {
        if(nesting_>=32) return false;
        ++position_;++nesting_;
        const bool parsed=expression(value);
        skip_space();const bool closed=position_<text_.size() && text_[position_]==')';
        if(closed) ++position_;
        --nesting_;
        return parsed && closed;
      }
      const char *begin=text_.data()+position_;
      const char *end=text_.data()+text_.size();
      const auto parsed=std::from_chars(begin,end,value,std::chars_format::general);
      if(parsed.ec!=std::errc{} || parsed.ptr==begin || !std::isfinite(value)) return false;
      position_=static_cast<std::size_t>(parsed.ptr-text_.data());
      return true;
    }
  };

  /// @brief Evaluates a typed expression.
  /// @param text Expression.
  /// @param value Receives the result.
  /// @return False when the text is not a finite valid expression.
  inline bool evaluate_numeric_expression(std::string_view text,double &value) {
    return NumericExpressionParser(text).evaluate(value);
  }

  /// @brief Formats a number as a field value, refusing values the field type cannot hold exactly.
  /// @param type Float, Int32 or UInt32.
  /// @param value Number to format.
  /// @param formatted Receives the text.
  /// @return False for other types, out-of-range values, or a fraction for an integer type.
  inline bool format_numeric_value(sdk::FieldType type,double value,std::string &formatted) {
    char buffer[sdk::max_value_text];int written=-1;
    if(type==sdk::FieldType::Float) {
      if(!std::isfinite(value) || value>std::numeric_limits<float>::max() || value<-std::numeric_limits<float>::max()) return false;
      const float converted=static_cast<float>(value);
      written=sdk::format_value(type,&converted,buffer,sizeof(buffer));
    } else if(type==sdk::FieldType::Int32) {
      if(std::trunc(value)!=value || value<std::numeric_limits<int32_t>::min() || value>std::numeric_limits<int32_t>::max()) return false;
      const int32_t converted=static_cast<int32_t>(value);
      written=sdk::format_value(type,&converted,buffer,sizeof(buffer));
    } else if(type==sdk::FieldType::UInt32) {
      if(std::trunc(value)!=value || value<0 || value>std::numeric_limits<uint32_t>::max()) return false;
      const uint32_t converted=static_cast<uint32_t>(value);
      written=sdk::format_value(type,&converted,buffer,sizeof(buffer));
    } else return false;
    if(written<0) return false;
    formatted.assign(buffer,static_cast<std::size_t>(written));
    return true;
  }

  /// @brief Evaluates typed text and formats the result for a field. Blank text means 0.
  /// @param type Field type.
  /// @param expression Typed text.
  /// @param formatted Receives the field value text.
  /// @return False when the text is invalid or the result does not fit the type.
  inline bool normalize_numeric_expression(sdk::FieldType type,std::string_view expression,std::string &formatted) {
    if(expression.find_first_not_of(" \t\r\n")==std::string_view::npos) expression="0";
    double value=0;
    return evaluate_numeric_expression(expression,value) && format_numeric_value(type,value,formatted);
  }
}

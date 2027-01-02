// The shared input names on the desktop SDL port: blit::button_names, parse_binding_line() and the SDL
// physical-name listing, which InputActions::load() and the editor's Input panel both use.
#include "input_actions.hpp"
#include "engine/api.hpp"

#include <SDL_gamecontroller.h>
#include <SDL_scancode.h>
#include <gtest/gtest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

TEST(InputNames, EveryButtonNameRoundTripsAndNamesASingleDistinctButton) {
  std::set<std::string> names;
  uint32_t seen = 0;
  for(const auto &entry : blit::button_names) {
    EXPECT_TRUE(names.insert(entry.name).second) << entry.name;
    EXPECT_EQ(entry.button & (entry.button - 1), 0u) << entry.name << " is a single bit";
    EXPECT_EQ(seen & entry.button, 0u) << entry.name;
    seen |= entry.button;
    EXPECT_STREQ(sdk::button_name(entry.button), entry.name);
    blit::Button parsed{};
    ASSERT_TRUE(sdk::button_from_name(entry.name, parsed)) << entry.name;
    EXPECT_EQ(parsed, entry.button);
  }
  blit::Button unchanged = blit::Button::B;
  EXPECT_FALSE(sdk::button_from_name("a", unchanged));
  EXPECT_EQ(unchanged, blit::Button::B);
  EXPECT_EQ(sdk::button_name(blit::Button{}), nullptr);
  EXPECT_EQ(sdk::button_name(static_cast<blit::Button>(blit::Button::A | blit::Button::B)), nullptr);
}

TEST(InputNames, ButtonBitsNeverChangeBecauseBuiltGamesContainThem) {
  const struct { const char *name; uint32_t bit; } expected[] = {
    {"DPAD_LEFT", 1}, {"DPAD_RIGHT", 2}, {"DPAD_UP", 4}, {"DPAD_DOWN", 8}, {"A", 16}, {"B", 32}, {"X", 64}, {"Y", 128},
    {"MENU", 256}, {"HOME", 512}, {"JOYSTICK", 1024}, {"L", 2048}, {"R", 4096}, {"R2", 8192}, {"L2", 16384}};
  for(const auto &entry : expected) {
    blit::Button button{};
    ASSERT_TRUE(sdk::button_from_name(entry.name, button)) << entry.name;
    EXPECT_EQ(button, entry.bit) << entry.name;
  }
}

TEST(InputNames, ParseAcceptsRowsWithSpacedNamesAndAnyCase) {
  const auto row = sdk::parse_binding_line("  roll\tkeyboard   left shift \r");
  ASSERT_EQ(row.kind, sdk::BindingLineKind::Binding);
  EXPECT_EQ(row.action, "roll");
  EXPECT_EQ(row.device, sdk::InputDevice::Keyboard);
  EXPECT_EQ(row.physical, "left shift");
  EXPECT_EQ(row.code, SDL_SCANCODE_LSHIFT);
  EXPECT_EQ(row.error, nullptr);

  const auto pad = sdk::parse_binding_line("jump gamepad dpleft");
  ASSERT_EQ(pad.kind, sdk::BindingLineKind::Binding);
  EXPECT_EQ(pad.device, sdk::InputDevice::Gamepad);
  EXPECT_EQ(pad.code, SDL_CONTROLLER_BUTTON_DPAD_LEFT);

  for(const char *ignored : {"", "   \t", "# comment", "  # indented comment"})
    EXPECT_EQ(sdk::parse_binding_line(ignored).kind, sdk::BindingLineKind::Ignored) << ignored;
}

TEST(InputNames, ParseRejectsBadRowsButKeepsTheFieldsOfAnUnknownName) {
  for(const char *bad : {"jump", "jump keyboard", "jump mouse Left", "jump  keyboard  \t", "jump fallback", "jump fallback \t"}) {
    const auto line = sdk::parse_binding_line(bad);
    EXPECT_EQ(line.kind, sdk::BindingLineKind::BadSyntax) << bad;
    EXPECT_NE(line.error, nullptr) << bad;
  }
  EXPECT_EQ(sdk::parse_binding_line(std::string_view("jump keyboard \0A", 16)).kind, sdk::BindingLineKind::BadSyntax);

  const auto key = sdk::parse_binding_line("jump keyboard Not A Key");
  ASSERT_EQ(key.kind, sdk::BindingLineKind::UnknownName);
  EXPECT_EQ(key.action, "jump");
  EXPECT_EQ(key.physical, "Not A Key");
  EXPECT_NE(key.error, nullptr);
  // Controller names are only valid on the gamepad, and key names only on the keyboard.
  EXPECT_EQ(sdk::parse_binding_line("jump keyboard dpleft").kind, sdk::BindingLineKind::UnknownName);
  EXPECT_EQ(sdk::parse_binding_line("jump gamepad Space").kind, sdk::BindingLineKind::UnknownName);
}

TEST(InputNames, ParseReadsFallbackRowsWithCaseSensitiveButtonNames) {
  const auto row = sdk::parse_binding_line("  jump\tfallback   DPAD_LEFT \r");
  ASSERT_EQ(row.kind, sdk::BindingLineKind::Fallback);
  EXPECT_EQ(row.action, "jump");
  EXPECT_EQ(row.physical, "DPAD_LEFT");
  EXPECT_EQ(row.fallback, blit::Button::DPAD_LEFT);
  EXPECT_EQ(row.error, nullptr);
  for(const auto &entry : blit::button_names) {
    const auto line = sdk::parse_binding_line(std::string("act fallback ") + entry.name);
    EXPECT_EQ(line.kind, sdk::BindingLineKind::Fallback) << entry.name;
    EXPECT_EQ(line.fallback, entry.button) << entry.name;
  }
  const auto none = sdk::parse_binding_line("photo fallback none");
  ASSERT_EQ(none.kind, sdk::BindingLineKind::Fallback);
  EXPECT_EQ(none.fallback, blit::Button{});

  for(const char *unknown : {"jump fallback a", "jump fallback TRIGGER", "jump fallback A B", "jump fallback NONE"}) {
    const auto line = sdk::parse_binding_line(unknown);
    EXPECT_EQ(line.kind, sdk::BindingLineKind::UnknownButton) << unknown;
    EXPECT_EQ(line.action, "jump") << unknown;
    EXPECT_NE(line.error, nullptr) << unknown;
  }
  EXPECT_EQ(sdk::parse_binding_line("jump fallback A B").physical, "A B");
  EXPECT_EQ(sdk::parse_binding_line("jump Fallback A").kind, sdk::BindingLineKind::BadSyntax);
}

TEST(InputNames, EveryListedNameParsesBackToItsOwnCode) {
  for(const auto device : sdk::input_devices) {
    const auto names = sdk::physical_names(device);
    ASSERT_FALSE(names.empty());
    std::set<uint16_t> codes;
    for(const char *name : names) {
      uint16_t code = 0;
      ASSERT_TRUE(sdk::physical_code(device, name, code)) << name;
      EXPECT_TRUE(codes.insert(code).second) << name << " is listed once";
      EXPECT_STREQ(sdk::physical_name(device, code), name);
    }
  }
  const auto keys = sdk::physical_names(sdk::InputDevice::Keyboard);
  const auto listed = [&](const char *name) {
    for(const char *key : keys) if(std::strcmp(key, name) == 0) return true;
    return false;
  };
  EXPECT_TRUE(listed("Space"));
  EXPECT_TRUE(listed("Left Shift"));
  EXPECT_EQ(sdk::physical_names(sdk::InputDevice::Gamepad).size(), static_cast<std::size_t>(SDL_CONTROLLER_BUTTON_MAX));
}

TEST(InputNames, LoadAcceptsExactlyTheFilesTheSharedParserAccepts) {
  const std::string path = "blit-input-names-test.bindings";
  const char *const cases[] = {
    "jump keyboard Space\n# comment\n\njump gamepad a\n",
    "jump keyboard Not A Key\n",
    "jump mouse Left\n",
    "jump keyboard\n",
    "jump gamepad Space\n",
    "jump fallback A\njump keyboard Space\n",
    "jump fallback none\n",
    "jump fallback TRIGGER\n",
  };
  for(const char *text : cases) {
    bool expected = true;
    std::string_view rest = text;
    while(!rest.empty()) {
      const auto end = rest.find('\n');
      const auto kind = sdk::parse_binding_line(rest.substr(0, end)).kind;
      expected = expected && (kind == sdk::BindingLineKind::Ignored || kind == sdk::BindingLineKind::Binding ||
                              kind == sdk::BindingLineKind::Fallback);
      rest.remove_prefix(end == rest.npos ? rest.size() : end + 1);
    }
    {
      std::ofstream file(path, std::ios::binary);
      file << text;
    }
    sdk::InputActions input;
    EXPECT_EQ(input.load(path), expected) << text;
  }
  std::filesystem::remove(path);
}

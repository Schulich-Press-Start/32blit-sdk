#include "progress_store.hpp"
#include "module_test_api.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace {
  namespace fs = std::filesystem;

  class SaveDirectory : public testing::Test {
  protected:
    void SetUp() override {
      const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
      root = fs::temp_directory_path() / ("blit-save-test-" + std::to_string(stamp));
      ASSERT_TRUE(fs::create_directory(root));
      module_test::save_path = root.u8string();
      module_test::reset_log();
    }
    void TearDown() override {
      std::error_code ignored;
      fs::permissions(root, fs::perms::owner_all, fs::perm_options::add, ignored);
      fs::remove_all(root, ignored);
    }

    void put(const char *name, const std::string &bytes) {
      std::ofstream out(root / name, std::ios::binary);
      out << bytes;
      out.close();
      ASSERT_TRUE(out);
    }
    std::string contents(const char *name) {
      std::ifstream in(root / name, std::ios::binary);
      return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    fs::path root;
  };
}

TEST_F(SaveDirectory, ReadProgressTellsMissingFromOversizeAndInvalidNames) {
  std::string payload = "stale", error;
  EXPECT_EQ(sdk::read_progress("absent.txt", 16, payload, error), sdk::ProgressReadResult::missing);
  EXPECT_TRUE(payload.empty());
  EXPECT_TRUE(error.empty());

  put("big.txt", "0123456789");
  EXPECT_EQ(sdk::read_progress("big.txt", 9, payload, error), sdk::ProgressReadResult::error);
  EXPECT_TRUE(payload.empty());
  EXPECT_FALSE(error.empty());
  EXPECT_EQ(sdk::read_progress("big.txt", 10, payload, error), sdk::ProgressReadResult::loaded);
  EXPECT_EQ(payload, "0123456789");

  for(const char *name : {"../escape.txt", "sub/file.txt", "CON", "trailing.", ""}) {
    EXPECT_EQ(sdk::read_progress(name, 16, payload, error), sdk::ProgressReadResult::error) << name;
    EXPECT_FALSE(error.empty()) << name;
  }
}

TEST_F(SaveDirectory, FailedWriteKeepsThePreviousFile) {
  std::string error;
  ASSERT_TRUE(sdk::write_progress("slot.txt", "old", error)) << error;
#ifdef _WIN32
  // An open handle without delete sharing makes the replacing move fail.
  std::ifstream holder(root / "slot.txt", std::ios::binary);
  ASSERT_TRUE(holder);
  EXPECT_FALSE(sdk::write_progress("slot.txt", "new", error));
  holder.close();
#else
  if(geteuid() == 0) GTEST_SKIP() << "root ignores directory permissions";
  // Without write permission the staged copy cannot be created next to the save.
  fs::permissions(root, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
                  fs::perm_options::remove);
  EXPECT_FALSE(sdk::write_progress("slot.txt", "new", error));
  fs::permissions(root, fs::perms::owner_write, fs::perm_options::add);
#endif
  EXPECT_FALSE(error.empty());
  EXPECT_EQ(contents("slot.txt"), "old");
}

TEST_F(SaveDirectory, RecordValuesWithSpacesQuotesAndLineBreaksRoundTrip) {
  sdk::SaveRecord saved("garden-walk", 2);
  ASSERT_TRUE(saved.set("name", "Ann \"the\" Gardener"));
  ASSERT_TRUE(saved.set("notes", "line one\nline \\two\r"));
  ASSERT_TRUE(saved.set("coins", -42));
  ASSERT_TRUE(sdk::write_record("slot.txt", saved));

  sdk::SaveRecord loaded("garden-walk", 2);
  ASSERT_EQ(sdk::read_record("slot.txt", loaded), sdk::ProgressReadResult::loaded);
  EXPECT_EQ(loaded.text("name"), "Ann \"the\" Gardener");
  EXPECT_EQ(loaded.text("notes"), "line one\nline \\two\r");
  int coins = 0;
  EXPECT_TRUE(loaded.number("coins", coins));
  EXPECT_EQ(coins, -42);
  EXPECT_EQ(loaded.saved_version(), 2);
  int unchanged = 7;
  EXPECT_FALSE(loaded.number("name", unchanged));
  EXPECT_FALSE(loaded.number("absent", unchanged));
  EXPECT_EQ(unchanged, 7);
  EXPECT_TRUE(loaded.text("absent").empty());
}

TEST_F(SaveDirectory, NewerVersionOrOtherGameIsRejectedAndLeavesValues) {
  sdk::SaveRecord newer("garden-walk", 3);
  ASSERT_TRUE(newer.set("scene", "meadow"));
  ASSERT_TRUE(sdk::write_record("slot.txt", newer));

  sdk::SaveRecord current("garden-walk", 2);
  ASSERT_TRUE(current.set("scene", "garden"));
  EXPECT_EQ(sdk::read_record("slot.txt", current), sdk::ProgressReadResult::error);
  EXPECT_EQ(current.text("scene"), "garden");
  EXPECT_EQ(current.saved_version(), 0);
  EXPECT_EQ(module_test::log_count, 1);

  sdk::SaveRecord other("tower-defense", 9);
  EXPECT_EQ(sdk::read_record("slot.txt", other), sdk::ProgressReadResult::error);
  EXPECT_EQ(sdk::read_record("absent.txt", other), sdk::ProgressReadResult::missing);
}

TEST_F(SaveDirectory, OlderVersionLoadsSoTheGameCanMigrateIt) {
  put("slot.txt", "garden-walk 1\ncheckpoint=shed\n");
  sdk::SaveRecord record("garden-walk", 2);
  ASSERT_EQ(sdk::read_record("slot.txt", record), sdk::ProgressReadResult::loaded);
  EXPECT_EQ(record.saved_version(), 1);
  EXPECT_EQ(record.text("checkpoint"), "shed");
}

TEST_F(SaveDirectory, DamagedRecordIsAnError) {
  sdk::SaveRecord record("garden-walk", 1);
  for(const char *bytes : {"", "garden-walk\n", "garden-walk 1\nno equals sign\n", "garden-walk 1\nk=bad\\q\n",
                           "garden-walk 1\nk=a\nk=b\n"}) {
    put("slot.txt", bytes);
    EXPECT_EQ(sdk::read_record("slot.txt", record), sdk::ProgressReadResult::error) << bytes;
  }
  EXPECT_FALSE(record.set("bad=key", "x"));
  EXPECT_FALSE(record.set("", "x"));
}

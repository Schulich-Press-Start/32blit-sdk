// The folder of safety copies: when copies are written and deleted, and what the next editor finds.
#include "../safety_copies.hpp"
#include "check.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
  using editor::SafetyContent;
  using editor::SafetyCopies;
  using editor::UnsavedFile;

  std::string read(const fs::path &path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
  }

  void write(const fs::path &path, const std::string &text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
  }

  size_t count(const fs::path &folder, const char *extension = ".copy") {
    size_t found = 0;
    std::error_code error;
    for(fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) found += it->path().extension() == extension;
    return found;
  }

  struct Fixture {
    editor::test::TemporaryFolder folder{"blit-safety-copies"};
    fs::path copies = folder.root / "user/copies", project = folder.root / "project";
    int captures = 0;

    Fixture() { write(project / "notes.txt", "old"); }
    std::unique_ptr<SafetyCopies> start(SafetyCopies::Limits limits = {}) const {
      return std::make_unique<SafetyCopies>(copies, project, nullptr, limits);
    }
    UnsavedFile file(uint64_t revision, std::string bytes, std::string path = "notes.txt", std::string base = "old") {
      return {"Document", path, revision, [this, path, base, bytes] {
        ++captures;
        return [=] { return SafetyContent{{editor::SafetyFile{path, base, bytes}}, {}}; };
      }};
    }
    // An edit at `now`, seen again once the user paused, and the copy on the disk.
    void copy(SafetyCopies &copies, const std::vector<UnsavedFile> &files, double now = 0) {
      copies.update(files, now);
      copies.update(files, now + SafetyCopies::pause_ms);
      copies.wait();
    }
    static std::vector<SafetyCopies::Leftover> leftovers(SafetyCopies &copies) {
      copies.wait();
      auto found = copies.take_leftovers();
      CHECK(found);
      return std::move(*found);
    }
  };

  void copies_follow_a_pause_or_the_interval_and_skip_what_did_not_change() {
    Fixture test;
    auto copies = test.start();
    copies->set_interval(60);
    copies->update({test.file(1, "a")}, 0);
    copies->update({test.file(1, "a")}, 2900);
    CHECK(test.captures == 0);
    copies->update({test.file(1, "a")}, 3000);
    CHECK(test.captures == 1);
    copies->wait();
    for(double now = 4000; now < 200000; now += 1000) copies->update({test.file(1, "a")}, now);
    CHECK(test.captures == 1);
    // Edits without a pause are copied once per interval.
    uint64_t revision = 1;
    for(double now = 200000; now < 260000; now += 1000) copies->update({test.file(++revision, std::to_string(revision))}, now);
    CHECK(test.captures == 1);
    copies->update({test.file(++revision, "b")}, 260000);
    CHECK(test.captures == 2);
    copies->wait();
    CHECK(count(test.copies) == 1 && read(test.project / "notes.txt") == "old");
  }

  void a_copy_goes_away_with_the_unsaved_edit() {
    Fixture test;
    auto copies = test.start();
    test.copy(*copies, {test.file(1, "a"), test.file(1, "b", "other.txt")});
    CHECK(count(test.copies) == 2);
    copies->update({test.file(1, "b", "other.txt")}, 5000);
    copies->wait();
    CHECK(count(test.copies) == 1);
    // Undone by hand back to the file on disk.
    test.copy(*copies, {test.file(2, "old", "other.txt")}, 6000);
    CHECK(count(test.copies) == 0);
  }

  void a_closed_editor_leaves_nothing_and_a_crashed_one_leaves_its_copy() {
    Fixture test;
    auto copies = test.start();
    test.copy(*copies, {test.file(1, "a")});
    copies->remove_on_close(true);
    copies.reset();
    CHECK(!fs::exists(test.copies));

    copies = test.start();
    test.copy(*copies, {test.file(1, "new\r\nwork")});
    copies.reset();
    copies = test.start();
    const auto found = Fixture::leftovers(*copies);
    CHECK(found.size() == 1 && found[0].path == "notes.txt" && found[0].kind == "Document");
    CHECK(found[0].disk == SafetyCopies::Disk::Same && found[0].saved > 0);
    CHECK(SafetyCopies::read(found[0]).files[0].bytes == "new\r\nwork");
    // Deciding later offers it again.
    copies->remove_on_close(true);
    copies.reset();
    copies = test.start();
    const auto again = Fixture::leftovers(*copies);
    CHECK(again.size() == 1);
    copies->discard(again[0]);
    copies->remove_on_close(true);
    copies.reset();
    CHECK(!fs::exists(test.copies));
  }

  void the_state_of_the_real_file_is_reported() {
    using Disk = SafetyCopies::Disk;
    const auto state = [](const auto &change) {
      Fixture test;
      auto copies = test.start();
      auto draft = test.file(1, "draft", "draft.txt");
      draft.capture = [] { return [] { return SafetyContent{{editor::SafetyFile{"draft.txt", std::nullopt, "draft"}}, {}}; }; };
      test.copy(*copies, {test.file(1, "a"), draft});
      copies.reset();
      change(test.project);
      copies = test.start();
      std::map<std::string, SafetyCopies::Leftover> found;
      for(auto &copy : Fixture::leftovers(*copies)) found.emplace(copy.path, std::move(copy));
      return found;
    };
    auto found = state([](const fs::path &project) { write(project / "notes.txt", "pulled"); });
    CHECK(found.at("notes.txt").disk == Disk::Changed && found.at("notes.txt").disk_saved > 0);
    CHECK(found.at("draft.txt").disk == Disk::NeverSaved);
    found = state([](const fs::path &project) {
      fs::remove(project / "notes.txt");
      write(project / "draft.txt", "someone else's");
    });
    CHECK(found.at("notes.txt").disk == Disk::Missing && found.at("draft.txt").disk == Disk::Changed);
    // The crash came after the save: there is nothing to restore.
    found = state([](const fs::path &project) { write(project / "notes.txt", "a"); });
    CHECK(!found.count("notes.txt") && found.size() == 1);
  }

  void two_editors_keep_to_their_own_copies() {
    Fixture test;
    auto crashed = test.start();
    test.copy(*crashed, {test.file(1, "crashed")});
    crashed.reset();

    auto first = test.start();
    CHECK(Fixture::leftovers(*first).size() == 1);
    test.copy(*first, {test.file(1, "first")});
    // The second editor sees neither the first one's copy nor the leftover the first one is asking about.
    auto second = test.start({std::chrono::hours(0), 0});
    CHECK(Fixture::leftovers(*second).empty());
    test.copy(*second, {test.file(1, "second")});
    CHECK(count(test.copies) == 3);
    second->remove_on_close(true);
    second.reset();
    CHECK(count(test.copies) == 2);
  }

  void a_restored_copy_stays_until_the_document_is_saved() {
    Fixture test;
    auto copies = test.start();
    test.copy(*copies, {test.file(1, "a")});
    copies.reset();
    copies = test.start();
    const auto found = Fixture::leftovers(*copies);
    copies->adopt(found[0], 0);
    copies->wait();
    // A second crash right after restoring loses nothing.
    copies.reset();
    copies = test.start();
    const auto again = Fixture::leftovers(*copies);
    CHECK(again.size() == 1);
    copies->adopt(again[0], 0);
    copies->update({test.file(7, "a")}, 10);
    copies->wait();
    CHECK(count(test.copies) == 1);
    copies->update({}, 20);
    copies->wait();
    CHECK(count(test.copies) == 0);
  }

  void old_copies_are_limited_in_age_and_size() {
    Fixture test;
    const auto crash = [&](const char *path, int days) {
      auto copies = test.start();
      test.copy(*copies, {test.file(1, std::string(1000, 'x'), path)});
      copies.reset();
      for(const auto &entry : fs::recursive_directory_iterator(test.copies))
        if(entry.path().extension() == ".copy" && read(entry.path()).find(path) != std::string::npos)
          fs::last_write_time(entry.path(), fs::file_time_type::clock::now() - std::chrono::hours(24 * days));
    };
    crash("old.txt", 31);
    crash("middle.txt", 3);
    crash("new.txt", 1);
    {
      auto copies = test.start();
      const auto found = Fixture::leftovers(*copies);
      CHECK(found.size() == 2);
    }
    auto copies = test.start({std::chrono::hours(24 * 30), 1500});
    const auto found = Fixture::leftovers(*copies);
    CHECK(found.size() == 1 && found[0].path == "new.txt");
  }

  void a_failing_copy_reports_once_and_tries_again_later() {
    Fixture test;
    // A file where the folder should be.
    write(test.folder.root / "user", "");
    auto copies = test.start();
    test.copy(*copies, {test.file(1, "a")});
    copies->update({test.file(1, "a")}, 4000);
    CHECK(copies->problem().find("notes.txt") == 0 && !copies->last_copy());
    CHECK(test.captures == 1);
    copies->update({test.file(2, "b")}, 30000);
    copies->update({test.file(2, "b")}, 40000);
    CHECK(test.captures == 1);
    fs::remove(test.folder.root / "user");
    copies->update({test.file(2, "b")}, 64000);
    copies->wait();
    copies->update({test.file(2, "b")}, 65000);
    CHECK(test.captures == 2 && copies->problem().empty() && copies->last_copy() && count(test.copies) == 1);
    // A document that cannot be written does not stop the others.
    auto broken = test.file(1, "", "broken.txt");
    broken.capture = []() -> std::function<SafetyContent()> { throw std::runtime_error("too large"); };
    test.copy(*copies, {test.file(2, "b"), broken, test.file(1, "c", "third.txt")}, 70000);
    copies->update({test.file(2, "b"), broken, test.file(1, "c", "third.txt")}, 74000);
    CHECK(copies->problem() == "broken.txt: too large" && count(test.copies) == 2);
  }

  void a_damaged_copy_is_not_offered() {
    Fixture test;
    auto copies = test.start();
    test.copy(*copies, {test.file(1, "some work")});
    copies.reset();
    for(const auto &entry : fs::recursive_directory_iterator(test.copies))
      if(entry.path().extension() == ".copy") fs::resize_file(entry.path(), fs::file_size(entry.path()) - 2);
    copies = test.start();
    CHECK(Fixture::leftovers(*copies).empty());
  }

  void switching_copies_off_deletes_them() {
    Fixture test;
    auto copies = test.start();
    test.copy(*copies, {test.file(1, "a")});
    copies->set_interval(0);
    test.copy(*copies, {test.file(2, "b")}, 10000);
    CHECK(count(test.copies) == 0 && test.captures == 1);
  }
}

int main() {
  copies_follow_a_pause_or_the_interval_and_skip_what_did_not_change();
  a_copy_goes_away_with_the_unsaved_edit();
  a_closed_editor_leaves_nothing_and_a_crashed_one_leaves_its_copy();
  the_state_of_the_real_file_is_reported();
  two_editors_keep_to_their_own_copies();
  a_restored_copy_stays_until_the_document_is_saved();
  old_copies_are_limited_in_age_and_size();
  a_failing_copy_reports_once_and_tries_again_later();
  a_damaged_copy_is_not_offered();
  switching_copies_off_deletes_them();
  std::puts("Safety copy tests passed");
}

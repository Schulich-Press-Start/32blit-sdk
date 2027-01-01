#include "build_state.hpp"
#include "project_file_publication.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <sstream>
#include <unordered_set>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace editor {
  namespace fs = std::filesystem;

  namespace {
    constexpr std::string_view record_header = "blit-build-state 1";
    constexpr const char *record_name = ".blit-build-state";
    // The configuration Build & Run builds.
    constexpr const char *configuration = "Debug";

    // FNV-1a. The result is only compared with one written by the same function.
    std::uint64_t hash(std::string_view text, std::uint64_t seed = 14695981039346656037u) {
      for(const char ch : text) seed = (seed ^ static_cast<unsigned char>(ch)) * 1099511628211u;
      return seed;
    }

    // Keeps 0 free for "not recorded".
    std::uint64_t nonzero(std::uint64_t value) { return value ? value : 1; }

    std::string read_bytes(const fs::path &path) {
      std::ifstream input(path, std::ios::binary);
      return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    }

    std::int64_t ticks(fs::file_time_type time) { return static_cast<std::int64_t>(time.time_since_epoch().count()); }

    // Reads a file's time and size with one system call. Returns false when there is no such file.
    bool stamp(const fs::path &path, std::int64_t &time, std::uint64_t &size) {
      std::error_code error;
      const fs::directory_entry entry(path, error);
      if(error || !entry.is_regular_file(error)) return false;
      time = ticks(entry.last_write_time(error));
      size = entry.file_size(error);
      return !error;
    }

    // MSBuild's tracker writes upper-case paths, so a path is compared and stored that way on Windows.
    std::string input_key(const fs::path &path) {
#ifdef _WIN32
      auto text = fs::path(path).make_preferred().wstring();
      CharUpperBuffW(text.data(), static_cast<DWORD>(text.size()));
      return fs::path(text).u8string();
#else
      return path.u8string();
#endif
    }

    std::string lower_extension(const fs::path &path) {
      auto text = path.extension().u8string();
      std::transform(text.begin(), text.end(), text.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
      return text;
    }

    bool is_source(const fs::path &path) {
      const auto extension = lower_extension(path);
      for(const auto *known : {".c", ".cc", ".cpp", ".cxx"}) if(extension == known) return true;
      return false;
    }

    bool is_code(const fs::path &path) {
      if(is_source(path)) return true;
      const auto extension = lower_extension(path);
      for(const auto *known : {".h", ".hh", ".hpp", ".hxx", ".inl"}) if(extension == known) return true;
      return false;
    }

    // Folders whose contents are neither project sources nor data, as in StageScene.cmake.
    bool ignored_folder(const fs::path &path) {
      const auto name = path.filename().u8string();
      std::error_code error;
      return name.front() == '.' || name == "build" || name.substr(0, 6) == "build-" || name.substr(0, 12) == "cmake-build-" ||
             name == "CMakeFiles" || name == "_deps" || name == "__pycache__" || fs::exists(path / "CMakeCache.txt", error) ||
             fs::exists(path / "blit-project.json", error);
    }

    template<class Visit> void visit_project(const fs::path &root, const Visit &visit) {
      std::error_code error;
      for(fs::recursive_directory_iterator entry(root, fs::directory_options::skip_permission_denied, error), end;
          !error && entry != end; entry.increment(error)) {
        std::error_code ignored;
        if(entry->is_directory(ignored)) {
          if(ignored_folder(entry->path())) entry.disable_recursion_pending();
        } else if(entry->path().filename().u8string().front() != '.') visit(*entry);
      }
    }

    // Visits the tracking logs of every target built in this configuration:
    // <dir>/<target>.dir/Debug/<name>.tlog/*.tlog, or x64/Debug/<target>/<name>.tlog/*.tlog for custom targets.
    // kind is ".read." for the files a tool read, or ".write." for those it wrote.
    template<class Visit> void visit_logs(const fs::path &build, const std::string &target, std::string_view kind, const Visit &visit) {
      std::error_code error;
      for(fs::recursive_directory_iterator entry(build, fs::directory_options::skip_permission_denied, error), end;
          !error && entry != end; entry.increment(error)) {
        const auto &path = entry->path();
        const auto name = path.filename().u8string();
        std::error_code ignored;
        if(entry->is_directory(ignored)) {
          // Downloaded sources, and the separate builds that download them.
          const auto ends_with = [&](std::string_view suffix) {
            return name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
          };
          if(name == "CMakeFiles" || ends_with("-src") || ends_with("-subbuild")) entry.disable_recursion_pending();
          continue;
        }
        if(name.find(kind) == name.npos || path.extension() != ".tlog") continue;
        const auto owner = path.parent_path().parent_path();
        if(owner.filename() != configuration && owner.parent_path().filename() != configuration) continue;
        visit(path, name, owner.parent_path().filename().u8string() == target + ".dir");
      }
    }

    // Calls visit(path, root) for each line of a tracking log. Root lines (`^A|B`) name the sources whose inputs follow.
    template<class Visit> void visit_log_lines(const fs::path &path, const Visit &visit) {
      auto bytes = read_bytes(path);
      // The compiler and linker logs are UTF-16; MSBuild's own are UTF-8.
      if(bytes.size() >= 2 && bytes[0] == '\xff' && bytes[1] == '\xfe') {
        std::u16string wide(bytes.size() / 2 - 1, u'\0');
        for(size_t i = 0; i < wide.size(); ++i)
          wide[i] = static_cast<char16_t>(static_cast<unsigned char>(bytes[2 * i + 2]) | static_cast<unsigned char>(bytes[2 * i + 3]) << 8);
        bytes = fs::path(wide).u8string();
      }
      std::string_view text = bytes;
      if(text.substr(0, 3) == "\xef\xbb\xbf") text.remove_prefix(3);
      while(!text.empty()) {
        const auto end = std::min(text.find('\n'), text.size());
        auto line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if(!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if(line.empty()) continue;
        if(line.front() != '^') { visit(line, false); continue; }
        line.remove_prefix(1);
        while(!line.empty()) {
          const auto bar = std::min(line.find('|'), line.size());
          visit(line.substr(0, bar), true);
          line.remove_prefix(std::min(bar + 1, line.size()));
        }
      }
    }

    // Counts the C++ files of a Visual Studio project and of every project it references.
    int project_sources(const fs::path &project, std::unordered_set<std::string> &seen) {
      if(!seen.insert(input_key(project)).second) return 0;
      const auto text = read_bytes(project);
      int count = 0;
      const std::string_view compile = "<ClCompile Include=", reference = "<ProjectReference Include=\"";
      for(auto at = text.find(compile); at != text.npos; at = text.find(compile, at + compile.size())) ++count;
      for(auto at = text.find(reference); at != text.npos; at = text.find(reference, at)) {
        at += reference.size();
        const auto end = text.find('"', at);
        if(end == text.npos) break;
        count += project_sources(fs::u8path(text.substr(at, end - at)), seen);
      }
      return count;
    }
  }

  BuildState::BuildState(const fs::path &root, const std::string &build, std::string target, const std::string &exe,
                         std::string preset)
    : root_(root), build_(root / fs::u8path(build)), exe_(root / fs::u8path(exe)), target_(std::move(target)),
      preset_(std::move(preset)) {}

  fs::path BuildState::stage_script() const {
    return build_ / fs::u8path("blit-stage-" + target_ + "-" + configuration + ".cmake");
  }

  // What CMake cannot notice by itself during a build: the preset, and sources added to or removed from a globbed folder.
  std::uint64_t BuildState::configure_key() const {
    auto key = hash(preset_);
    for(const auto *name : {"CMakePresets.json", "CMakeUserPresets.json"}) {
      const auto text = read_bytes(root_ / name);
      // Included files would need their own record; configure every time instead.
      if(text.find("\"include\"") != text.npos) return 0;
      key = hash(text, hash(name, key));
    }
    // Summed, because folder order differs between file systems.
    std::uint64_t sources = 0;
    visit_project(root_, [&](const fs::directory_entry &entry) {
      if(is_code(entry.path())) sources += hash(entry.path().u8string());
    });
    return nonzero(key ^ sources);
  }

  std::uint64_t BuildState::data_key() const {
    std::uint64_t files = 0;
    visit_project(root_, [&](const fs::directory_entry &entry) {
      if(is_code(entry.path())) return;
      std::error_code error;
      const auto time = ticks(entry.last_write_time(error));
      files += hash(std::to_string(time) + ' ' + std::to_string(entry.file_size(error)), hash(entry.path().u8string()));
    });
    return nonzero(files);
  }

  void BuildState::read() {
    configured_ = staged_ = 0;
    inputs_.clear();
    std::ifstream file(build_ / record_name, std::ios::binary);
    std::string text;
    if(!std::getline(file, text) || text != record_header || !(file >> configured_ >> staged_)) {
      configured_ = staged_ = 0;
      return;
    }
    Input input;
    while(file >> input.time >> input.size >> input.game_only && file.get() == ' ' && std::getline(file, text)) inputs_.emplace(text, input);
  }

  void BuildState::write() const {
    std::ostringstream text;
    text << record_header << '\n' << configured_ << ' ' << staged_ << '\n';
    for(const auto &[path, input] : inputs_) text << input.time << ' ' << input.size << ' ' << input.game_only << ' ' << path << '\n';
    const auto path = build_ / record_name;
    const auto bytes = text.str();
    // Without a record the next run builds in full, so a failure here costs time and nothing else.
    try {
      std::error_code error;
      fs::remove(path, error);
      write_new_file(path, bytes.data(), bytes.size());
    } catch(const std::exception &) {}
  }

  BuildPlan BuildState::plan() {
    // Taken first: a file saved from now on counts as changed, even if the compiler happens to read the new version.
    started_ = ticks(fs::file_time_type::clock::now());
    planned_configure_ = configure_key();
    planned_data_ = data_key();
    changed_.clear();
    read();
    BuildPlan plan;
    std::error_code error;
    plan.configure = configured_ == 0 || configured_ != planned_configure_ || !fs::exists(build_ / "CMakeCache.txt", error);
    if(plan.configure) { inputs_.clear(); return plan; }
    bool game_only = true;
    for(const auto &[path, input] : inputs_) {
      std::int64_t time = 0;
      std::uint64_t size = 0;
      if(stamp(fs::u8path(path), time, size) && time == input.time && size == input.size) continue;
      changed_.push_back(path);
      game_only &= input.game_only;
    }
    if(inputs_.empty() || !game_only || !fs::exists(stage_script(), error)) return plan;
    plan.build = changed_.empty() ? BuildPlan::Build::None : BuildPlan::Build::GameOnly;
    plan.stage = staged_ != planned_data_ || !fs::exists(exe_.parent_path() / "data" / ".blit-scene-files", error);
    return plan;
  }

  void BuildState::configured() {
    configured_ = planned_configure_;
    staged_ = 0;
    inputs_.clear();
    write();
  }

  void BuildState::built(BuildPlan::Build build_step) {
    staged_ = planned_data_;
    if(build_step == BuildPlan::Build::None) { write(); return; }
    inputs_.clear();
    const auto separator = static_cast<char>(fs::path::preferred_separator);
    const auto build = input_key(build_) + separator, objects = input_key(build_ / fs::u8path(target_ + ".dir")) + separator;
    const auto under = [](const std::string &key, const std::string &folder) { return key.compare(0, folder.size(), folder) == 0; };
    // Custom commands may write into the project, as blit_component_metadata() does with registry.json.
    std::unordered_set<std::string> written;
    visit_logs(build_, target_, ".write.", [&](const fs::path &log, const std::string &name, bool) {
      if(name.substr(0, 12) != "CustomBuild.") return;
      visit_log_lines(log, [&](std::string_view path, bool root) { if(!root) written.insert(input_key(fs::u8path(path))); });
    });
    const auto add = [&](const std::string &key, bool game_only) {
      const auto [found, added] = inputs_.try_emplace(key);
      auto &input = found->second;
      input.game_only &= game_only;
      if(!added) return;
      const bool output = under(key, build);
      // Another target has to rebuild a library that only the game links.
      if(output && !under(key, objects)) input.game_only = false;
      // Tools also look for files that do not exist, and delete temporary ones.
      if(!stamp(fs::u8path(key), input.time, input.size)) input.time = -1;
      // The build writes its own outputs after it starts. Anything else that new was saved meanwhile: build it again.
      else if(!output && input.time >= started_ && !written.count(key)) input.time = 0;
    };
    visit_logs(build_, target_, ".read.", [&](const fs::path &log, const std::string &, bool game) {
      visit_log_lines(log, [&](std::string_view path, bool) { add(input_key(fs::u8path(path)), game); });
    });
    for(auto input = inputs_.begin(); input != inputs_.end();) input = input->second.time < 0 ? inputs_.erase(input) : std::next(input);
    // A PRE_BUILD command runs on every build and its inputs are unknown, so such a project is never skipped.
    if(read_bytes(build_ / fs::u8path(target_ + ".vcxproj")).find("<PreBuildEvent>") != std::string::npos) inputs_.clear();
    // No tracking logs either: Ninja and Makefiles check a build quickly themselves.
    if(!inputs_.empty()) {
      Input game;
      if(stamp(exe_, game.time, game.size)) inputs_[input_key(exe_)] = game;
    }
    write();
  }

  int BuildState::sources_to_compile(BuildPlan::Build build) const {
    if(build == BuildPlan::Build::None) return 0;
    if(changed_.empty()) {
      // A first build compiles everything; after that only MSBuild knows.
      bool built_before = false;
      visit_logs(build_, target_, ".read.", [&](const fs::path &, const std::string &, bool) { built_before = true; });
      if(built_before) return 0;
      std::unordered_set<std::string> seen;
      return project_sources(build_ / fs::u8path(target_ + ".vcxproj"), seen);
    }
    const std::unordered_set<std::string> changed(changed_.begin(), changed_.end());
    // A set, because a target built both with and without UseMultiToolTask has two logs for the same sources.
    std::unordered_set<std::string> sources;
    visit_logs(build_, target_, ".read.", [&](const fs::path &log, const std::string &name, bool game) {
      if(name.find("CL.read.") == name.npos || (build == BuildPlan::Build::GameOnly && !game)) return;
      std::string source;
      visit_log_lines(log, [&](std::string_view path, bool root) {
        const auto key = input_key(fs::u8path(path));
        if(root) source = key;
        if(changed.count(key)) sources.insert(log.parent_path().u8string() + source);
      });
    });
    return static_cast<int>(sources.size());
  }

  void BuildProgress::begin(int sources) {
    expected_ = sources;
    compiled_ = 0;
    partial_.clear();
    status_ = "Building...";
  }

  bool BuildProgress::feed(std::string_view output) {
    const auto before = status_;
    for(auto end = output.find('\n'); end != output.npos; end = output.find('\n')) {
      partial_.append(output.substr(0, end));
      line(partial_);
      partial_.clear();
      output.remove_prefix(end + 1);
    }
    partial_.append(output);
    return status_ != before;
  }

  void BuildProgress::line(std::string_view text) {
    while(!text.empty() && (text.back() == '\r' || text.back() == ' ')) text.remove_suffix(1);
    // A build configures again by itself when a CMake file changed.
    if(text.substr(0, 3) == "-- ") { status_ = "Configuring..."; return; }
    const auto file_name = [](std::string_view path) { return path.substr(std::min(path.find_last_of("/\\") + 1, path.size())); };
    if(!text.empty() && text.front() == '[') {
      // Ninja: [3/12] Building CXX object x/game.cpp.o. Makefiles: [ 45%] Building CXX object x/game.cpp.o
      const auto close = text.find("] ");
      if(close == text.npos) return;
      auto step = text.substr(1, close - 1);
      step.remove_prefix(std::min(step.find_first_not_of(' '), step.size()));
      const auto action = text.substr(close + 2);
      if(action.find("Linking ") != action.npos) status_ = "Linking...";
      else if(action.substr(0, 9) == "Building ") {
        auto name = file_name(action);
        name = name.substr(0, name.rfind('.'));
        const auto slash = step.find('/');
        status_ = "Compiling " + (slash == step.npos ? std::string(step)
                                                     : std::string(step.substr(0, slash)) + " of " + std::string(step.substr(slash + 1)));
        status_.append(": ").append(name);
      }
      return;
    }
    // MSBuild names each source on its own line, and each finished target as `name.vcxproj -> path`.
    text.remove_prefix(std::min(text.find_first_not_of(' '), text.size()));
    if(text.find_first_of("/\\:>") != text.npos || !is_source(fs::u8path(text))) {
      if(expected_ && compiled_ >= expected_ && text.find(".vcxproj -> ") != text.npos) status_ = "Linking...";
      return;
    }
    ++compiled_;
    status_ = "Compiling ";
    if(compiled_ <= expected_) status_ += std::to_string(compiled_) + " of " + std::to_string(expected_) + ": ";
    status_.append(text);
  }
}

#include "scene_rename.hpp"
#include "scene_text.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>

namespace editor {
  namespace {
    namespace fs = std::filesystem;
    constexpr size_t scene_file_limit = 1024 * 1024;

    fs::path project_file(const fs::path &root, std::string_view relative) {
      if(relative.size() >= sdk::scene_path_size || !sdk::valid_project_relative_path(relative))
        throw std::runtime_error("Invalid project-relative scene path: " + std::string(relative));
      const auto requested = root / fs::u8path(relative);
      std::error_code error;
      const auto resolved = fs::canonical(requested, error);
      const auto inside = resolved.lexically_relative(root);
      if(error || inside.empty() || *inside.begin() == ".." || resolved != requested ||
         !fs::is_regular_file(resolved, error) || error)
        throw std::runtime_error("Cannot rename through a missing, non-regular or aliased scene file: " + std::string(relative));
      return resolved;
    }

    std::string read_bytes(const fs::path &path) {
      std::ifstream input(path, std::ios::binary | std::ios::ate);
      const auto size = input.tellg();
      if(size < 0 || size > static_cast<std::streamoff>(scene_file_limit))
        throw std::runtime_error("Cannot read scene (maximum 1 MiB): " + path.u8string());
      std::string text(static_cast<size_t>(size), '\0');
      input.seekg(0);
      if(!input.read(text.data(), static_cast<std::streamsize>(text.size())))
        throw std::runtime_error("Cannot read scene: " + path.u8string());
      return text;
    }

    struct Token {
      size_t begin = 0, end = 0;
      bool quoted = false;
      std::string value;
    };

    // Mirrors the scene codec's line token grammar, retaining byte spans. Semantic
    // decisions below always come from the SDK parser and its field metadata.
    class Line {
    public:
      Line(std::string_view text, size_t offset) : text_(text), offset_(offset) {}
      bool done() { skip(); return pos_ == text_.size() || text_[pos_] == '#'; }
      bool take(char c) {
        skip();
        if(pos_ == text_.size() || text_[pos_] != c) return false;
        ++pos_;
        return true;
      }
      Token word() {
        skip();
        const auto begin = pos_;
        while(pos_ < text_.size() && sdk::detail::scene_bare_character(text_[pos_])) ++pos_;
        return {offset_ + begin, offset_ + pos_, false, std::string(text_.substr(begin, pos_ - begin))};
      }
      Token token() {
        skip();
        if(pos_ == text_.size() || text_[pos_] != '"') return word();
        Token token{offset_ + pos_, 0, true, {}};
        ++pos_;
        while(pos_ < text_.size()) {
          unsigned char c = text_[pos_++];
          if(c == '"') { token.end = offset_ + pos_; return token; }
          if(c == '\\') {
            if(pos_ == text_.size()) break;
            c = text_[pos_++];
            if(c != '"' && c != '\\') {
              if(c < '0' || c > '3' || text_.size() - pos_ < 2 ||
                 text_[pos_] < '0' || text_[pos_] > '7' || text_[pos_ + 1] < '0' || text_[pos_ + 1] > '7') break;
              c = static_cast<unsigned char>(((c - '0') << 6) | ((text_[pos_] - '0') << 3) | (text_[pos_ + 1] - '0'));
              pos_ += 2;
            }
          }
          token.value += static_cast<char>(c);
        }
        throw std::runtime_error("Invalid quoted scene token while preparing rename.");
      }
    private:
      void skip() { while(pos_ < text_.size() && (text_[pos_] == ' ' || text_[pos_] == '\t')) ++pos_; }
      std::string_view text_;
      size_t offset_, pos_ = 0;
    };

    struct Source {
      std::string text;
      std::vector<size_t> lines;
      unsigned state = 0;

      Line line(uint32_t number) const {
        if(!number || number > lines.size()) throw std::runtime_error("Invalid parser source line during rename.");
        const auto start = lines[number - 1];
        auto end = text.find('\n', start);
        if(end == std::string::npos) end = text.size();
        if(end > start && text[end - 1] == '\r') --end;
        return Line(std::string_view(text).substr(start, end - start), start);
      }
    };

    struct CatalogueFiles {
      fs::path root;
      std::map<std::string, Source> sources;
      std::set<std::string> included;

      void discover(const std::string &path) {
        auto &source = sources[path];
        if(source.state == 1) throw std::runtime_error("Scene include cycle involving " + path);
        if(source.state == 2) return;
        source.state = 1;
        source.text = read_bytes(project_file(root, path));
        for(size_t offset = 0; offset < source.text.size();) {
          source.lines.push_back(offset);
          const auto end = source.text.find('\n', offset);
          offset = end == std::string::npos ? source.text.size() : end + 1;
        }
        for(uint32_t i = 1; i <= source.lines.size(); ++i) {
          const auto start = source.lines[i - 1];
          if(source.text[start] == ' ' || source.text[start] == '\t') continue;
          auto line = source.line(i);
          if(line.word().value != "include") continue;
          const auto include = line.token();
          if(include.value.empty() || !line.done())
            throw std::runtime_error(path + ':' + std::to_string(i) + ": invalid scene include");
          included.insert(include.value);
          discover(include.value);
        }
        source.state = 2;
      }

      static bool read(void *context, std::string_view path, std::string_view &text) {
        auto &files = *static_cast<CatalogueFiles *>(context);
        const auto source = files.sources.find(std::string(path));
        if(source == files.sources.end()) return false;
        text = source->second.text;
        return true;
      }

      sdk::SceneLimits limits() const {
        uint64_t lines = 1;
        for(const auto &source : sources) lines += source.second.lines.size();
        if(lines > UINT32_MAX / sdk::max_component_fields || sources.size() > UINT32_MAX)
          throw std::runtime_error("Project scene catalogue is too large to rename.");
        return {static_cast<uint32_t>(lines), static_cast<uint32_t>(lines),
                static_cast<uint32_t>(lines * sdk::max_component_fields), static_cast<uint32_t>(sources.size())};
      }

      void parse(sdk::SceneDocument &document, const std::string &path,
                 const sdk::ComponentInfo *types, uint16_t count) {
        sdk::SceneError error;
        if(!sdk::read_scene_authoring(document, path, {this, read}, error, types, count))
          throw std::runtime_error(std::string(error.file) + ':' + std::to_string(error.line) + ": " + error.message);
      }

      void validate(sdk::SceneDocument &document, const sdk::ComponentInfo *types, uint16_t count) {
        for(const auto &source : sources) {
          if(included.count(source.first)) continue;
          parse(document, source.first, types, count);
          std::set<std::string> names;
          for(const auto &object : document.objects())
            if(!object.prefab && *object.name && !names.insert(object.name).second)
              throw std::runtime_error(std::string(document.sources()[object.source].path) + ':' + std::to_string(object.line) +
                                       ": duplicate entity display name '" + object.name + "'");
        }
      }
    };

    std::string spelling(const Token &token, std::string_view replacement) {
      if(!token.quoted) return std::string(replacement);
      std::string text = "\"";
      for(const char c : replacement) {
        if(c == '"' || c == '\\') text += '\\';
        text += c;
      }
      text += '"';
      return text;
    }

    struct Edit { size_t end; std::string text; };
    using Edits = std::map<std::string, std::map<size_t, Edit>>;
    void replace(Edits &edits, const std::string &path, const Token &token, std::string_view value) {
      if(token.begin == token.end) throw std::runtime_error("Missing scene token during rename: " + path);
      auto text = spelling(token, value);
      const auto inserted = edits[path].emplace(token.begin, Edit{token.end, std::move(text)});
      if(!inserted.second && (inserted.first->second.end != token.end || inserted.first->second.text != spelling(token, value)))
        throw std::runtime_error("Conflicting source edits while renaming " + path);
    }

    bool is_target(const sdk::SceneDocument &document, const sdk::SceneObject &object, const SceneRenameTarget &target) {
      return object.prefab == target.prefab && object.key == target.key &&
             document.sources()[object.source].path == target.source;
    }

    struct Binding { bool target; std::string root; };
    using Bindings = std::map<std::pair<std::string, size_t>, Binding>;
    void referent(Bindings &bindings, Edits &edits, const sdk::SceneDocument &document,
                  const SceneRenameTarget &target, const std::string &path, const Token &token,
                  std::string_view replacement, const std::string &root) {
      bool bound = false;
      for(const auto &object : document.objects())
        if(object.prefab == target.prefab && object.key == target.key) { bound = is_target(document, object, target); break; }
      const auto inserted = bindings.emplace(std::make_pair(path, token.begin), Binding{bound, root});
      if(!inserted.second && inserted.first->second.target != bound)
        throw std::runtime_error("Ambiguous scene reference in " + path + ": it binds to different " +
          (target.prefab ? std::string("prefabs") : std::string("entities")) + " in " + inserted.first->second.root +
          " and " + root + ". Split the shared include before renaming.");
      if(bound) replace(edits, path, token, replacement);
    }

    fs::path unused_sibling(const fs::path &file, const char *suffix) {
      static std::atomic<uint64_t> sequence{0};
      const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
      for(;;) {
        auto path = file;
        path += ".scene-rename-" + std::to_string(stamp) + '-' + std::to_string(++sequence) + suffix;
        std::error_code error;
        const auto status = fs::symlink_status(path, error);
        if(status.type() == fs::file_type::not_found) return path;
        if(error) throw std::runtime_error("Cannot stage scene rename beside " + file.u8string() + ": " + error.message());
      }
    }

    void write_bytes(const fs::path &path, const std::string &text) {
      std::ofstream output(path, std::ios::binary | std::ios::trunc);
      if(!output || !output.write(text.data(), static_cast<std::streamsize>(text.size())) || !output.flush())
        throw std::runtime_error("Cannot stage scene rename: " + path.u8string());
      output.close();
      if(output.fail()) throw std::runtime_error("Cannot finish scene rename file: " + path.u8string());
    }

    void remove_temporary(const fs::path &path, std::error_code &error) noexcept {
      // Windows refuses to delete a read-only file, including a staged copy.
      std::error_code ignored;
      if(fs::is_regular_file(fs::symlink_status(path, ignored)))
        fs::permissions(path, fs::perms::owner_write, fs::perm_options::add, ignored);
      fs::remove(path, error);
    }
  }

  std::vector<SceneRenameFile> prepare_scene_rename(const fs::path &root, const std::vector<std::string> &scenes,
      const sdk::ComponentInfo *types, uint16_t count, const SceneRenameTarget &target, std::string_view replacement) {
    if(replacement.size() >= sdk::scene_key_size || !sdk::detail::scene_bare_token(replacement))
      throw std::runtime_error("Scene keys must be nonempty ASCII tokens of at most 63 bytes, without whitespace, quotes, \\, =, # or :.");
    if(!types) throw std::runtime_error("Scene component metadata is required for a project-aware rename.");
    CatalogueFiles files{fs::canonical(root), {}, {}};
    for(const auto &scene : scenes) files.discover(scene);
    files.discover(target.source);
    std::vector<std::string> roots;
    for(const auto &source : files.sources)
      if(!files.included.count(source.first)) roots.push_back(source.first);
    sdk::SceneDocument document(files.limits());
    Edits edits;
    Bindings bindings;
    bool found = false;
    for(const auto &scene : roots) {
      files.parse(document, scene, types, count);
      for(const auto &object : document.objects()) {
        const std::string path = document.sources()[object.source].path;
        auto &source = files.sources.at(path);
        auto line = source.line(object.line);
        line.word();
        const auto key = line.word();
        Token base, name;
        if(!object.prefab) {
          if(line.take(':')) base = line.word();
          if(!line.done()) { line.word(); line.take('='); name = line.token(); }
        }
        if(is_target(document, object, target)) {
          found = true;
          if(replacement == target.key) continue;
          replace(edits, path, key, replacement);
          if(!object.prefab && object.name == target.key) {
            if(replacement.size() >= sdk::string_field_size)
              throw std::runtime_error("The default entity name must fit " + std::to_string(sdk::string_field_size - 1) +
                                       " bytes. Set a custom display name before using a longer key.");
            if(name.end) replace(edits, path, name, replacement);
          }
        }
        if(replacement == target.key) continue;
        if(target.prefab && base.value == target.key)
          referent(bindings, edits, document, target, path, base, replacement, scene);
        if(target.prefab) continue;
        for(auto c = object.first_component; c != sdk::scene_end; c = document.component(c).next) {
          const auto &component = document.component(c);
          const auto *info = document.type(component.type);
          auto fields = source.line(component.line);
          fields.word();
          while(!fields.done()) {
            const auto field_name = fields.word();
            fields.take('=');
            const auto value = fields.token();
            for(uint8_t f = 0; f < info->field_count; ++f) {
              if(info->fields[f].name != field_name.value || info->fields[f].type != sdk::FieldType::Entity) continue;
              if(value.value.size() > 1 && value.value[0] == '@' && std::string_view(value.value).substr(1) == target.key)
                referent(bindings, edits, document, target, path, value, '@' + std::string(replacement), scene);
              break;
            }
          }
        }
      }
    }
    if(!found) throw std::runtime_error("Cannot find " + std::string(target.prefab ? "prefab " : "entity ") + target.key + " in " + target.source);
    if(replacement == target.key) return {};
    std::vector<SceneRenameFile> result;
    for(const auto &file : edits) {
      auto &source = files.sources.at(file.first);
      SceneRenameFile change{file.first, source.text, source.text};
      for(auto edit = file.second.rbegin(); edit != file.second.rend(); ++edit)
        change.after.replace(edit->first, edit->second.end - edit->first, edit->second.text);
      source.text = change.after;
      result.push_back(std::move(change));
    }
    // Parse the complete staged include graph before returning publishable bytes.
    files.validate(document, types, count);
    return result;
  }

  void validate_scene_rename(const fs::path &root, const std::vector<std::string> &scenes,
      const sdk::ComponentInfo *types, uint16_t count, const std::vector<SceneRenameFile> &changes, bool undo) {
    if(changes.empty()) return;
    if(!types) throw std::runtime_error("Scene component metadata is required to validate rename history.");
    CatalogueFiles files{fs::canonical(root), {}, {}};
    for(const auto &scene : scenes) files.discover(scene);
    for(const auto &change : changes) files.discover(change.path);
    for(const auto &change : changes) {
      auto &source = files.sources.at(change.path);
      if(source.text != (undo ? change.after : change.before))
        throw std::runtime_error("Scene changed on disk: " + change.path + ". Reload before changing rename history.");
      // Rename transactions never change include directives, only identifier
      // tokens. Overlay exact old spelling, without reclassifying custom Names.
      source.text = undo ? change.before : change.after;
    }
    sdk::SceneDocument document(files.limits());
    files.validate(document, types, count);
  }

  void publish_scene_rename(const fs::path &root, const std::vector<SceneRenameFile> &files, bool undo) {
    if(files.empty()) return;
    const auto project = fs::canonical(root);
    struct Pending {
      const SceneRenameFile *change;
      fs::path file, stage, backup;
      bool moved = false, published = false;
    };
    std::vector<Pending> pending;
    pending.reserve(files.size());
    // Preflight the entire set before creating temporary files or touching sources.
    for(const auto &change : files) {
      const auto path = project_file(project, change.path);
      for(const auto &previous : pending)
        if(fs::equivalent(previous.file, path)) throw std::runtime_error("Duplicate scene rename file: " + change.path);
      if(read_bytes(path) != (undo ? change.after : change.before))
        throw std::runtime_error("Scene changed on disk: " + change.path + ". Reload before " + (undo ? "undoing" : "applying") + " this rename.");
      pending.push_back({&change, path, unused_sibling(path, ".tmp"), unused_sibling(path, ".bak")});
    }
    try {
      for(auto &file : pending) {
        write_bytes(file.stage, undo ? file.change->before : file.change->after);
        fs::permissions(file.stage, fs::status(file.file).permissions());
      }
      for(auto &file : pending) {
        if(project_file(project, file.change->path) != file.file ||
           read_bytes(file.file) != (undo ? file.change->after : file.change->before))
          throw std::runtime_error("Scene changed during rename: " + file.change->path);
        fs::rename(file.file, file.backup);
        file.moved = true;
        fs::rename(file.stage, file.file);
        file.published = true;
      }
    } catch(const std::exception &error) {
      std::string message = error.what();
      for(auto file = pending.rbegin(); file != pending.rend(); ++file) {
        std::error_code rollback_error;
        if(file->published) {
          try {
            if(project_file(project, file->change->path) != file->file ||
               read_bytes(file->file) != (undo ? file->change->before : file->change->after))
              throw std::runtime_error("Scene was edited during rollback; keeping those edits");
            remove_temporary(file->file, rollback_error);
          } catch(const std::exception &conflict) {
            rollback_error = std::make_error_code(std::errc::state_not_recoverable);
            message += "\n" + std::string(conflict.what());
          }
        }
        if(file->moved && !rollback_error) fs::rename(file->backup, file->file, rollback_error);
        if(rollback_error)
          message += "\nCould not restore " + file->change->path + ": " + rollback_error.message() +
                     ". Original bytes remain at " + file->backup.u8string();
        std::error_code cleanup_error;
        remove_temporary(file->stage, cleanup_error);
      }
      throw std::runtime_error(message);
    }
    for(const auto &file : pending) {
      std::error_code error;
      remove_temporary(file.backup, error);
    }
  }
}

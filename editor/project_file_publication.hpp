#pragma once
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace editor {
/// @brief Resolves where a new project file would go, checking that its folder exists inside the project.
/// @param root Canonical project root.
/// @param relative Project-relative file path.
/// @return Absolute destination: the canonical folder plus the file name. The file itself is not checked.
/// @throws std::runtime_error When the path is empty, absolute or names a folder, or its folder is missing or resolves
///   outside the project.
inline std::filesystem::path new_project_file(const std::filesystem::path &root, const std::filesystem::path &relative) {
    if(relative.empty() || relative.has_root_path() || relative.filename().empty())
        throw std::runtime_error("Enter a project-relative file path.");
    std::error_code error;
    const auto parent = std::filesystem::canonical(root / relative.parent_path(), error);
    if(error || !std::filesystem::is_directory(parent, error)) throw std::runtime_error("Choose an existing project folder.");
    const auto location = parent.lexically_relative(root);
    if(location.empty() || *location.begin() == "..") throw std::runtime_error("Choose a path inside the project.");
    return parent / relative.filename();
}
/// @brief Case-sensitive "ends with" test for project file names, such as ".tileset.json".
/// @param value Name or path to test.
/// @param suffix Required ending; an empty suffix never matches.
/// @return True when `value` ends with `suffix`.
inline bool project_file_has_suffix(std::string_view value, std::string_view suffix) {
    return !suffix.empty() && value.size() >= suffix.size() &&
        value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}
/// @brief Adds a required suffix to a typed name unless it is already there.
/// @param relative Project-relative path typed by the user, with or without the suffix.
/// @param suffix Required suffix, such as ".ui.json".
/// @return The normalized path ending in `suffix`.
/// @throws std::runtime_error When the path is empty or ends in a folder, or the name has a different extension.
inline std::filesystem::path project_file_with_suffix(std::filesystem::path relative, std::string_view suffix) {
    if(relative.empty() || relative.filename().empty() || suffix.empty())
        throw std::runtime_error("Enter a project-relative name.");
    if(project_file_has_suffix(relative.filename().generic_u8string(), suffix)) return relative.lexically_normal();
    if(relative.filename().has_extension())
        throw std::runtime_error("Use a name without an extension or the expected file extension.");
    relative += std::filesystem::u8path(std::string(suffix));
    return relative.lexically_normal();
}
/// @brief Suggests a free file name in a folder: `stem + suffix`, then `stem-2 + suffix`, and so on.
///
/// The folder does not need to exist yet; dialogs create conventional folders only when the file is created.
/// @tparam IsReserved Callable `bool(const std::filesystem::path &relative)`.
/// @param root Project root.
/// @param directory Project-relative folder.
/// @param stem Preferred name without the suffix; "asset" when empty.
/// @param suffix File suffix.
/// @param is_reserved Rejects names that are taken but not yet on disk, such as unsaved new tabs.
/// @return Project-relative path of the first free name.
/// @throws std::runtime_error When the folder is absolute or climbs out with "..", or the stem or suffix holds a
///   path separator.
/// @throws std::system_error When a candidate cannot be inspected.
template<class IsReserved>
inline std::filesystem::path suggested_project_file_path(const std::filesystem::path &root,
        const std::filesystem::path &directory, std::string_view stem, std::string_view suffix,
        IsReserved &&is_reserved) {
    namespace fs = std::filesystem;
    if(root.empty() || directory.empty() || directory.has_root_path() || suffix.empty())
        throw std::runtime_error("Cannot suggest a project file path.");
    for(const auto &part : directory) if(part == "..")
        throw std::runtime_error("Asset folders must stay inside the project.");
    if(suffix.find_first_of("/\\") != suffix.npos || stem.find_first_of("/\\") != stem.npos)
        throw std::runtime_error("Asset names cannot contain path separators.");
    const std::string base = stem.empty() ? "asset" : std::string(stem);
    for(size_t index = 1; ; ++index) {
        std::string filename = base;
        if(index > 1) filename += "-" + std::to_string(index);
        filename.append(suffix.data(), suffix.size());
        const auto candidate = directory / fs::u8path(filename);
        std::error_code error;
        const auto status = fs::symlink_status(root / candidate, error);
        const bool missing = error == std::errc::no_such_file_or_directory ||
                             error == std::errc::not_a_directory ||
                             (!error && status.type() == fs::file_type::not_found);
        if(error && !missing) throw std::system_error(error, "Cannot inspect suggested project path");
        if(missing && !is_reserved(candidate)) return candidate;
    }
}
/// @brief suggested_project_file_path() with no reserved names.
/// @param root Project root.
/// @param directory Project-relative folder.
/// @param stem Preferred name without the suffix.
/// @param suffix File suffix.
/// @return Project-relative path of the first free name.
inline std::filesystem::path suggested_project_file_path(const std::filesystem::path &root,
        const std::filesystem::path &directory, std::string_view stem, std::string_view suffix) {
    return suggested_project_file_path(root, directory, stem, suffix, [](const std::filesystem::path &) { return false; });
}
/// @brief The text shown in a name box for a path: the path without its required suffix.
/// @param relative Project-relative path.
/// @param suffix Suffix the dialog adds back with project_file_with_suffix().
/// @return Generic-form path, with `suffix` removed when present.
inline std::string project_file_input_name(const std::filesystem::path &relative, std::string_view suffix) {
    auto value = relative.generic_u8string();
    if(project_file_has_suffix(value, suffix)) value.resize(value.size() - suffix.size());
    return value;
}
/// @brief Creates a new file without ever replacing an existing one.
///
/// This is the only way the editor publishes a new project file. A partly written file is removed again.
/// @param path Absolute destination.
/// @param data Bytes to write.
/// @param size Number of bytes.
/// @throws std::runtime_error When the file exists or cannot be written.
inline void write_new_file(const std::filesystem::path &path, const void *data, size_t size) {
#ifdef _WIN32
    auto *out = _wfopen(path.c_str(), L"wbx");
#else
    auto *out = std::fopen(path.c_str(), "wbx");
#endif
    if(!out) throw std::runtime_error("Cannot create file (it may already exist): " + path.filename().u8string());
    const bool written = std::fwrite(data, 1, size, out) == size;
    if(std::fclose(out) != 0 || !written) {
        std::error_code error;
        std::filesystem::remove(path, error);
        throw std::runtime_error("Cannot write file: " + path.filename().u8string());
    }
}

/// @brief A complete copy of a file's new contents, written beside it in `<file>.editor-save/`.
///
/// The staging folder is removed again unless publish() renames the copy over the target, so a crash or a failed
/// check never leaves a half-written project file.
class StagedFile {
public:
    /// @brief Writes the staged copy, keeping the target's POSIX permissions when the target exists.
    /// @param path Absolute file to replace or create.
    /// @param bytes New contents.
    /// @throws std::runtime_error When the staging folder already exists or the copy cannot be written.
    StagedFile(const std::filesystem::path &path, std::string_view bytes)
        : target_(path), directory_(staging_folder(path)), staged_(directory_ / path.filename()) {
        namespace fs = std::filesystem;
        std::error_code created;
        if(!fs::create_directory(directory_, created))
            throw std::runtime_error(created ? not_saved() : "A save staging folder already exists: " + directory_.filename().u8string());
        std::ofstream out(staged_, std::ios::binary);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        out.close();
        if(!out) {
            remove();
            throw std::runtime_error("Could not write the staged copy of " + path.filename().u8string());
        }
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
        std::error_code error;
        const auto status = fs::status(path, error);
        if(!error && fs::exists(status)) fs::permissions(staged_, status.permissions() & fs::perms::all);
#endif
    }
    StagedFile(const StagedFile &) = delete;
    StagedFile &operator=(const StagedFile &) = delete;
    /// @brief Removes the staged copy and its folder unless publish() moved the copy away.
    ~StagedFile() { remove(); }

    /// @brief The staged copy, for validation before publishing.
    /// @return Absolute path of the staged file.
    const std::filesystem::path &path() const { return staged_; }

    /// @brief Renames the staged copy over the target.
    /// @throws std::runtime_error When the rename fails, with what to do about it; the target is then untouched.
    void publish() {
        std::error_code error;
        std::filesystem::rename(staged_, target_, error);
        if(error) throw std::runtime_error(not_saved());
    }

private:
    // System messages name the staged copy and two full paths, but not the reason.
    std::string not_saved() const {
        const auto name = target_.filename().u8string();
        std::error_code error;
        const auto status = std::filesystem::status(target_, error);
        if(!error && std::filesystem::exists(status) && (status.permissions() & std::filesystem::perms::owner_write) == std::filesystem::perms::none)
            return name + " is read-only, so it was not saved. Allow changes to the file in its properties, then save again.";
        return name + " was not saved. Close it in other programs, check that you may change files in its folder, then save again.";
    }
    static std::filesystem::path staging_folder(std::filesystem::path path) {
        path += ".editor-save";
        return path;
    }
    void remove() noexcept {
        std::error_code error;
        std::filesystem::remove(staged_, error);
        std::filesystem::remove(directory_, error);
    }
    std::filesystem::path target_, directory_, staged_;
};

/// @brief Replaces a project file through a StagedFile, unless it changed on disk while the copy was written.
/// @param path Absolute file to replace or create.
/// @param bytes New contents.
/// @param unchanged Returns true while the target still holds what the editor loaded; called after staging.
/// @param changed_error Message thrown when `unchanged` returns false.
/// @throws std::runtime_error When staging fails or the file changed; the target is then untouched.
inline void publish_file(const std::filesystem::path &path, std::string_view bytes,
                         const std::function<bool()> &unchanged, const std::string &changed_error) {
    StagedFile staged(path, bytes);
    if(!unchanged()) throw std::runtime_error(changed_error);
    staged.publish();
}

/// @brief Reads a whole file when it is no larger than a limit.
/// @tparam Buffer `std::string` or `std::vector<uint8_t>`.
/// @param path File to read.
/// @param limit Largest accepted size in bytes.
/// @param bytes Receives the contents.
/// @return False when the file is missing, unreadable or larger than `limit`.
template<class Buffer>
inline bool read_file_limited(const std::filesystem::path &path, size_t limit, Buffer &bytes) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const auto size = in.tellg();
    if(!in || size < 0 || static_cast<unsigned long long>(size) > limit) return false;
    bytes.resize(static_cast<size_t>(size));
    return static_cast<bool>(in.seekg(0).read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(size)));
}
}

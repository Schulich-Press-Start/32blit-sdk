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
inline bool project_file_has_suffix(std::string_view value, std::string_view suffix) {
    return !suffix.empty() && value.size() >= suffix.size() &&
        value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}
inline std::filesystem::path project_file_with_suffix(std::filesystem::path relative, std::string_view suffix) {
    if(relative.empty() || relative.filename().empty() || suffix.empty())
        throw std::runtime_error("Enter a project-relative name.");
    if(project_file_has_suffix(relative.filename().generic_u8string(), suffix)) return relative.lexically_normal();
    if(relative.filename().has_extension())
        throw std::runtime_error("Use a name without an extension or the expected file extension.");
    relative += std::filesystem::u8path(std::string(suffix));
    return relative.lexically_normal();
}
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
inline std::filesystem::path suggested_project_file_path(const std::filesystem::path &root,
        const std::filesystem::path &directory, std::string_view stem, std::string_view suffix) {
    return suggested_project_file_path(root, directory, stem, suffix, [](const std::filesystem::path &) { return false; });
}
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
        if(!fs::create_directory(directory_))
            throw std::runtime_error("A save staging folder already exists: " + directory_.filename().u8string());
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
    ~StagedFile() { remove(); }

    /// @brief The staged copy, for validation before publishing.
    /// @return Absolute path of the staged file.
    const std::filesystem::path &path() const { return staged_; }

    /// @brief Renames the staged copy over the target.
    void publish() { std::filesystem::rename(staged_, target_); }

private:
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

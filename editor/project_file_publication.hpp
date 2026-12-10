#pragma once
#include <cstddef>
#include <cstdio>
#include <filesystem>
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
}

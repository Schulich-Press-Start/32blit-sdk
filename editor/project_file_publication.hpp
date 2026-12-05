#pragma once
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <stdexcept>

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

#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>

namespace audioswitch::io {

std::wstring wide(const std::string &utf8);
std::string utf8(const std::wstring &wide_text);
std::string long_path(const std::string &utf8);
std::string join(const std::string &dir, const std::string &name);
std::string temp_dir();
FILE *open_utf8(const std::string &path, const char *mode);
bool write_file(const std::string &path, const void *data, size_t size, std::string &error);
bool append_file(const std::string &path, const void *data, size_t size, std::string &error);
bool read_file(const std::string &path, std::string &out, std::string &error);
uint64_t file_size(const std::string &path);
bool remove_path(const std::string &path);
bool remove_tree(const std::string &path);
bool exists(const std::string &path);
bool ensure_dirs(const std::string &path, std::string &error);

}  // namespace audioswitch::io

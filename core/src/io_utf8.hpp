#pragma once

#include <cstdio>
#include <string>
#include <utility>

namespace audioswitch::io {

std::wstring wide(const std::string &utf8);
std::string long_path(const std::string &utf8);
FILE *open_utf8(const std::string &path, const char *mode);
bool write_file(const std::string &path, const void *data, size_t size, std::string &error);
bool read_file(const std::string &path, std::string &out, std::string &error);
bool remove_path(const std::string &path);
bool remove_tree(const std::string &path);
bool exists(const std::string &path);
bool ensure_dirs(const std::string &path, std::string &error);

}  // namespace audioswitch::io

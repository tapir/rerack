#pragma once

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

inline bool parse_number(const char *text, unsigned long &value) {
  if (!text || !*text)
    return false;
  char *end = nullptr;
  errno = 0;
  value = std::strtoul(text, &end, 0);
  return errno == 0 && end && *end == '\0';
}

inline bool read_file(const char *path, std::vector<std::uint8_t> &data, std::string &error) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    error = std::string("cannot open ") + path;
    return false;
  }
  data.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
  if (file.bad()) {
    error = std::string("cannot read ") + path;
    return false;
  }
  return true;
}

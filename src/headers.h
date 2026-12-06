// SPDX-License-Identifier: GNU General Public License v3.0 or later

#ifndef HEADERS_H
#define HEADERS_H

#include <algorithm>
#include <atomic>
#include <chrono>
#include <charconv>
#include <cctype>
#include <cstddef>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <mutex>
#include <omp.h>
#include <queue>
#include <sstream>
#include <string>
#include <termios.h>
#include <unistd.h>
#include <unordered_set>
#include <unordered_map>
#include <utility>
#include <vector>


namespace fs = std::filesystem;

// Function prototypes

// Case modes

std::string transform_letters(const std::string& name, const std::string& mode, bool directory);
// Files only
std::string remove_numbered_prefix(const std::string& file_string);
std::string append_date_seq(const std::string& file_string);
std::string remove_date_seq(const std::string& file_string);
// Simplified for folders only
std::string get_renamed_folder_name_without_date(const std::string& folder_name);
std::string append_date_suffix_to_folder_name(const std::string& folder_name);

// main

// General
std::string example_transform(const std::string& mode, std::string word, bool ce_flag);
void flushStdin();
void print_error(const std::string& error, std::ostream& os = std::cerr);
void print_verbose_enabled(const std::string& message, std::ostream& os = std::cout);
void printVersionNumber(const std::string& version);
void print_help();
void clearScrollBuffer();
struct Options {
    std::string mode;
    bool parents, extensions, files, folders, symlinks, verbose, skipped, skipped_only;
    int depth;
    fs::path journal;
};
std::string preview_name(const std::string& word, const std::string& mode, bool extension);
int run_rename(const std::vector<std::string>& paths, const Options& options, bool headless);

#endif

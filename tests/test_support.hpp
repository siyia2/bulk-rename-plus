// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace test {
namespace fs = std::filesystem;
using Args = std::vector<std::string>;

inline void system_failure(const char* operation) {
    throw std::system_error(errno, std::generic_category(), operation);
}

struct TempDir {
    fs::path path;
    TempDir() {
        auto pattern = (fs::temp_directory_path() / "bulk-rename-test-XXXXXX").string();
        if (!mkdtemp(pattern.data())) system_failure("mkdtemp");
        path = pattern;
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

inline void write(const fs::path& path, const std::string& data = {}) {
    std::ofstream out(path, std::ios::binary);
    out.write(data.data(), data.size());
    out.close();
    if (!out) throw std::runtime_error("cannot write " + path.string());
}

inline std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path.string());
    return {std::istreambuf_iterator<char>(in), {}};
}

inline std::string strip_ansi(std::string_view input) {
    std::string output;
    output.reserve(input.size());
    for (size_t i = 0; i < input.size();) {
        if (input[i] == '\033' && i + 1 < input.size() && input[i + 1] == '[') {
            i += 2;
            while (i < input.size() && !(input[i] >= '@' && input[i] <= '~')) ++i;
            if (i < input.size()) ++i;
        } else {
            output += input[i++];
        }
    }
    return output;
}

// Use argv directly so spaces and shell metacharacters stay part of a filename.
inline void run(const Args& args, int expected, const fs::path& output = {}, unsigned timeout = 15) {
    std::vector<char*> argv;
    for (const auto& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);
    const std::string errors = output.string() + ".stderr";
    pid_t pid = fork();
    if (pid < 0) system_failure("fork");
    if (pid == 0) {
        if (!output.empty()) {
            int fd = open(output.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
            if (fd < 0 || dup2(fd, STDOUT_FILENO) < 0) _exit(126);
            int err = open(errors.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
            if (err < 0 || dup2(err, STDERR_FILENO) < 0) _exit(126);
            if (err > STDERR_FILENO) close(err);
            if (fd > STDERR_FILENO) close(fd);
        }
        alarm(timeout);
        execv(argv[0], argv.data());
        _exit(127);
    }
    int status;
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR) system_failure("waitpid");
    if (WIFEXITED(status) && WEXITSTATUS(status) == expected) return;
    std::string message = WIFSIGNALED(status) ? "signal " + std::to_string(WTERMSIG(status))
                                              : "unexpected exit " + std::to_string(WEXITSTATUS(status));
    for (const auto& arg : args) message += " " + arg;
    if (!output.empty()) message += "\n" + read(output) + read(errors);
    throw std::runtime_error(message);
}
} // namespace test

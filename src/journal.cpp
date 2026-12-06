// SPDX-License-Identifier: GPL-3.0-or-later
#include "journal.h"
#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <linux/fs.h>
#include <stdexcept>
#include <string>
#include <system_error>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace fs = std::filesystem;
namespace {
const std::string magic = "bulk-rename-plus undo 1\n";

void fail(const char* operation) {
    throw std::system_error(errno, std::generic_category(), operation);
}

void transfer(int fd, off_t at, char* data, size_t size, bool writing) {
    while (size) {
        ssize_t n = writing ? pwrite(fd, data, size, at) : pread(fd, data, size, at);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) fail("journal I/O");
        if (!n) throw std::runtime_error("incomplete undo journal");
        size -= n;
        at += n;
        data += n;
    }
}

void write_at(int fd, off_t at, std::string data) {
    transfer(fd, at, data.data(), data.size(), true);
    if (fdatasync(fd)) fail("sync undo journal");
}

std::string read_at(int fd, off_t at, size_t n) {
    std::string data(n, '\0');
    transfer(fd, at, data.data(), n, false);
    return data;
}

void truncate_at(int fd, off_t at) {
    if (ftruncate(fd, at) || fdatasync(fd)) fail("truncate undo journal");
}

void rename_entry(const fs::path& from, const fs::path& to) {
    if (syscall(SYS_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE))
        throw fs::filesystem_error("rename", from, to, {errno, std::generic_category()});
}

std::string identity(const fs::path& path) {
    struct stat s{};
    if (lstat(path.c_str(), &s)) {
        if (errno == ENOENT) return {};
        fail("inspect rename entry");
    }
    return std::to_string(s.st_dev) + "/" + std::to_string(s.st_ino);
}

off_t end_offset(int fd) {
    auto offset = lseek(fd, 0, SEEK_END);
    if (offset < 0) fail("seek undo journal");
    return offset;
}
}

RenameJournal::~RenameJournal() {
    if (fd >= 0) close(fd);
}

void RenameJournal::create(const fs::path& path) {
    fd = open(path.c_str(), O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0) fail("create new undo journal");
    if (flock(fd, LOCK_EX | LOCK_NB)) fail("lock undo journal");
    write_at(fd, 0, magic);
}

void RenameJournal::move(const fs::path& from, const fs::path& to) {
    if (fd < 0) return rename_entry(from, to);
    std::lock_guard<std::mutex> guard(mutex);
    if (broken) throw std::runtime_error("undo journal write failed earlier");
    auto id = identity(from);
    if (id.empty()) throw std::runtime_error("source disappeared: " + from.string());
    std::string record = "P" + id + '\0' + from.native() + '\0' + to.native();
    uint32_t length = record.size();
    record.append(reinterpret_cast<const char*>(&length), sizeof(length));
    auto start = end_offset(fd);
    broken = true;
    write_at(fd, start, std::move(record));
    try {
        rename_entry(from, to);
    } catch (const fs::filesystem_error&) {
        truncate_at(fd, start);
        broken = false;
        throw;
    }
    write_at(fd, start, "D");
    broken = false;
}

void RenameJournal::undo(const fs::path& path) {
    fd = open(path.c_str(), O_RDWR | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) fail("open undo journal");
    if (flock(fd, LOCK_EX | LOCK_NB)) fail("lock undo journal");
    if (read_at(fd, 0, magic.size()) != magic) throw std::runtime_error("invalid undo journal");
    auto end = end_offset(fd);
    while (end > static_cast<off_t>(magic.size())) {
        uint32_t length;
        auto trailer = end - static_cast<off_t>(sizeof(length));
        if (trailer < static_cast<off_t>(magic.size())) throw std::runtime_error("truncated journal");
        transfer(fd, trailer, reinterpret_cast<char*>(&length), sizeof(length), false);
        auto start = trailer - length;
        if (start < static_cast<off_t>(magic.size()) || length < 6 || length > 1024*1024)
            throw std::runtime_error("invalid journal record length");
        auto data = read_at(fd, start, length);
        auto a = data.find('\0'), b = data.find('\0', a + 1);
        if (a == std::string::npos || b == std::string::npos || data.find('\0', b + 1) != std::string::npos)
            throw std::runtime_error("invalid journal paths");
        auto id = data.substr(1, a - 1);
        fs::path from = data.substr(a + 1, b - a - 1), to = data.substr(b + 1);
        if (id.empty() || !from.is_absolute() || from.parent_path() != to.parent_path() ||
            from == to || from != from.lexically_normal() || to != to.lexically_normal() ||
            from.filename().empty() || to.filename().empty() || std::string("DPU").find(data[0]) == std::string::npos)
            throw std::runtime_error("invalid undo journal record");
        // P is a forward move interrupted before commit. U is an interrupted undo.
        if (data[0] == 'D' || identity(from) != id) {
            if (identity(to) != id)
                throw std::runtime_error("renamed entry missing or replaced: " + to.string());
            if (!identity(from).empty())
                throw std::runtime_error("original name is occupied: " + from.string());
            write_at(fd, start, "U");
            try {
                rename_entry(to, from);
            } catch (const fs::filesystem_error&) {
                write_at(fd, start, "D");
                throw;
            }
        }
        truncate_at(fd, start);
        end = start;
    }
}

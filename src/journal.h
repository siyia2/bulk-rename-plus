// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <filesystem>
#include <mutex>

class RenameJournal {
    int fd = -1;
    bool broken = false;
    std::mutex mutex;
public:
    ~RenameJournal();
    void create(const std::filesystem::path& path);
    void move(const std::filesystem::path& from, const std::filesystem::path& to);
    void undo(const std::filesystem::path& path);
};

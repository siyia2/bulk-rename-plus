// SPDX-License-Identifier: GNU General Public License v3.0 or later
#include "headers.h"
#include <cerrno>
#include <fcntl.h>
#include <linux/fs.h>
#include <map>
#include <string_view>
#include "journal.h"

namespace {
std::string transform(std::string new_name, const std::string& case_input, bool directory) {
    if (case_input == "upper" || case_input == "lower" || case_input == "reverse") {
        // Most extensions are short ASCII strings. Unicode input takes the
        // code-point path below without modifying the original byte sequence.
        if (std::all_of(new_name.begin(), new_name.end(), [](unsigned char c) { return c < 128; })) {
            const bool lower = case_input != "upper", upper = case_input != "lower";
            for (char& c : new_name) {
                if (upper && c >= 'a' && c <= 'z') c -= 'a' - 'A';
                else if (lower && c >= 'A' && c <= 'Z') c += 'a' - 'A';
            }
            return new_name;
        }
        return transform_letters(new_name, case_input, directory);
    }
    if (case_input == "snake") {
        std::replace(new_name.begin(), new_name.end(), ' ', '_');
    } else if (case_input == "rsnake") {
        std::replace(new_name.begin(), new_name.end(), '_', ' ');
    } else if (case_input == "kebab") {
        std::replace(new_name.begin(), new_name.end(), ' ', '-');
    } else if (case_input == "rkebab") {
        std::replace(new_name.begin(), new_name.end(), '-', ' ');
    } else if (case_input == "rnumeric") {
        new_name.erase(std::remove_if(new_name.begin(), new_name.end(), [](unsigned char c) {
            return std::isdigit(c);
        }), new_name.end());
    } else if (case_input == "rbra") {
        new_name.erase(std::remove_if(new_name.begin(), new_name.end(), [](unsigned char c) {
            return c == '[' || c == ']' || c == '{' || c == '}' || c == '(' || c == ')';
        }), new_name.end());
    } else if (case_input == "roperand") {
        new_name.erase(std::remove_if(new_name.begin(), new_name.end(), [](unsigned char c) {
            return c == '-' || c == '+' || c == '>' || c == '<' || c == '=' || c == '*';
        }), new_name.end());
    } else if (case_input == "rsequence") {
        new_name = remove_numbered_prefix(new_name);
    } else if (case_input == "date") {
        new_name = directory ? append_date_suffix_to_folder_name(new_name) : append_date_seq(new_name);
    } else if (case_input == "rdate") {
        new_name = directory ? get_renamed_folder_name_without_date(new_name) : remove_date_seq(new_name);
    } else {
        return transform_letters(new_name, case_input, directory);
    }
    return new_name;
}

std::string extension_name(const fs::path& path, const std::string& mode) {
    auto ext = path.extension().string();
    auto stem = path.stem().string();
    if (mode == "noext") return stem;
    if (mode == "rbak") return ext == ".bak" ? stem : path.filename().string();
    if (mode == "bak") return path.filename().string() + (ext == ".bak" ? "" : ".bak");
    return stem + transform(ext, mode, false);
}

struct Entry {
    fs::path path;
    bool directory;
    std::string base;
};

struct Move {
    fs::path from, to;
    bool directory;
};

// A scan owns its result until the breadth-first wave is complete.
struct DirectoryPlan {
    std::vector<Move> moves;
    std::vector<fs::path> children;
    int skipped_files = 0, skipped_folders = 0;
};

struct Batch {
    const Options& options;
    RenameJournal journal;
    using Groups = std::unordered_map<fs::path, std::vector<Move>>;
    std::map<int, Groups, std::greater<int>> levels;
    std::vector<fs::path> pending;
    std::unordered_set<fs::path> visited, explicit_entries;
    std::atomic<int> files{0}, folders{0}, errors{0};
    int skipped_files = 0, skipped_folders = 0;

    explicit Batch(const Options& opts) : options(opts) {}

    void error(const fs::path& path, const std::string& reason) {
        ++errors;
        print_error("Error: " + path.string() + " (" + reason + ")");
    }

    void skip(DirectoryPlan& result, const fs::path& path, bool directory, const char* reason) {
        ++(directory ? result.skipped_folders : result.skipped_files);
        if (options.skipped)
            print_verbose_enabled("Skipped " + path.string() + " (" + reason + ")");
    }

    void plan(const Entry& entry, const std::string& name, DirectoryPlan& result) {
        if (name == entry.path.filename()) {
            skip(result, entry.path, entry.directory, "name unchanged");
        } else if (name.empty() || name == "." || name == "..") {
            error(entry.path, "invalid resulting name");
        } else {
            result.moves.push_back({entry.path, entry.path.parent_path() / name, entry.directory});
        }
    }

    void order_entries(std::vector<Entry>& entries) {
        if (options.mode == "sequence") {
            for (auto& entry : entries)
                entry.base = remove_numbered_prefix(entry.path.filename().string());
            std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
                if (a.base != b.base) return a.base < b.base;
                return a.path < b.path;
            });
        }
    }

    struct PlanningJob {
        const std::vector<Entry>* entries;
        size_t directory, first, last;
        DirectoryPlan result;
    };

    static constexpr size_t planning_grain = 512;

    void plan_range(const std::vector<Entry>& entries, size_t first, size_t last, DirectoryPlan& result) {
        const size_t width = std::max<size_t>(3, std::to_string(entries.size()).size());
        for (size_t i = first; i < last; ++i) {
            const auto& entry = entries[i];
            std::string name;
            if (options.mode == "sequence") {
                auto number = std::to_string(i + 1);
                name = std::string(width - number.size(), '0') + number + "_" + entry.base;
            } else {
                name = options.extensions ? extension_name(entry.path, options.mode)
                    : transform(entry.path.filename().string(), options.mode, entry.directory);
            }
            plan(entry, name, result);
        }
    }

    void enqueue(const fs::path& directory, int depth) {
        if (depth == options.depth) return;
        // Breadth-first discovery gives an aliased directory its shallowest depth.
        if (visited.insert(directory).second) pending.push_back(directory);
    }

    struct ScanResult {
        DirectoryPlan traversal;
        std::vector<Entry> files, directories;
    };

    void scan(const fs::path& parent, int depth, ScanResult& scan_result) {
        auto& result = scan_result.traversal;
        for (const auto& item : fs::directory_iterator(parent)) {
            const auto& path = item.path();
            try {
                auto link_status = item.symlink_status();
                bool link = fs::is_symlink(link_status);
                if (link && !options.symlinks) {
                    // Classification for reporting is best effort. A broken or
                    // self-referential excluded link must never abort the scan.
                    std::error_code ec;
                    bool dir = item.is_directory(ec);
                    if (dir ? options.folders && !options.extensions : options.files)
                        skip(result, path, dir, "symlink excluded");
                    continue;
                }
                std::error_code status_error;
                auto status = link ? item.status(status_error) : link_status;
                // A dangling or self-referential symlink is still a renameable
                // directory entry. If following it fails, treat the link itself
                // as a file; never follow it for traversal.
                if (link && status_error) status = link_status;
                bool dir = fs::is_directory(status);
                bool selected = dir ? options.folders && !options.extensions : options.files;
                if (dir && depth + 1 != options.depth)
                    result.children.push_back(link ? fs::canonical(path) : path);
                if (!selected || explicit_entries.count(path)) continue;
                if (!dir && !fs::is_regular_file(status) && !(link && status_error)) {
                    skip(result, path, false, "not a regular file");
                    continue;
                }
                (dir ? scan_result.directories : scan_result.files).push_back({path, dir, {}});
            } catch (const fs::filesystem_error& e) {
                error(path, e.what());
            }
        }
    }

    void collect(const fs::path& parent, DirectoryPlan& result) {
        skipped_files += result.skipped_files;
        skipped_folders += result.skipped_folders;
        if (result.moves.empty()) return;
        auto& group = levels[std::distance(parent.begin(), parent.end())][parent];
        if (group.empty()) group = std::move(result.moves);
        else group.insert(group.end(), std::make_move_iterator(result.moves.begin()),
                          std::make_move_iterator(result.moves.end()));
    }

    void discover() {
        for (int depth = 0; !pending.empty(); ++depth) {
            std::vector<fs::path> wave;
            wave.swap(pending);
            std::vector<ScanResult> results(wave.size());
            const int limit = omp_get_max_threads();
            int workers = std::min<size_t>(limit, wave.size());
            #pragma omp parallel for if(workers > 1) num_threads(workers) schedule(dynamic, 1)
            for (size_t i = 0; i < wave.size(); ++i) {
                try {
                    scan(wave[i], depth, results[i]);
                } catch (const fs::filesystem_error& e) {
                    error(wave[i], e.what());
                    results[i] = {};
                    continue;
                }
                for (auto* entries : {&results[i].files, &results[i].directories}) {
                    order_entries(*entries);
                    if (limit == 1 || entries->size() <= planning_grain) {
                        plan_range(*entries, 0, entries->size(), results[i].traversal);
                        std::vector<Entry>().swap(*entries);
                    }
                }
            }
            // Work is known after enumeration. Split large sibling groups and
            // share the chunks across a single team, even in an uneven wave.
            std::vector<PlanningJob> jobs;
            size_t total = 0;

            for (size_t i = 0; i < wave.size(); ++i) {
                collect(wave[i], results[i].traversal);
                for (const auto& child : results[i].traversal.children) enqueue(child, depth + 1);
                for (const auto* entries : {&results[i].files, &results[i].directories}) {
                    total += entries->size();
                    for (size_t first = 0; first < entries->size(); first += planning_grain)
                        jobs.push_back({entries, i, first, std::min(first + planning_grain, entries->size()), {}});
                }
            }
            if (jobs.empty()) continue;
            const int planners = std::min<size_t>({size_t(omp_get_max_threads()), jobs.size(),
                                                   (total + planning_grain - 1) / planning_grain});
            #pragma omp parallel for if(planners > 1) num_threads(planners) schedule(dynamic, 1)
            for (size_t i = 0; i < jobs.size(); ++i) {
                auto& job = jobs[i];
                plan_range(*job.entries, job.first, job.last, job.result);
            }
            for (auto& job : jobs) collect(wave[job.directory], job.result);
        }
    }

    void add_root(fs::path path) {
        if (!options.symlinks) {
            fs::path prefix;
            for (const auto& component : path) {
                prefix /= component;
                if (fs::is_symlink(prefix)) {
                    DirectoryPlan excluded;
                    skip(excluded, prefix, true, "symlink excluded");
                    collect(prefix.parent_path(), excluded);
                    return;
                }
            }
        }
        while (path.has_parent_path() && path != path.root_path() &&
               (path.filename().empty() || path.filename() == ".")) path = path.parent_path();
        if (path.filename() == "." || path.filename() == ".." || path == path.root_path())
            path = fs::canonical(path);
        else
            path = fs::canonical(fs::absolute(path).parent_path()) / path.filename();
        DirectoryPlan result;
        if (options.parents && options.folders && path != path.root_path() &&
            explicit_entries.insert(path).second) {
            auto parent = path.parent_path();
            plan({path, true, {}}, transform(path.filename().string(), options.mode, true),
                 result);
            collect(parent, result);
        }
        enqueue(fs::canonical(path), 0);
    }

    bool execute(const Move& move) {
        try {
            journal.move(move.from, move.to);
        } catch (const std::exception& e) {
            error(move.from, e.what());
            return false;
        }
        ++(move.directory ? folders : files);
        if (options.verbose && !options.skipped_only) {
            auto type = move.directory ? "\033[94mfolder" : "file";
            print_verbose_enabled(std::string("\033[92mRenamed \033[0m") + type + "\033[0m " +
                                  move.from.string() + "\033[38;5;214m -> \033[0m" + move.to.string());
        }
        return true;
    }

    // All moves in a group have the same parent. The immutable move vector
    // owns the strings for the lifetime of these non-owning lookup keys.
    static std::string_view basename(const fs::path& path) {
        std::string_view name = path.native();
        return name.substr(name.rfind('/') + 1);
    }

    void apply(const std::vector<Move>& moves) {
        if (moves.size() == 1) {
            execute(moves.front());
            return;
        }
        std::unordered_map<std::string_view, size_t> sources, target_counts;
        sources.reserve(moves.size());
        target_counts.reserve(moves.size());
        for (size_t i = 0; i < moves.size(); ++i) {
            sources.emplace(basename(moves[i].from), i);
            ++target_counts[basename(moves[i].to)];
        }
        const size_t end = moves.size();
        std::vector<size_t> next(end, end), ready;
        std::vector<char> invalid(end), blocked(end), handled(end);
        for (size_t i = 0; i < end; ++i) {
            const auto& move = moves[i];
            if (target_counts.at(basename(move.to)) > 1) {
                error(move.from, "multiple entries target " + move.to.string());
                invalid[i] = true;
            }
        }
        // Build only unambiguous dependency edges. A move whose target is
        // duplicated cannot vacate its source, so every move depending on that
        // vacancy must remain blocked as well.
        for (size_t i = 0; i < end; ++i) {
            if (invalid[i]) continue;
            const auto& move = moves[i];
            auto occupant = sources.find(basename(move.to));
            if (occupant == sources.end()) ready.push_back(i);
            else if (invalid[occupant->second]) blocked[i] = true;
            else next[occupant->second] = i;
        }
        // Propagate blocked vacancies through chains before executing any move.
        std::queue<size_t> blocked_queue;
        for (size_t i = 0; i < end; ++i)
            if (blocked[i]) blocked_queue.push(i);
        while (!blocked_queue.empty()) {
            size_t i = blocked_queue.front();
            blocked_queue.pop();
            size_t dependent = next[i];
            if (dependent != end && !blocked[dependent]) {
                blocked[dependent] = true;
                blocked_queue.push(dependent);
            }
        }
        // Each unambiguous destination has at most one waiting source.
        // Drain chains in vacancy order. Other directories run concurrently.
        for (auto first : ready) {
            for (auto i = first; i != end; i = next[i]) {
                if (invalid[i] || blocked[i]) break;
                handled[i] = true;
                if (!execute(moves[i])) break;
            }
        }
        for (size_t i = 0; i < end; ++i) {
            if (!handled[i] && !invalid[i])
                error(moves[i].from, "destination remains occupied: " + moves[i].to.string());
        }
    }

    void apply_levels() {
        for (auto& level : levels) {
            auto& groups = level.second;
            if (groups.size() == 1) {
                apply(groups.begin()->second);
                continue;
            }
            std::vector<const std::vector<Move>*> jobs;
            size_t count = 0;
            for (const auto& group : groups) {
                jobs.push_back(&group.second);
                count += group.second.size();
            }
            std::sort(jobs.begin(), jobs.end(), [](const auto* a, const auto* b) {
                return a->size() > b->size();
            });
            int workers = std::min<size_t>({size_t(omp_get_max_threads()), jobs.size(),
                                            (count + 127) / 128});
            #pragma omp parallel for if(workers > 1) num_threads(workers) schedule(dynamic, 1)
            for (size_t i = 0; i < jobs.size(); ++i) apply(*jobs[i]);
        }
    }

};
} // namespace

std::string preview_name(const std::string& word, const std::string& mode, bool extension) {
    if (extension) return extension_name(word, mode);
    if (mode == "sequence") return "001_" + word;
    return transform(word, mode, false);
}

int run_rename(const std::vector<std::string>& paths, const Options& options, bool headless) {
    auto start = std::chrono::steady_clock::now();
    Batch batch(options);
    for (const auto& path : paths) {
        try {
            batch.add_root(path);
        } catch (const fs::filesystem_error& e) {
            batch.error(path, e.what());
        }
    }
    batch.discover();
    if (!options.journal.empty()) {
        try {
            auto path = fs::canonical(fs::absolute(options.journal).parent_path()) /
                        options.journal.filename();
            // The journal must stay accessible even when an explicit root is renamed.
            for (auto parent = path.parent_path(); ; parent = parent.parent_path()) {
                if (batch.visited.count(parent) || batch.explicit_entries.count(parent))
                    throw std::runtime_error("place the undo journal outside the rename tree");
                if (parent == parent.root_path()) break;
            }
            batch.journal.create(path);
        } catch (const std::exception& e) {
            batch.error(options.journal, e.what());
            return 1;
        }
    }
    batch.apply_levels();
    if (!headless || options.verbose) {
        std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
        std::cout << "\nRenamed: " << batch.files << " file(s)";
        if (!options.extensions) std::cout << " && " << batch.folders << " folder(s)";
        std::cout << " | Skipped: " << batch.skipped_files << " file(s)";
        if (!options.extensions) std::cout << " && " << batch.skipped_folders << " folder(s)";
        if (batch.errors) std::cout << " | Errors: " << batch.errors;
        std::cout << " | From: " << paths.size() << " input path(s)\n\nTime Elapsed: "
                  << std::fixed << std::setprecision(1) << elapsed.count() << " second(s)\n\n";
    }
    return batch.errors ? 1 : 0;
}

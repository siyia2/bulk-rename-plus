// SPDX-License-Identifier: GNU General Public License v3.0 or later
#include "headers.h"
#include <cerrno>
#include <fcntl.h>
#include <linux/fs.h>
#include <map>
#include <numeric>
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

struct Move {
    // Every move in a plan belongs to one parent directory. Keeping only the
    // basenames avoids storing two full absolute paths per entry.
    std::string from, to;
    bool directory;
    bool symlink = false;
};

struct DirectoryPlan {
    int skipped_files = 0, skipped_folders = 0;
    int skipped_sequence_folders = 0;
};

std::string_view sequence_base(std::string_view name) {
    const auto end = name.find_first_not_of("0123456789");
    if (end != 0 && end != std::string_view::npos && name[end] == '_')
        return name.substr(end + 1);
    return name;
}

std::string skipped_message(const fs::path& path, bool directory, bool symlink,
                            const char* reason) {
    std::string type;
    if (symlink)
        type = directory ? "\033[95m symlink_folder\033[0m" : " \033[95msymlink_file\033[0m";
    else if (directory)
        type = "\033[94m folder\033[0m";
    else
        type = " file";
    return "\033[0m\033[93mSkipped\033[0m" + type + " " + path.string() +
           " (" + reason + ")";
}

struct Batch {
    const Options& options;
    RenameJournal journal;
    std::vector<fs::path> pending;
    std::vector<fs::path> scan_directories;
    std::unordered_set<fs::path> visited, explicit_entries, discovered_directories;
    std::unordered_set<fs::path> failed_directories;
    std::unordered_map<fs::path, std::vector<Move>> explicit_moves;
    std::atomic<int> files{0}, folders{0}, errors{0};
    int skipped_files = 0, skipped_folders = 0, skipped_sequence_folders = 0;
    int unchanged_input_folders = 0;

    explicit Batch(const Options& opts) : options(opts) {}

    void error(const fs::path& path, const std::string& reason) {
        ++errors;
        // Match the previous CLI's verbosity contract: operation errors are
        // reported only when a verbose mode is active. Argument and setup
        // errors are still printed by the CLI before the batch starts.
        if (options.verbose)
            print_error("\033[1;91mError\033[0m: " + path.string() + " (" + reason + ")");
    }

    void skip(DirectoryPlan& result, const fs::path& path, bool directory,
              const char* reason, bool symlink = false) {
        ++(directory ? result.skipped_folders : result.skipped_files);
        if (directory && options.mode == "sequence" && std::string_view(reason) == "name unchanged")
            ++result.skipped_sequence_folders;
        if (!options.skipped) return;
        if (options.extensions && std::string_view(reason) == "name unchanged") {
            const bool has_extension = !path.extension().empty();
            if (symlink)
                print_verbose_enabled(skipped_message(path, false, true,
                    has_extension ? "name unchanged" : "no name change"));
            print_verbose_enabled(skipped_message(path, false, false,
                has_extension ? "extension unchanged" : "no extension"));
        } else if (directory && symlink && std::string_view(reason) == "excluded") {
            print_verbose_enabled("\033[0m\033[93mSkipped\033[0m processing \033[95msymlink_folder\033[0m " +
                                  path.string() + " (excluded)");
        } else {
            print_verbose_enabled(skipped_message(path, directory, symlink, reason));
        }
    }

    void plan(const fs::path& parent, Move& entry, std::string name,
              DirectoryPlan& result) {
        if (name == entry.from) {
            skip(result, parent / entry.from, entry.directory, "name unchanged", entry.symlink);
            entry.to.clear();
        } else if (name.empty() || name == "." || name == "..") {
            error(parent / entry.from, "invalid resulting name");
            entry.to.clear();
        } else {
            entry.to = std::move(name);
        }
    }

    void order_entries(std::vector<Move>& entries) {
        if (options.mode == "sequence") {
            std::sort(entries.begin(), entries.end(), [](const Move& a, const Move& b) {
                if (a.directory != b.directory) return a.directory < b.directory;
                const auto a_base = sequence_base(a.from);
                const auto b_base = sequence_base(b.from);
                if (a_base != b_base) return a_base < b_base;
                return a.from < b.from;
            });
        }
    }

    struct PlanningJob {
        std::vector<Move>* entries;
        size_t directory, first, last, sequence_first, sequence_count;
        DirectoryPlan result;
    };

    static constexpr size_t planning_grain = 512;

    void plan_range(const fs::path& parent, std::vector<Move>& entries,
                    size_t first, size_t last, size_t sequence_first,
                    size_t sequence_count, DirectoryPlan& result) {
        const size_t width = std::max<size_t>(3, std::to_string(sequence_count).size());
        for (size_t i = first; i < last; ++i) {
            auto& entry = entries[i];
            std::string name;
            if (options.mode == "sequence") {
                auto number = std::to_string(i - sequence_first + 1);
                name = std::string(width - number.size(), '0') + number + "_" +
                       std::string(sequence_base(entry.from));
            } else {
                name = options.extensions ? extension_name(fs::path(entry.from), options.mode)
                    : transform(entry.from, options.mode, entry.directory);
            }
            plan(parent, entry, name, result);
        }
    }

    void enqueue(const fs::path& directory, int depth) {
        if (depth == options.depth) return;
        // Breadth-first discovery gives an aliased directory its shallowest depth.
        if (visited.insert(directory).second) pending.push_back(directory);
    }

    struct ScanResult {
        DirectoryPlan plan;
        std::vector<Move> entries;
    };

    // The first pass records directories only. It preserves breadth-first
    // alias-depth selection without retaining file entries across the tree.
    void discover_children(const fs::path& parent, int depth,
                           std::vector<fs::path>& children) {
        for (const auto& item : fs::directory_iterator(parent)) {
            const auto& path = item.path();
            try {
                auto link_status = item.symlink_status();
                bool link = fs::is_symlink(link_status);
                if (link && !options.symlinks) continue;
                std::error_code status_error;
                auto status = link ? item.status(status_error) : link_status;
                if (link && status_error) status = link_status;
                bool dir = fs::is_directory(status);
                if (dir && depth + 1 != options.depth)
                    children.push_back(link ? fs::canonical(path) : path);
            } catch (const fs::filesystem_error&) {
                // The planning pass reports entry errors once.
            }
        }
    }

    void scan_entries(const fs::path& parent, ScanResult& output) {
        ScanResult result;
        for (const auto& item : fs::directory_iterator(parent)) {
            const auto& path = item.path();
            try {
                auto link_status = item.symlink_status();
                bool link = fs::is_symlink(link_status);
                if (link && !options.symlinks) {
                    std::error_code ec;
                    bool dir = item.is_directory(ec);
                    if (dir) {
                        if (options.folders && !options.extensions)
                            ++result.plan.skipped_folders;
                        if (options.skipped)
                            print_verbose_enabled("\033[0m\033[93mSkipped\033[0m processing "
                                "\033[95msymlink_folder\033[0m " + path.string() + " (excluded)");
                    } else {
                        // The former extension walker reported excluded
                        // symlinks but did not include them in its skip total.
                        if (!options.extensions) ++result.plan.skipped_files;
                        if (options.files && options.skipped)
                            print_verbose_enabled(skipped_message(path, false, true, "excluded"));
                    }
                    continue;
                }
                std::error_code status_error;
                auto status = link ? item.status(status_error) : link_status;
                if (link && status_error) status = link_status;
                bool dir = fs::is_directory(status);
                bool selected = dir ? options.folders && !options.extensions : options.files;
                if (!selected || explicit_entries.count(path)) continue;
                if (!dir && !fs::is_regular_file(status) && !(link && status_error)) {
                    ++result.plan.skipped_files;
                    if (!options.symlinks && options.files && options.skipped)
                        print_verbose_enabled(skipped_message(path, false, true, "excluded"));
                    continue;
                }
                result.entries.push_back({path.filename().string(), {}, dir, link});
            } catch (const fs::filesystem_error& e) {
                error(path, e.what());
            }
        }
        output = std::move(result);
    }

    void discover() {
        for (int depth = 0; !pending.empty(); ++depth) {
            std::vector<fs::path> wave;
            wave.swap(pending);
            scan_directories.insert(scan_directories.end(), wave.begin(), wave.end());
            discovered_directories.insert(wave.begin(), wave.end());
            std::vector<std::vector<fs::path>> children(wave.size());
            std::vector<char> failed(wave.size());
            const int limit = omp_get_max_threads();
            int workers = std::min<size_t>(limit, wave.size());
            #pragma omp parallel for if(workers > 1) num_threads(workers) schedule(dynamic, 1)
            for (size_t i = 0; i < wave.size(); ++i) {
                try {
                    discover_children(wave[i], depth, children[i]);
                } catch (const fs::filesystem_error& e) {
                    error(wave[i], e.what());
                    failed[i] = true;
                }
            }
            for (size_t i = 0; i < wave.size(); ++i) {
                if (failed[i]) failed_directories.insert(wave[i]);
                else for (const auto& child : children[i]) enqueue(child, depth + 1);
            }
        }
    }

    void process_parent_batch(const std::vector<fs::path>& parents) {
        std::vector<ScanResult> results(parents.size());
        const int limit = omp_get_max_threads();
        int workers = std::min<size_t>(limit, parents.size());
        #pragma omp parallel for if(workers > 1) num_threads(workers) schedule(dynamic, 1)
        for (size_t i = 0; i < parents.size(); ++i) {
            if (!discovered_directories.count(parents[i]) || failed_directories.count(parents[i])) continue;
            try {
                scan_entries(parents[i], results[i]);
            } catch (const fs::filesystem_error& e) {
                error(parents[i], e.what());
                results[i] = {};
            }
        }

        std::vector<PlanningJob> jobs;
        size_t total = 0;
        for (size_t i = 0; i < parents.size(); ++i) {
            auto& entries = results[i].entries;
            order_entries(entries);
            total += entries.size();
            if (entries.empty()) continue;
            if (options.mode == "sequence") {
                for (size_t range_first = 0; range_first < entries.size();) {
                    size_t range_last = range_first + 1;
                    while (range_last < entries.size() &&
                           entries[range_last].directory == entries[range_first].directory)
                        ++range_last;
                    for (size_t first = range_first; first < range_last; first += planning_grain)
                        jobs.push_back({&entries, i, first, std::min(first + planning_grain, range_last),
                                        range_first, range_last - range_first, {}});
                    range_first = range_last;
                }
            } else {
                for (size_t first = 0; first < entries.size(); first += planning_grain)
                    jobs.push_back({&entries, i, first,
                                    std::min(first + planning_grain, entries.size()), 0,
                                    entries.size(), {}});
            }
        }
        if (!jobs.empty()) {
            const int planners = std::min<size_t>({size_t(limit), jobs.size(),
                                                   (total + planning_grain - 1) / planning_grain});
            #pragma omp parallel for if(planners > 1) num_threads(planners) schedule(dynamic, 1)
            for (size_t i = 0; i < jobs.size(); ++i) {
                auto& job = jobs[i];
                plan_range(parents[job.directory], *job.entries, job.first, job.last,
                           job.sequence_first, job.sequence_count, job.result);
            }
        }
        for (auto& job : jobs) {
            auto& target = results[job.directory].plan;
            target.skipped_files += job.result.skipped_files;
            target.skipped_folders += job.result.skipped_folders;
            target.skipped_sequence_folders += job.result.skipped_sequence_folders;
        }

        for (size_t i = 0; i < parents.size(); ++i) {
            auto& entries = results[i].entries;
            entries.erase(std::remove_if(entries.begin(), entries.end(),
                [](const Move& move) { return move.to.empty(); }), entries.end());
            auto found = explicit_moves.find(parents[i]);
            if (found != explicit_moves.end()) {
                entries.insert(entries.end(), std::make_move_iterator(found->second.begin()),
                               std::make_move_iterator(found->second.end()));
                explicit_moves.erase(found);
            }
            skipped_files += results[i].plan.skipped_files;
            skipped_folders += results[i].plan.skipped_folders;
            skipped_sequence_folders += results[i].plan.skipped_sequence_folders;
        }

        std::vector<size_t> order(parents.size());
        std::iota(order.begin(), order.end(), 0);
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return results[a].entries.size() > results[b].entries.size();
        });
        const int appliers = std::min<size_t>(limit, parents.size());
        #pragma omp parallel for if(appliers > 1) num_threads(appliers) schedule(dynamic, 1)
        for (size_t i = 0; i < order.size(); ++i) {
            auto index = order[i];
            if (!results[index].entries.empty()) apply(parents[index], results[index].entries);
        }
    }

    void add_root(fs::path path) {
        if (!options.symlinks) {
            fs::path prefix;
            for (const auto& component : path) {
                prefix /= component;
                if (fs::is_symlink(prefix)) {
                    if (options.skipped)
                        print_verbose_enabled("\033[0m\033[93mSkipped\033[0m processing "
                            "\033[95msymlink_folder\033[0m " + prefix.string() + " (excluded)");
                    if (options.folders) ++skipped_folders;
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
        if (options.parents && options.folders && path != path.root_path() &&
            explicit_entries.insert(path).second) {
            auto parent = path.parent_path();
            DirectoryPlan result;
            std::error_code status_error;
            const bool is_symlink = fs::is_symlink(path, status_error);
            Move move{path.filename().string(), {}, true, is_symlink};
            plan(parent, move,
                 transform(path.filename().string(), options.mode, true), result);
            skipped_folders += result.skipped_folders;
            if (!move.to.empty()) {
                auto& moves = explicit_moves[parent];
                moves.push_back(std::move(move));
            }
        } else if (!options.parents && options.folders && options.mode != "sequence") {
            // The older CLI counted a trailing-slash input directory as an
            // unchanged folder, though it never emitted a skip line for it.
            ++unchanged_input_folders;
        }
        enqueue(fs::canonical(path), 0);
    }

    bool execute(const fs::path& parent, const Move& move) {
        const auto from = parent / move.from;
        const auto to = parent / move.to;
        try {
            journal.move(from, to);
        } catch (const std::exception& e) {
            error(from, e.what());
            return false;
        }
        ++(move.directory ? folders : files);
        if (options.verbose && !options.skipped_only) {
            std::string message;
            if (move.directory) {
                if (options.mode == "sequence") {
                    message = "\033[0m\033[92mRenamed\033[0m";
                    message += move.symlink ? "\033[95m symlink_folder\033[0m "
                                            : "\033[94m folder\033[0m ";
                } else {
                    message = "\033[0m\033[92mRenamed ";
                    message += move.symlink ? "\033[95msymlink_folder\033[0m "
                                            : "\033[94mfolder\033[0m ";
                }
            } else {
                message = "\033[0m\033[92mRenamed\033[0m";
                message += move.symlink ? " \033[95msymlink_file\033[0m " : " file ";
            }
            print_verbose_enabled(message + from.string() +
                                  "\e[1;38;5;214m -> \033[0m" + to.string());
        }
        return true;
    }

    // Each parent is planned and applied independently. Only the basenames
    // are stored in the plan; full paths are reconstructed at the syscall.
    void apply(const fs::path& parent, const std::vector<Move>& moves) {
        if (moves.size() == 1) {
            execute(parent, moves.front());
            return;
        }
        const size_t end = moves.size();
        std::vector<size_t> sources(end), targets(end), next(end, end), ready;
        std::iota(sources.begin(), sources.end(), 0);
        std::iota(targets.begin(), targets.end(), 0);
        std::sort(sources.begin(), sources.end(), [&](size_t a, size_t b) {
            return moves[a].from < moves[b].from;
        });
        std::sort(targets.begin(), targets.end(), [&](size_t a, size_t b) {
            return moves[a].to < moves[b].to;
        });
        std::vector<char> invalid(end), blocked(end), handled(end);
        for (size_t first = 0; first < end;) {
            size_t last = first + 1;
            while (last < end && moves[targets[last]].to == moves[targets[first]].to) ++last;
            if (last - first > 1) {
                const auto& target = moves[targets[first]].to;
                for (size_t i = first; i < last; ++i) {
                    const auto index = targets[i];
                    error(parent / moves[index].from,
                          "multiple entries target " + (parent / target).string());
                    invalid[index] = true;
                }
            }
            first = last;
        }
        // Build only unambiguous dependency edges. A move whose target is
        // duplicated cannot vacate its source, so every move depending on that
        // vacancy must remain blocked as well.
        for (size_t i = 0; i < end; ++i) {
            if (invalid[i]) continue;
            const auto& move = moves[i];
            auto occupant = std::lower_bound(sources.begin(), sources.end(), move.to,
                [&](size_t source, const std::string& name) { return moves[source].from < name; });
            if (occupant == sources.end() || moves[*occupant].from != move.to) ready.push_back(i);
            else if (invalid[*occupant]) blocked[i] = true;
            else next[*occupant] = i;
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
                if (!execute(parent, moves[i])) break;
            }
        }
        for (size_t i = 0; i < end; ++i) {
            if (!handled[i] && !invalid[i])
                error(parent / moves[i].from,
                      "destination remains occupied: " + (parent / moves[i].to).string());
        }
    }

    void process_plans() {
        // Keep only directory paths during discovery. Re-scan and process
        // bounded batches from deepest parent path to shallowest, so child
        // directories are completed before their parents are renamed.
        std::map<size_t, std::vector<fs::path>, std::greater<size_t>> levels;
        std::unordered_set<fs::path> scheduled;
        auto schedule = [&](const fs::path& parent) {
            if (scheduled.insert(parent).second)
                levels[std::distance(parent.begin(), parent.end())].push_back(parent);
        };
        for (const auto& parent : scan_directories) schedule(parent);
        for (const auto& [parent, moves] : explicit_moves) {
            (void)moves;
            schedule(parent);
        }

        const size_t batch_size = std::max<size_t>(1, omp_get_max_threads() * 4);
        for (auto& [depth, parents] : levels) {
            (void)depth;
            for (size_t first = 0; first < parents.size(); first += batch_size) {
                const size_t last = std::min(first + batch_size, parents.size());
                std::vector<fs::path> batch(parents.begin() + first, parents.begin() + last);
                process_parent_batch(batch);
            }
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
            // In headless mode, keep journal setup failures silent like other
            // operation errors. Interactive runs show the actionable cause.
            if (!headless)
                print_error("\033[1;91mError\033[0m: " + options.journal.string() +
                            " (" + e.what() + ")");
            return 1;
        }
    }
    batch.process_plans();
    if (options.verbose)
        std::cout << "\n";
    if (!headless || options.verbose) {
        std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
        if (options.extensions) {
            std::cout << "\n\033[1A\033[K\033[1mRenamed: \033[1;92m" << batch.files
                      << " file(s) \033[0;1m | Skipped: \033[1;93m" << batch.skipped_files
                      << " file(s)\033[0;1m | \033[1mFrom: \033[1;95m" << paths.size()
                      << " input path(s) \033[0;1m\n\n\033[0;1mTime Elapsed: "
                      << std::setprecision(1) << std::fixed << elapsed.count()
                      << "\033[1m second(s)\n\n";
        } else {
            std::cout << "\n\033[1A\033[K\033[0;1mRenamed: \033[1;92m" << batch.files
                      << " file(s) \033[0;1m&& \033[1;94m" << batch.folders
                      << " folder(s) \033[1m\033[0;1m| Skipped: \033[1;93m"
                      << batch.skipped_files << " file(s) \033[0;1m&& \033[1;93m"
                      << (options.mode == "sequence" ? batch.skipped_sequence_folders
                                                      : batch.skipped_folders + batch.unchanged_input_folders)
                      << " folder(s) \033[0m\033[0;1m| From: "
                      << "\033[1;95m" << paths.size() << " input path(s)"
                      << "\n\n\033[0;1mTime Elapsed: " << std::setprecision(1)
                      << std::fixed << elapsed.count() << "\033[1m second(s)\n\n";
        }
    }
    return batch.errors ? 1 : 0;
}

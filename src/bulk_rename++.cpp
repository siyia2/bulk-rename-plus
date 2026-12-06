// SPDX-License-Identifier: GNU General Public License v3.0 or later

#include "headers.h"
#include <clocale>
#include "journal.h"


// General purpose stuff

// Terminal blocking/unblocking

// Function to flush input buffer
void flushStdin() {
    tcflush(STDIN_FILENO, TCIFLUSH);
}


// Global print functions

// Mutex to prevent interleaved output from concurrent threads
static std::mutex print_mutex;

// Print an error message to stderr in a thread-safe manner
void print_error(const std::string& error, std::ostream& out) {
    std::lock_guard<std::mutex> lock(print_mutex);
    out << error << std::endl;
}


// Print a message to stdout in a thread-safe manner (used when verbose mode is enabled)
void print_verbose_enabled(const std::string& message, std::ostream& out) {
    std::lock_guard<std::mutex> lock(print_mutex);
    out << message << std::endl;
}


// Print the version number of the program
void printVersionNumber(const std::string& version) {
    std::cout << "\x1B[1mBulk Rename Plus v" << version << "\x1B[0m\n";
}


// Function to clear scrollbuffer
void clearScrollBuffer() {
    std::cout << "\033[3J";  // Clear the scrollback buffer
    std::cout << "\033[2J";  // Clear the screen
    std::cout << "\033[H";   // Move the cursor to the top-left corner
    std::cout << "\033[0m";  // Restore default shell theme
    std::cout.flush();       // Ensure the output is flushed
}


// Function to print help
void print_help() {

std::cout << "\nUsage: bulk_rename++ [OPTIONS] {-c|-cp|-ce} MODE DIR/ [DIR/ ...]\n"
          << "       bulk_rename++ --undo FILE\n"
          << "Renames selected entries under directory path(s), which must end in /. -cp also renames each input directory.\n"
          << "Without -sym, symlinks are skipped; with -sym, symlink entries can be renamed and directory links are traversed.\n"
          << "\n"
          << "Modes such as rsequence transform the current name. Use a journal to restore original names.\n"
          << "Options:\n"
          << "  --journal FILE           Record this batch in a new file outside the rename tree\n"
          << "  --undo FILE              Restore a recorded batch immediately. Supply only the journal.\n"
          << "  -h, --help               Print help\n"
          << "  --version                Print version\n"
          << "  -v, --verbose            Activate verbose mode for renamed (optional)\n"
          << "  -vs                      Activate verbose mode for renamed + skipped (optional)\n"
          << "  -vso                     Activate verbose mode for skipped (optional)\n"
          << "  -ni                      Activate headless mode (optional)\n"
          << "  -fi                      Rename files exclusively (optional)\n"
          << "  -fo                      Rename folders exclusively (optional)\n"
          << "  -sym                     Rename symlink entries and traverse directory links (optional)\n"
          << "  -d N / -dN              Set recursive depth (0 scans no children; 1 includes immediate children)\n"
          << "  -c MODE                  Transform files and folders under each input directory\n"
          << "  -cp MODE                 Same as -c and also transform input directories (unless -fi)\n"
          << "  -ce MODE                 Transform file extensions recursively\n"
          << "\n"
          << "Available Modes:\n"
          << "Regular CASE Modes:\n"
          << "  title      Convert names to titleCase (e.g., test => Test)\n"
          << "  upper      Convert names to upperCase (e.g., Test => TEST)\n"
          << "  lower      Convert names to lowerCase (e.g., Test => test)\n"
          << "  reverse    Reverse current Case in names (e.g., Test => tEST)\n"
          << "Special CASE Modes:\n"
          << "  snake      Convert names to snakeCase (e.g., Te st => Te_st)\n"
          << "  rsnake     Replace underscores with spaces (e.g., Te_st => Te st)\n"
          << "  kebab      Convert names to kebabCase (e.g., Te st => Te-st)\n"
          << "  rkebab     Replace hyphens with spaces (e.g., Te-st => Te st)\n"
          << "  camel      Convert names to camelCase (e.g., Te st => teSt)\n"
          << "  rcamel     Split at uppercase letters and lowercase the words (e.g., TeSt => te st)\n"
          << "  pascal     Convert names to pascalCase (e.g., Te st => TeSt)\n"
          << "  rpascal    Split at uppercase letters and lowercase the words (e.g., TeSt => te st)\n"
          << "  sentence   Convert names to sentenceCase (e.g., Te st => Te St)\n"
          << "Extension CASE Modes:\n"
          << "  bak        Add .bak on file extension names (e.g., Test.txt => Test.txt.bak)\n"
          << "  rbak       Strip the final .bak extension (e.g., Test.txt.bak => Test.txt)\n"
          << "  noext      Remove file extensions (e.g., Test.txt => Test)\n"
	  << "Numerical CASE Modes:\n"
          << "  sequence   With -c, number eligible files and folders separately in each directory\n"
          << "  rsequence  Strip a leading run of digits followed by an underscore (e.g., 001_Test => Test)\n"
	  << "  date       Append current date to names (e.g., Test => Test_20240215)\n"
	  << "  rdate      Strip an underscore and eight trailing digits (e.g., Test_20240215 => Test)\n"
	  << "  rnumeric   Remove numeric characters from names (e.g., 1Te0st2 => Test)\n"
          << "Custom CASE Modes:\n"
          << "  rbra       Remove [ ] { } ( ) from names (e.g., [{Test}] => Test)\n"
          << "  roperand   Remove - + > < = * from names (e.g., =T-e+s<t> => Test)\n"
          << "  rspecial   Remove special characters from names (e.g., @T!es#$%^|&~`';?t => Test)\n"
          << "  swap       Alternate letters starting uppercase (e.g., Test => TeSt)\n"
	  << "  swapr      Alternate letters starting lowercase (e.g., Test => tEsT)\n"
          << "\n"
          << "Undo includes successful moves from a partially failed batch. If a name conflicts,\n"
          << "resolve the conflict and rerun --undo with the same journal.\n\n"
          << "Examples:\n"
          << "  bulk_rename++ -ni --journal ./photos.undo -cp lower ./Photos/\n"
          << "  bulk_rename++ --undo ./photos.undo\n"
          << "  bulk_rename++ -c lower [path1] [path2]...\n"
          << "  bulk_rename++ -d1 -cp upper [path1]\n"
          << "  bulk_rename++ -v -cp upper [path1]\n"
          << "  bulk_rename++ -c upper -v [path1]\n"
          << "  bulk_rename++ -d 2 -c upper -v [path1]\n"
          << "  bulk_rename++ -fi -c lower -vs [path1]\n"
          << "  bulk_rename++ -ce noext -v [path1]\n"
          << "  bulk_rename++ -sym -c lower -vso [path1]\n"
          << "  bulk_rename++ -sym -fi -c title -v [path1]\n"
          << "\x1B[0m\n";
}


// Function to provide examples on user query
std::string example_transform(const std::string& mode, std::string word, bool ce_flag) {
    std::string transformed_word;

    // Decide the initial word based on the ce_flag and modes
    if (ce_flag && !(mode == "rbak")) {
        word = "Test.txt";
    } else if (ce_flag && mode == "rbak") {
        word = "Test.txt.bak";
    } else if (!ce_flag && mode == "title") {
        word = "test.txt";
    } else if (!ce_flag && mode == "rsequence") {
        word = "001_Test";
    } else if (!ce_flag && mode == "rkebab") {
        word = "Te-st";
    } else if (!ce_flag && (mode == "kebab" || mode == "snake")) {
        word = "Te st";
    } else if (!ce_flag && (mode == "pascal" || mode == "camel")) {
        word = "Te st";
    } else if (!ce_flag && mode == "rsnake") {
        word = "Te_st";
    } else if (!ce_flag && (mode == "rcamel" || mode == "rpascal")) {
        word = "TeSt";
    } else if (!ce_flag && mode == "sentence") {
        word = "Te st";
    } else if (!ce_flag && mode == "rdate") {
        word = "Test_20240215";
    } else if (!ce_flag && mode == "rspecial") {
        word = "T'es!@#$%^|&~t;";
    } else if (!ce_flag && mode == "roperand") {
        word = "=T-e+s<t>";
    } else if (!ce_flag && mode == "rnumeric") {
        word = "1Te0st2";
    } else if (!ce_flag && mode == "rbra") {
        word = "[{Test}]";
    } else {
        word = "Test";
    }

    transformed_word = preview_name(word, mode, ce_flag);

    return std::string(mode + "_Case \033[0;1m(e.g., \033[38;5;130m" + word + " => " + transformed_word + "\033[0;1m)\033[0m");
}


// Main function
int main(int argc, char *argv[]) {
    if (!std::setlocale(LC_CTYPE, "C.UTF-8") && !std::setlocale(LC_CTYPE, "C.utf8")) {
        print_error("\033[1;91mError\033[0m: A UTF-8 C locale is required for filename conversions.");
        return 1;
    }
    if (argc > 1 && std::string(argv[1]) == "--undo") {
        if (argc != 3) {
            print_error("\033[1;91mError\033[0m: Usage: bulk_rename++ --undo FILE");
            return 1;
        }
        try {
            RenameJournal journal;
            journal.undo(argv[2]);
            return 0;
        } catch (const std::exception& e) {
            print_error("\033[1;91mError\033[0m: " + std::string(e.what()));
            return 1;
        }
    }
    fs::path journal_path;
    std::vector<std::string> paths;
    std::string case_input;
    bool rename_parents = false;
    bool rename_extensions = false;
    bool verbose_enabled = false;
    int depth = -1;
    bool case_specified = false;
    bool transform_dirs = true;
    bool transform_files = true;
    bool skipped = false;
    bool skipped_only = false;
    bool symlinks = false;
    const std::unordered_set<std::string> valid_flags = {
        "-fi", "-sym", "-fo", "-d", "-v", "--verbose", "-vs", "-vso", "-ni", "-h", "--help", "-c", "-cp", "-ce"
    };

    if (argc == 1) {
        print_help();
        return 0;
    }

    if (argc > 1 && std::string(argv[1]) == "--version") {
        printVersionNumber("2.1.1");
        return 0;
    }

    bool fi_flag = false;
    bool fo_flag = false;
    bool c_flag = false;
    bool cp_flag = false;
    bool ce_flag = false;
    bool ni_flag = false;
    bool v_flag = false;
    bool vs_flag = false;
    bool vso_flag = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg(argv[i]);
        if (arg == "--journal") {
            if (!journal_path.empty() || ++i == argc || !*argv[i]) {
                print_error("\033[1;91mError\033[0m: Supply one new journal filename after --journal.");
                return 1;
            }
            journal_path = argv[i];
            continue;
        }
        if (valid_flags.count(arg) || arg.substr(0, 2) == "-d") {
            if (arg == "-fi") {
                transform_dirs = false;
                fi_flag = true;
            } else if (arg == "-sym") {
                symlinks = true;
            } else if (arg == "-fo") {
                transform_files = false;
                fo_flag = true;
            } else if (arg.substr(0, 2) == "-d") {
                std::string depth_value;
                if (arg.size() > 2) {
                    depth_value = arg.substr(2);
                } else if (i + 1 < argc) {
                    depth_value = argv[i + 1];
                    ++i;
                } else {
                    print_error("\n\033[1;91mError: Depth value if set must be a non-negative integer.\033[0m\n\n");
                    return 1;
                }

                if (depth_value.empty() || !std::all_of(depth_value.begin(), depth_value.end(), [](unsigned char c) { return std::isdigit(c); })) {
                    print_error("\n\033[1;91mError: Depth value if set must be a non-negative integer.\033[0m\n");
                    return 1;
                }

                auto parsed = std::from_chars(depth_value.data(), depth_value.data() + depth_value.size(), depth);
                if (parsed.ec != std::errc{}) {
                    print_error("\n\033[1;91mError: Depth exceeds the supported integer range.\033[0m\n");
                    return 1;
                }
            } else if (arg == "-v" || arg == "--verbose") {
                v_flag = true;
                verbose_enabled = true;
            } else if (arg == "-vs") {
                vs_flag = true;
                verbose_enabled = true;
                skipped = true;
            } else if (arg == "-vso") {
                vso_flag = true;
                verbose_enabled = true;
                skipped = true;
                skipped_only = true;
            } else if (arg == "-ni") {
                ni_flag = true;
            } else if (arg == "-h" || arg == "--help") {
                clearScrollBuffer();
                print_help();
                return 0;
            } else if (arg == "-c") {
                if (c_flag || cp_flag || ce_flag) {
                    print_error("\n\033[1;91mError: Cannot mix -c, -cp, and -ce options.\033[0m\n");
                    return 1;
                }
                c_flag = true;
                if (i + 1 < argc) {
                    case_input = argv[++i];
                    case_specified = true;
                } else {
                    print_error("\n\033[1;91mError: Missing argument for option " + arg + "\033[0m\n");
                    return 1;
                }
            } else if (arg == "-cp") {
                if (c_flag || cp_flag || ce_flag) {
                    print_error("\n\033[1;91mError: Cannot mix -c, -cp, and -ce options.\033[0m\n");
                    return 1;
                }
                cp_flag = true;
                rename_parents = true;
                if (i + 1 < argc) {
                    case_input = argv[++i];
                    case_specified = true;
                } else {
                    print_error("\n\033[1;91mError: Missing argument for option " + arg + "\033[0m\n");
                    return 1;
                }
            } else if (arg == "-ce") {
                if (c_flag || cp_flag || ce_flag) {
                    print_error("\n\033[1;91mError: Cannot mix -c, -cp, and -ce options.\033[0m\n");
                    return 1;
                }
                if (fi_flag || fo_flag) {
                    print_error("\n\033[1;91mError: Cannot mix -fi or -fo with -ce option.\033[0m\n");
                    return 1;
                }
                ce_flag = true;
                rename_extensions = true;
                if (i + 1 < argc) {
                    case_input = argv[++i];
                    case_specified = true;
                } else {
                    print_error("\n\033[1;91mError: Missing argument for option " + arg + "\033[0m\n");
                    return 1;
                }
            }
        } else {
            if (std::find(paths.begin(), paths.end(), arg) != paths.end()) {
                print_error("\n\033[1;91mError: Duplicate path detected - " + arg + "\033[0m\n");
                return 1;
            }
            paths.emplace_back(arg);
        }
    }

    std::string word;
    std::string result = example_transform(case_input, word, ce_flag);

    if (paths.empty() || (ce_flag && (fi_flag || fo_flag))) {
        print_error("\033[1;91mError\033[0m: Supply directory paths and use -fi/-fo only with -c or -cp.");
        return 1;
    }

    if (fi_flag && fo_flag) {
        print_error("\n\033[1;91mError: Cannot mix -fi and -fo options.\033[0m\n");
        return 1;
    }

    if ((v_flag && (vs_flag || vso_flag)) || (vs_flag && (v_flag || vso_flag)) || (vso_flag && (v_flag || vs_flag))) {
        print_error("\n\033[1;91mError: Cannot mix -v, -vs, and -vso options.\033[0m\n");
        return 1;
    }

    if (!case_specified) {
        print_error("\n\033[1;91mError: Case conversion mode not specified (-c, -cp, or -ce option is required)\033[0m\n");
        return 1;
    }
    std::vector<std::string> valid_modes;
    if (ce_flag) {
        valid_modes = {"lower", "upper", "reverse", "title", "swap", "swapr", "rbak", "bak", "noext"};
    } else {
        // valid for both -c and -cp
        valid_modes = {"lower", "upper", "reverse", "title", "date", "swap", "swapr", "rdate",
                       "pascal", "rpascal", "camel", "sentence", "rcamel", "kebab", "rkebab",
                       "rsnake", "snake", "rnumeric", "rspecial", "rbra", "roperand",
                       "sequence", "rsequence"};
    }

    if (std::find(valid_modes.begin(), valid_modes.end(), case_input) == valid_modes.end()) {
        print_error("\n\033[1;91mError: Unspecified or invalid case mode - " + case_input + ". Run 'bulk_rename++ --help'.\033[0m\n");
        return 1;
    }

    if (cp_flag && case_input == "sequence") {
        print_error("\n\033[1;91mError: sequence mode is only available with -c option.\033[0m\n");
        return 1;
    }

    for (const auto& path : paths) {
        std::error_code ec;
        if (!fs::is_directory(path, ec)) {
            print_error("\n\033[1;91mError: Path does not exist or not a directory - " + path + "\033[0m\n");
            return 1;
        }
    }

    for (const std::string& path : paths) {
        if (path.back() != '/') {
            print_error("\n\033[1;91mError: Path(s) must end with '/' - \033[0;1me.g. \033[1;91m" + path + " \033[0;1m-> \033[1;94m" + path + "/\033[0m\n\033[0m\n");
            return 1;
        }
    }

    if (!ni_flag || verbose_enabled) {
        clearScrollBuffer();
    }

    std::string confirmation;
    if (rename_parents && !ni_flag) {
        std::cout << "\033[0;1mThe following path(s) and their \033[4mlowest Parent\033[0;1m dir(s), will be recursively renamed to \033[0m\e[1;38;5;214m"
                  << result;
        if (depth != -1) {
            std::cout << "\033[0;1m (up to depth " << depth << ")";
        }
        if (!transform_dirs) {
            std::cout << "\033[0;1m (excluding directories)";
        }
        if (!transform_files) {
            std::cout << "\033[0;1m (excluding files)";
        }
        std::cout << ":\033[1m\n";
        for (const auto& path : paths) {
            std::cout << "\n" << "\033[1;94m" << path << "\033[0m";
        }
    } else if (rename_extensions && !ni_flag) {
        std::cout << "\033[0;1mThe file \033[4mextensions\033[0;1m under the following path(s) \033[1mwill be recursively renamed to \033[0m\e[1;38;5;214m"
                  << result;
        if (depth != -1) {
            std::cout << "\033[0;1m (up to depth " << depth << ")";
        }
        std::cout << ":\033[1m\n";
        for (const auto& path : paths) {
            std::cout << "\n" << "\033[1;94m" << path << "\033[0m";
        }
    } else if (!ni_flag) {
        std::cout << "\033[0;1mThe following path(s) will be recursively renamed to \033[0m\e[1;38;5;214m"
                  << result;
        if (depth != -1) {
            std::cout << "\033[0;1m (up to depth " << depth << ")";
        }
        if (!transform_dirs && rename_parents) {
            std::cout << "\033[0;1m (excluding both files and directories)";
        } else if (!transform_dirs) {
            std::cout << "\033[0;1m (excluding directories)";
        } else if (!transform_files) {
            std::cout << "\033[0;1m (excluding files)";
        }
        std::cout << ":\033[1m\n";
        for (const auto& path : paths) {
            std::cout << "\n" << "\033[1;94m" << path << "\033[0m";
        }
    }

    if (!ni_flag) {
        std::cout << "\n\n\033[1mDo you want to proceed? (y/n): \033[0m";
        std::getline(std::cin, confirmation);
    }

    if (!ni_flag) {
        if (confirmation != "y") {
            clearScrollBuffer();
            return 0;
        } else {
            std::cout << "\033[1A\033[K";
        }
    }

    // Keep the caller's terminal attributes intact throughout the batch.

    const Options options{case_input, rename_parents, rename_extensions, transform_files,
                          transform_dirs, symlinks, verbose_enabled, skipped, skipped_only, depth, journal_path};
    const int status = run_rename(paths, options, ni_flag);

    if (!ni_flag) {
        flushStdin();
        if (status != 0) std::cout << '\n';
        std::cout << "\033[1mPress enter to exit...\033[0m";
        std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
        clearScrollBuffer();
    }

    return status;
}

// SPDX-License-Identifier: GNU General Public License v3.0 or later

#include "headers.h"

#include <climits>
#include <cwchar>
#include <cwctype>
#include <string_view>

namespace {
enum class LetterMode { lower, upper, reverse, title, sentence, camel, pascal, rcamel, rpascal, swap, swapr, rspecial };

// Copy invalid filesystem bytes literally. Each valid code point is converted
// independently using the UTF-8 locale initialized before starting any workers.
std::string letters(std::string_view input, LetterMode mode) {
    std::string output;
    output.reserve(input.size());
    bool first = true;
    bool capitalize = mode == LetterMode::pascal || mode == LetterMode::sentence;
    const bool joined = mode == LetterMode::camel || mode == LetterMode::pascal;
    const bool split = mode == LetterMode::rcamel || mode == LetterMode::rpascal;
    std::mbstate_t state{};
    while (!input.empty()) {
        wchar_t c = static_cast<unsigned char>(input.front());
        size_t length = 1;
        if (c >= 128) {
            length = std::mbrtowc(&c, input.data(), input.size(), &state);
            // Some C libraries accept historical 5/6-byte sequences.
            // A Unicode scalar value always fits in four UTF-8 bytes.
            if (length > 4 || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) {
                output += input.front();
                input.remove_prefix(1);
                state = {};
                continue;
            }
        }
        auto original = input.substr(0, length);
        input.remove_prefix(length);
        wchar_t mapped = c;
        if (mode == LetterMode::rspecial) {
            if (!std::iswalnum(c) && std::wstring_view(L"._-()[]{}+*<> ").find(c) == std::wstring_view::npos
                && !(c >= 128 && !std::iswcntrl(c) && wcwidth(c) == 0)) continue;
        } else if (mode == LetterMode::lower) mapped = std::towlower(c);
        else if (mode == LetterMode::upper) mapped = std::towupper(c);
        else if (mode == LetterMode::reverse) {
            auto toggle = [](wint_t value) {
                return std::iswlower(value) ? std::towupper(value) : std::towlower(value);
            };
            auto candidate = toggle(c);
            if (toggle(candidate) == static_cast<wint_t>(c)) mapped = candidate;
        }
        else if (split) {
            if (!first && std::iswupper(c)) output += ' ';
            mapped = std::towlower(c);
            first = false;
        } else if (joined || mode == LetterMode::title || mode == LetterMode::sentence) {
            if (std::iswalpha(c)) {
                bool upper = mode == LetterMode::title ? first : capitalize && !(mode == LetterMode::camel && first);
                mapped = upper ? std::towupper(c) : std::towlower(c);
                first = capitalize = false;
            } else if (joined) {
                capitalize = !std::iswalnum(c);
                if (c == L' ') continue;
            } else if (mode == LetterMode::sentence && (std::iswspace(c) || c == L'.')) capitalize = true;
        } else if (mode == LetterMode::swap || mode == LetterMode::swapr) {
            if (std::iswalpha(c)) {
                bool even_position = first || capitalize;
                capitalize = !even_position;
                bool upper = mode == LetterMode::swap ? even_position : !even_position;
                mapped = upper ? std::towupper(c) : std::towlower(c);
                first = false;
            }
        }
        if (mapped == c) output.append(original);
        else if (mapped < 128) output += static_cast<char>(mapped);
        else {
            char bytes[MB_LEN_MAX];
            std::mbstate_t encoder{};
            size_t n = std::wcrtomb(bytes, mapped, &encoder);
            if (n == size_t(-1)) output.append(original);
            else output.append(bytes, n);
        }
    }
    return output;
}
}

std::string transform_letters(const std::string& name, const std::string& mode, bool directory) {
    static const std::unordered_map<std::string, LetterMode> modes{
        {"lower", LetterMode::lower},
        {"upper", LetterMode::upper},
        {"reverse", LetterMode::reverse},
        {"title", LetterMode::title},
        {"sentence", LetterMode::sentence},
        {"camel", LetterMode::camel},
        {"pascal", LetterMode::pascal},
        {"rcamel", LetterMode::rcamel},
        {"rpascal", LetterMode::rpascal},
        {"swap", LetterMode::swap},
        {"swapr", LetterMode::swapr},
        {"rspecial", LetterMode::rspecial},
    };
    auto found = modes.find(mode);
    if (found == modes.end()) return name;
    if (!directory && (mode == "camel" || mode == "pascal" || mode == "rcamel" || mode == "rpascal")) {
        fs::path path(name);
        return letters(path.stem().native(), found->second) + path.extension().native();
    }
    return letters(name, found->second);
}

// Function to remove date suffix from folder name.
// Accepts a bare folder name (not a full path).
std::string get_renamed_folder_name_without_date(const std::string& folder_name) {
    // Check if the folder name ends with the date suffix format "_YYYYMMDD"
    if (folder_name.size() < 9 || folder_name.substr(folder_name.size() - 9, 1) != "_")
        return folder_name; // No date suffix found, return original name

    bool is_date_suffix = true;
    for (size_t i = folder_name.size() - 8; i < folder_name.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(folder_name[i]))) {
            is_date_suffix = false;
            break;
        }
    }

    if (!is_date_suffix)
        return folder_name; // Not a valid date suffix, return original name

    // Remove the date suffix from the folder name
    return folder_name.substr(0, folder_name.size() - 9);
}

// Function to append date suffix to folder name.
// Accepts a bare folder name (not a full path).
std::string append_date_suffix_to_folder_name(const std::string& folder_name) {
    // If the folder name is empty, return an empty string
    if (folder_name.empty())
        return "";

    // Check if the folder name already ends with a date suffix (_YYYYMMDD)
    if (folder_name.size() >= 9 && folder_name.substr(folder_name.size() - 9, 1) == "_" &&
        folder_name.substr(folder_name.size() - 8, 8).find_first_not_of("0123456789") == std::string::npos)
        return folder_name; // Already has a date suffix; do not rename

    // Get the current date in YYYYMMDD format
    auto now = std::chrono::system_clock::now();
    auto now_time_t = std::chrono::system_clock::to_time_t(now);
    std::tm local_tm{};
    localtime_r(&now_time_t, &local_tm);
    std::ostringstream oss;
    oss << std::put_time(&local_tm, "%Y%m%d");
    std::string date_suffix = "_" + oss.str();

    return folder_name + date_suffix;
}


// For Files

std::string remove_numbered_prefix(const std::string& name) {
    auto end = name.find_first_not_of("0123456789");
    if (end != 0 && end != std::string::npos && name[end] == '_')
        return name.substr(end + 1);
    return name;
}

// Use the last filesystem extension so a leading dot stays part of the stem.
std::string append_date_seq(const std::string& name) {
    if (get_renamed_folder_name_without_date(name) != name) return name;
    fs::path path(name);
    return append_date_suffix_to_folder_name(path.stem().string()) + path.extension().string();
}

std::string remove_date_seq(const std::string& name) {
    fs::path path(name);
    // Also recognize the suffix on the complete name, accepted by older releases.
    auto without_suffix = get_renamed_folder_name_without_date(name);
    if (without_suffix != name) return without_suffix;
    return get_renamed_folder_name_without_date(path.stem().string()) + path.extension().string();
}

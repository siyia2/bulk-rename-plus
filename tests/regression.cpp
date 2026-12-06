// SPDX-License-Identifier: GPL-3.0-or-later
#include "test_support.hpp"
#include <algorithm>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <poll.h>
#include <termios.h>

using namespace test;
using std::string;
using std::to_string;

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error( \
    string(__FILE__) + ":" + to_string(__LINE__) + ": " #expr); } while (false)

struct Fixture {
    TempDir temp;
    fs::path root = temp.path / "Parent";
    fs::path binary;
    explicit Fixture(const fs::path& executable) : binary(executable) { fs::create_directory(root); }

    string invoke(Args options, int expected = 0, std::vector<fs::path> roots = {}) const {
        Args args{binary.string(), "-ni"};
        args.insert(args.end(), options.begin(), options.end());
        if (roots.empty()) roots.push_back(root);
        for (const auto& p : roots) args.push_back(p.string() + "/");
        auto log = temp.path / "cli.log";
        run(args, expected, log);
        return read(log);
    }
};

std::set<string> names(const fs::path& dir) {
    std::set<string> result;
    for (const auto& e : fs::directory_iterator(dir)) result.insert(e.path().filename().string());
    return result;
}

ino_t inode(const fs::path& path) {
    struct stat s{};
    if (stat(path.c_str(), &s) < 0) system_failure("stat");
    return s.st_ino;
}

ino_t entry_inode(const fs::path& path) {
    struct stat s{};
    if (lstat(path.c_str(), &s) < 0) system_failure("lstat");
    return s.st_ino;
}

string padded(int n) {
    std::ostringstream s;
    s << std::setfill('0') << std::setw(4) << n;
    return s.str();
}

void sequence_roundtrip(Fixture& f) {
    std::set<string> original{"Z", "a"};
    for (int i = 999; i >= 0; --i) {
        auto name = "x" + padded(i);
        write(f.root / name, name);
        original.insert(name);
    }
    for (auto name : {"Z", "a"}) write(f.root / name, name);
    fs::create_directory(f.root / "Sub");
    f.invoke({"-c", "sequence"});
    CHECK(fs::is_directory(f.root / "001_Sub"));
    int position = 0;
    for (const auto& name : original)
        CHECK(read(f.root / (padded(++position) + "_" + name)) == name);
    CHECK(strip_ansi(f.invoke({"-v", "-c", "sequence"})).find("Renamed: 0 file(s)") != string::npos);
    f.invoke({"-c", "rsequence"});
    original.insert("Sub");
    CHECK(names(f.root) == original);
}

void sequence_ties(Fixture& f) {
    for (auto n : {"002_x", "x"}) write(f.root / n, n);
    f.invoke({"-c", "sequence"});
    CHECK(read(f.root / "001_x") == "002_x");
    CHECK(read(f.root / "002_x") == "x");
}

void headless_verbose_sequence(Fixture& f) {
    for (auto n : {"001_TeSt", "002_TeSt_1", "003_TeSt_2", "004_TeSt_3"})
        fs::create_directory(f.root / n);
    for (auto n : {"002_output.gif", "001_my_recording.cast"})
        write(f.root / "004_TeSt_3" / n);
    for (auto n : {"007_test.TXT", "003_bio.pdf", "006_lyk.pdf", "002_PKGBUILD_s",
                   "005_cv.pdf", "001_PKGBUILD", "008_ΠΥΡΓΙΩΤΟΥ ΕΥΑΓΓΕΛΙΑ 4.pdf", "004_cv.html"})
        write(f.root / n);

    const auto output = strip_ansi(f.invoke({"-vs", "-c", "sequence"}));
    CHECK(output.find("Skipped folder " + (f.root / "001_TeSt").string() +
                      " (name unchanged)") != string::npos);
    CHECK(output.find("Skipped file " + (f.root / "004_TeSt_3/001_my_recording.cast").string() +
                      " (name unchanged)") != string::npos);
    CHECK(output.find("Renamed: 0 file(s) && 0 folder(s) | Skipped: 10 file(s) && 4 folder(s)")
          != string::npos);
}

void collisions(Fixture& f) {
    for (auto n : {"FILE", "File", "a", "A", "Free"}) write(f.root / n, n);
    f.invoke({"-c", "lower"}, 1);
    for (auto n : {"FILE", "File", "a", "A"}) CHECK(read(f.root / n) == n);
    CHECK(!fs::exists(f.root / "file"));
    CHECK(read(f.root / "free") == "Free");
}

void dangling_destination(Fixture& f) {
    fs::create_symlink("absent", f.root / "foo");
    write(f.root / "FOO", "data");
    f.invoke({"-c", "lower"}, 1);
    CHECK(fs::read_symlink(f.root / "foo") == "absent");
    CHECK(read(f.root / "FOO") == "data");
}

void overlapping_roots(Fixture& f) {
    fs::create_directory(f.root / "Child");
    write(f.root / "Child/File.TXT");
    f.invoke({"-d1", "-fo", "-c", "upper"});
    auto sub = f.root / "CHILD";
    CHECK(fs::exists(sub / "File.TXT"));
    f.invoke({"-fi", "-c", "reverse"}, 0, {f.root, sub});
    CHECK(fs::exists(sub / "fILE.txt"));
    f.invoke({"-d0", "-cp", "upper"});
    CHECK(fs::exists(f.temp.path / "PARENT/CHILD/fILE.txt"));
}

void link_cycle(Fixture& f) {
    auto sub = f.root / "sub";
    fs::create_directory(sub);
    write(sub / "Mix");
    fs::create_directory_symlink(f.root, sub / "back");
    fs::create_directory_symlink(sub, f.root / "alias");
    f.invoke({"-fi", "-sym", "-c", "reverse"});
    CHECK(fs::exists(sub / "mIX"));
    f.invoke({"-fi", "-c", "reverse"}, 0, {f.root / "alias"});
    CHECK(fs::exists(sub / "mIX"));
}

void extension_depth(Fixture& f) {
    write(f.root / "A.TXT");
    fs::create_directory(f.root / "sub");
    write(f.root / "sub/B.TXT");
    f.invoke({"-d1", "-ce", "lower"});
    CHECK(fs::exists(f.root / "sub/B.TXT"));
    CHECK(fs::exists(f.root / "A.txt"));
    write(f.root / "A", "keep");
    f.invoke({"-ce", "noext"}, 1);
    CHECK(read(f.root / "A") == "keep");
}

void date_roundtrip(Fixture& f) {
    const std::set<string> original{".hidden", "a", "name.tar.gz", "name.x_y"};
    for (const auto& n : original) write(f.root / n);
    f.invoke({"-c", "date"});
    auto once = names(f.root);
    for (const auto& n : original) CHECK(!once.count(n));
    f.invoke({"-c", "date"});
    CHECK(names(f.root) == once);
    f.invoke({"-c", "rdate"});
    CHECK(names(f.root) == original);
}

void occupied_cycle(Fixture& f) {
    for (auto n : {"Aa", "aA"}) write(f.root / n, n);
    f.invoke({"-c", "reverse"}, 1);
    for (auto n : {"Aa", "aA"}) CHECK(read(f.root / n) == n);
}

void invalid_cli(Fixture& f) {
    f.invoke({"-ce", "lower", "-fi"}, 1);
    f.invoke({"-ce", "snake"}, 1);
    f.invoke({"-cp", "sequence"}, 1);
    f.invoke({"-c", "lower", "-cp", "upper"}, 1);
    f.invoke({"-fi", "-fo", "-c", "lower"}, 1);
    f.invoke({"-v", "-vs", "-c", "lower"}, 1);
    f.invoke({"-vs", "-vso", "-c", "lower"}, 1);
    f.invoke({"-d"}, 1);
    f.invoke({"-d999999999999", "-c", "upper"}, 1);
    write(f.root / "123");
    f.invoke({"-c", "rnumeric"}, 1);
    CHECK(fs::exists(f.root / "123"));
}

void depth_matrix(Fixture& f) {
    for (string flag : {"-c", "-cp", "-ce"}) {
        for (string scope : {"all", "-fi", "-fo"}) {
            if (flag == "-ce" && scope != "all") continue;
            for (int depth : {0, 1, 2, 3, -1}) {
                auto dir = f.root / (flag + scope + to_string(depth));
                auto root = dir / "Input";
                auto actual = root;
                auto expected = flag == "-cp" && scope != "-fi" ? dir / "INPUT" : root;
                std::map<fs::path, string> expected_files, found;
                for (int level = 1; level <= 4; ++level) {
                    fs::create_directories(actual);
                    string n = to_string(level);
                    string file = "mix" + n + ".txt";
                    string payload = "bytes at depth " + n;
                    write(actual / file, payload);
                    bool included = depth < 0 || level <= depth;
                    if (included && scope != "-fo")
                        file = (flag == "-ce" ? "mix" : "MIX") + n + ".TXT";
                    expected_files[expected / file] = payload;
                    actual /= "Child";
                    expected /= included && flag != "-ce" && scope != "-fi" ? "CHILD" : "Child";
                }
                Args options{flag, "upper"};
                if (depth >= 0) options.push_back("-d" + to_string(depth));
                if (scope != "all") options.push_back(scope);
                f.invoke(options, 0, {root});
                for (const auto& e : fs::recursive_directory_iterator(dir))
                    if (e.is_regular_file()) found[e.path()] = read(e.path());
                if (found != expected_files) throw std::runtime_error("tree mismatch: " + dir.string());
            }
        }
    }
}

void extension_modes(Fixture& f) {
    struct Case { const char *mode, *from, *to; };
    const Case cases[] = {
        {"lower","MiX.tar.TxT","MiX.tar.txt"}, {"upper","MiX.tar.TxT","MiX.tar.TXT"},
        {"reverse","MiX.tar.TxT","MiX.tar.tXt"}, {"title","MiX.tar.tXT","MiX.tar.Txt"},
        {"swap","MiX.tar.TXT","MiX.tar.TxT"}, {"swapr","MiX.tar.txt","MiX.tar.tXt"},
        {"bak",".config",".config.bak"}, {"rbak",".config.bak",".config"},
        {"noext","MiX.tar.gz","MiX.tar"}
    };
    string payload;
    for (int i = 0; i < 256; ++i) payload.push_back(static_cast<char>(i));
    for (const auto& c : cases) {
        write(f.root / c.from, payload);
        auto before = inode(f.root / c.from);
        f.invoke({"-ce", c.mode});
        CHECK(inode(f.root / c.to) == before);
        CHECK(read(f.root / c.to) == payload);
        fs::remove(f.root / c.to);
    }
}

void symlink_scope(Fixture& f) {
    auto outside = f.temp.path / "External";
    auto nested = outside / "Child";
    fs::create_directories(nested);
    for (const auto& dir : {outside, nested}) write(dir / "MiX.TxT", "original");
    fs::create_directory_symlink(outside, f.root / "DirAlias");
    fs::path relative = "../External/MiX.TxT";
    fs::create_symlink(relative, f.root / "FileAlias.TxT");
    f.invoke({"-ce", "lower"});
    CHECK(fs::exists(outside / "MiX.TxT"));
    CHECK(fs::is_symlink(f.root / "FileAlias.TxT"));
    f.invoke({"-sym", "-d1", "-ce", "lower"});
    auto link = f.root / "FileAlias.txt";
    CHECK(fs::read_symlink(link) == relative);
    CHECK(read(link) == "original");
    f.invoke({"-sym", "-d2", "-ce", "lower"});
    CHECK(fs::is_symlink(link) && !fs::exists(link));
    CHECK(fs::read_symlink(link) == relative);
    CHECK(read(outside / "MiX.txt") == "original");
    CHECK(fs::exists(nested / "MiX.TxT"));
    f.invoke({"-d1", "-sym", "-fo", "-c", "upper"});
    CHECK(fs::read_symlink(f.root / "DIRALIAS") == outside);
    CHECK(fs::is_directory(nested));
}

void dangling_symlink_rename(Fixture& f) {
    fs::create_symlink("missing-target", f.root / "Dangling.Link");
    fs::create_symlink("Loop", f.root / "Loop");
    auto dangling_inode = entry_inode(f.root / "Dangling.Link");
    auto loop_inode = entry_inode(f.root / "Loop");
    f.invoke({"-sym", "-c", "lower"});
    CHECK(fs::is_symlink(f.root / "dangling.link"));
    CHECK(fs::read_symlink(f.root / "dangling.link") == "missing-target");
    CHECK(entry_inode(f.root / "dangling.link") == dangling_inode);
    CHECK(fs::is_symlink(f.root / "loop"));
    CHECK(fs::read_symlink(f.root / "loop") == "Loop");
    CHECK(entry_inode(f.root / "loop") == loop_inode);
}

void shortest_depth(Fixture& f) {
    auto shared = f.temp.path / "Shared";
    fs::create_directories(shared / "leaf");
    write(shared / "leaf/Mix", "leaf data");
    fs::create_directory_symlink(f.root, shared / "loop");
    for (int i = 0; i < 12; ++i) {
        auto sub = f.root / to_string(i) / "sub";
        fs::create_directories(sub);
        fs::create_directory_symlink(shared, sub / "far");
    }
    fs::create_directory_symlink(shared, f.root / "short");
    f.invoke({"-d3", "-fi", "-sym", "-c", "reverse"});
    CHECK(read(shared / "leaf/mIX") == "leaf data");
    CHECK(fs::read_symlink(shared / "loop") == f.root);
}

void special_entries(Fixture& f) {
    CHECK(mkfifo((f.root / "Pipe").c_str(), 0600) == 0);
    fs::create_symlink("Loop", f.root / "Loop");
    fs::create_symlink("Missing", f.root / "Dangling");
    write(f.root / "First", "one inode");
    fs::create_hard_link(f.root / "First", f.root / "Second");
    auto before = inode(f.root / "First");
    f.invoke({"-c", "lower"});
    CHECK(fs::is_fifo(f.root / "Pipe"));
    CHECK(fs::read_symlink(f.root / "Loop") == "Loop");
    CHECK(fs::read_symlink(f.root / "Dangling") == "Missing");
    for (auto n : {"first", "second"}) {
        CHECK(inode(f.root / n) == before);
        CHECK(read(f.root / n) == "one inode");
    }
}

void wide_mixed_outcomes(Fixture& f) {
    for (int i = 0; i < 24; ++i) {
        auto dir = f.root / ("Branch" + to_string(i));
        fs::create_directory(dir);
        for (int j = 0; j < 32; ++j)
            write(dir / ("File" + to_string(j) + ".TXT"), to_string(i) + "-" + to_string(j));
        write(dir / "File0.txt", "existing");
    }
    auto output = f.invoke({"-vs", "-ce", "lower"}, 1);
    auto summary = strip_ansi(output);
    CHECK(summary.find("Renamed: 744 file(s)") != string::npos);
    CHECK(summary.find("Skipped: 24 file(s)") != string::npos);
    CHECK(summary.find("From: 1 input path(s)") != string::npos);
    for (int i = 0; i < 24; ++i) {
        auto dir = f.root / ("Branch" + to_string(i));
        CHECK(read(dir / "File0.txt") == "existing");
        for (int j = 0; j < 32; ++j) {
            auto path = dir / ("File" + to_string(j) + (j == 0 ? ".TXT" : ".txt"));
            CHECK(read(path) == to_string(i) + "-" + to_string(j));
        }
    }
}

void directory_collisions(Fixture& f) {
    std::map<string, ino_t> before, after;
    for (auto n : {"First", "first", "Second", "second"}) {
        fs::create_directory(f.root / n);
        before[n] = inode(f.root / n);
    }
    write(f.root / "First/a", "a");
    write(f.root / "first/b", "b");
    f.invoke({"-fo", "-c", "lower"}, 1);
    for (const auto& e : fs::directory_iterator(f.root)) after[e.path().filename()] = inode(e.path());
    CHECK(after == before);
    CHECK(read(f.root / "First/a") == "a");
    CHECK(read(f.root / "first/b") == "b");
}

void explicit_root_collisions(Fixture& f) {
    for (auto n : {"File", "FILE", "Else"}) {
        fs::create_directory(f.root / n);
        write(f.root / n / "Child", n);
    }
    f.invoke({"-cp", "lower"}, 1, {f.root / "File", f.root / "FILE", f.root / "Else", f.root});
    auto parent = f.temp.path / "parent";
    CHECK(read(parent / "File/child") == "File");
    CHECK(read(parent / "FILE/child") == "FILE");
    CHECK(read(parent / "else/child") == "Else");
    CHECK(!fs::exists(parent / "file"));
}

void spelled_symlink_roots(Fixture& f) {
    auto target = f.temp.path / "External";
    auto alias = f.root / "Alias";
    fs::create_directories(target / "Sub");
    fs::create_directory_symlink(target, alias);
    write(target / "MiX", "outer");
    write(target / "Sub/FiLe", "inner");
    for (auto path : {alias, alias / ".", alias / "./.", alias / "Sub", alias / "Sub/.."}) {
        f.invoke({"-cp", "lower"}, 0, {path});
        CHECK(read(target / "MiX") == "outer");
        CHECK(read(target / "Sub/FiLe") == "inner");
        CHECK(fs::is_symlink(alias));
    }
    f.invoke({"-sym", "-cp", "lower"}, 0, {alias / "."});
    CHECK(fs::read_symlink(f.root / "alias") == target);
    CHECK(read(target / "sub/file") == "inner");
}

void unicode_and_camel(Fixture& f) {
    struct Case { string mode, before, after; };
    const string invalid(1, char(0xff));
    for (const Case& c : std::vector<Case>{
        {"rspecial","Αθήνα!.txt","Αθήνα.txt"}, {"rspecial","a\u0301?.txt","a\u0301.txt"},
        {"upper","δοκιμή.txt","ΔΟΚΙΜΉ.TXT"}, {"lower","ΑΘΉΝΑ.TXT","αθήνα.txt"},
        {"reverse","Test","tEST"}, {"reverse","αΒ.txt","Αβ.TXT"},
        {"title","δοΚΙΜΉ","Δοκιμή"}, {"sentence","έΝΑ δύο","Ένα Δύο"},
        {"camel",".My Config",".myConfig"}, {"pascal",".my config",".MyConfig"},
        {"rcamel","myFile.TXT","my file.TXT"}, {"rpascal","MyFile.TXT","my file.TXT"},
        {"camel","Ένα Δύο.TxT","έναΔύο.TxT"}, {"rcamel","έναΔύο.TxT","ένα δύο.TxT"},
        {"rspecial",string("\xf8\x88\x80\x80\x80!"),string("\xf8\x88\x80\x80\x80")},
        {"upper","a"+invalid+"β","A"+invalid+"Β"}, {"rspecial",invalid+"?α",invalid+"α"}
    }) {
        write(f.root / c.before, "payload");
        auto before = inode(f.root / c.before);
        f.invoke({"-c", c.mode});
        CHECK(inode(f.root / c.after) == before);
        CHECK(read(f.root / c.after) == "payload");
        fs::remove(f.root / c.after);
    }
}

void uneven_sequence(Fixture& f) {
    for (int n : {2100, 77, 12, 4}) {
        auto dir = f.root / to_string(n);
        fs::create_directory(dir);
        for (int i = n; i > 0; --i) write(dir / ("x" + padded(i)), to_string(i));
    }
    f.invoke({"-fi", "-c", "sequence"});
    for (int n : {2100, 77, 12, 4}) {
        auto dir = f.root / to_string(n);
        for (int i = 1; i <= n; ++i) {
            auto prefix = padded(i).substr(n < 1000 ? 1 : 0);
            CHECK(read(dir / (prefix + "_x" + padded(i))) == to_string(i));
        }
    }
}

void journal_roundtrips(Fixture& f) {
    const auto log = f.temp.path / "undo";
    // Every accepted mode gets a real move, including names with invalid UTF-8.
    const std::map<string, string> inputs{
        {"lower","MiX"}, {"upper","MiX"}, {"reverse","MiXς"},
        {"title","mIX"}, {"sentence","mIX tWO"}, {"snake","A_B C"}, {"rsnake","A_B C"},
        {"kebab","A-B C"}, {"rkebab","A-B C"}, {"camel","A  Mixed Name.TXT"},
        {"rcamel","iOSName.TXT"}, {"pascal","a  MIXED Name.TXT"}, {"rpascal","IOSName.TxT"},
        {"swap","!aa\\aa"}, {"swapr","!AA\\AA"}, {"sequence","52_foo"},
        {"rsequence","52_foo"}, {"date","archive.tar.gz"}, {"rdate","x_19990101.dat"},
        {"rnumeric","1X2"}, {"rbra","[x]"}, {"roperand","+x"}, {"rspecial","x!"}
    };
    auto check = [&](string flag, string mode, string name) {
        auto path = f.root / name;
        write(path, "payload");
        auto original = inode(path);
        f.invoke({"--journal", log, flag, mode});
        CHECK(!fs::exists(path));
        run({f.binary, "--undo", log}, 0);
        CHECK(names(f.root) == std::set<string>{name});
        CHECK(inode(path) == original && read(path) == "payload");
        fs::remove(path);
        fs::remove(log);
    };
    for (const auto& item : inputs)
        check("-c", item.first, item.second);
    for (string mode : {"bak","rbak","noext","title","swap","swapr","lower","upper","reverse"})
        check("-ce", mode, mode == "rbak" ? "x.TxT.bak" : "x.tXT");
    check("-c", "upper", string("a\n") + char(0xff) + "b");
}

std::string today_suffix() {
    auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
    CHECK(localtime_r(&now, &local) != nullptr);
    std::ostringstream out;
    out << std::put_time(&local, "%Y%m%d");
    return out.str();
}

struct ModeCase {
    std::string mode;
    std::string file_before;
    std::string file_after;
    std::string dir_before;
    std::string dir_after;
};

void transformation_option_matrix(Fixture& f) {
    const std::string date = today_suffix();
    const std::vector<ModeCase> regular{
        {"lower", "MiX.TXT", "mix.txt", "MiX Folder", "mix folder"},
        {"upper", "MiX.txt", "MIX.TXT", "MiX Folder", "MIX FOLDER"},
        {"reverse", "MiX.txt", "mIx.TXT", "MiX", "mIx"},
        {"title", "mIX.txt", "Mix.txt", "mIX", "Mix"},
        {"date", "Archive.tar.gz", "Archive.tar_" + date + ".gz",
                  "Archive", "Archive_" + date},
        {"swap", "abcd", "AbCd", "Folder", "FoLdEr"},
        {"swapr", "abcd", "aBcD", "Folder", "fOlDeR"},
        {"rdate", "Foo_20200101.txt", "Foo.txt", "Foo_20200101", "Foo"},
        {"pascal", "foo bar.txt", "FooBar.txt", "foo bar", "FooBar"},
        {"rpascal", "FooBar.txt", "foo bar.txt", "FooBar", "foo bar"},
        {"camel", "Foo bar.txt", "fooBar.txt", "Foo bar", "fooBar"},
        {"sentence", "fOO bAR.txt", "Foo Bar.Txt", "fOO bAR", "Foo Bar"},
        {"rcamel", "FooBar.txt", "foo bar.txt", "FooBar", "foo bar"},
        {"kebab", "Foo bar.txt", "Foo-bar.txt", "Foo bar", "Foo-bar"},
        {"rkebab", "Foo-bar.txt", "Foo bar.txt", "Foo-bar", "Foo bar"},
        {"rsnake", "Foo_bar.txt", "Foo bar.txt", "Foo_bar", "Foo bar"},
        {"snake", "Foo bar.txt", "Foo_bar.txt", "Foo bar", "Foo_bar"},
        {"rnumeric", "F1oo2.txt", "Foo.txt", "F1oo2", "Foo"},
        {"rspecial", "F!oo.txt", "Foo.txt", "F!oo", "Foo"},
        {"rbra", "[(Foo)].txt", "Foo.txt", "[(Foo)]", "Foo"},
        {"roperand", "F+oo.txt", "Foo.txt", "F+oo", "Foo"},
        {"sequence", "File", "001_File", "Folder", "001_Folder"},
        {"rsequence", "001_File.txt", "File.txt", "001_Folder", "Folder"},
    };
    const std::vector<ModeCase> extensions{
        {"lower", "MiX.TxT", "MiX.txt", "Folder", "Folder"},
        {"upper", "MiX.TxT", "MiX.TXT", "Folder", "Folder"},
        {"reverse", "MiX.TxT", "MiX.tXt", "Folder", "Folder"},
        {"title", "MiX.tXT", "MiX.Txt", "Folder", "Folder"},
        {"swap", "MiX.TXT", "MiX.TxT", "Folder", "Folder"},
        {"swapr", "MiX.txt", "MiX.tXt", "Folder", "Folder"},
        {"bak", "MiX.txt", "MiX.txt.bak", "Folder", "Folder"},
        {"rbak", "MiX.txt.bak", "MiX.txt", "Folder", "Folder"},
        {"noext", "MiX.tar.gz", "MiX.tar", "Folder", "Folder"},
    };
    const std::vector<std::string> reports{"", "-v", "-vs", "-vso"};
    const std::vector<std::vector<std::string>> depths{
        {}, {"-d0"}, {"-d1"}, {"-d", "2"}
    };
    size_t case_number = 0;

    auto run_case = [&](const ModeCase& mode, bool extension, const std::string& operation,
                        const std::string& selector, const std::string& report,
                        const std::vector<std::string>& depth_flags, bool use_symlinks) {
        const auto case_dir = f.root / ("matrix-" + std::to_string(case_number++));
        fs::create_directory(case_dir);
        const auto root = case_dir / mode.dir_before;
        fs::create_directory(root);
        const auto external_file = case_dir / "external-file";
        const auto external_dir = case_dir / "external-directory";
        write(external_file, "external file payload");
        fs::create_directory(external_dir);

        const fs::path file_link_text = "../external-file";
        const fs::path dir_link_text = "../external-directory";
        const auto file_entry = root / mode.file_before;
        const auto directory_entry = root / mode.dir_before;
        if (use_symlinks) {
            fs::create_symlink(file_link_text, file_entry);
            fs::create_directory_symlink(dir_link_text, directory_entry);
        } else {
            write(file_entry, "file payload");
            fs::create_directory(directory_entry);
        }
        write((use_symlinks ? external_dir : directory_entry) / mode.file_before,
              "nested payload");

        const auto file_inode = use_symlinks ? entry_inode(file_entry) : inode(file_entry);
        const auto dir_inode = use_symlinks ? entry_inode(directory_entry) : inode(directory_entry);
        Args args{f.binary.string(), "-ni"};
        if (!report.empty()) args.push_back(report);
        if (use_symlinks) args.push_back("-sym");
        args.insert(args.end(), depth_flags.begin(), depth_flags.end());
        if (!selector.empty()) args.push_back(selector);
        args.push_back(extension ? "-ce" : operation);
        args.push_back(mode.mode);
        args.push_back(root.string() + "/");
        const auto log = case_dir / "cli.log";
        run(args, 0, log);

        const bool scans_root = depth_flags != std::vector<std::string>{"-d0"};
        const bool scans_nested = depth_flags.empty() || depth_flags == std::vector<std::string>{"-d", "2"};
        const bool folders_enabled = !extension && selector != "-fi";
        const bool folders_selected = scans_root && folders_enabled;
        const bool files_selected = scans_root && (extension || selector != "-fo");
        const bool root_selected = operation == "-cp" && folders_enabled;
        const auto actual_root = root_selected ? case_dir / mode.dir_after : root;
        CHECK(fs::is_directory(actual_root));
        CHECK(!fs::exists(root) || actual_root == root);

        const auto actual_file_name = files_selected ? std::string(mode.file_after)
                                                     : std::string(mode.file_before);
        const auto actual_file = actual_root / actual_file_name;
        if (!(fs::exists(actual_file) || fs::is_symlink(actual_file)))
            throw std::runtime_error("missing transformed file in " + operation + "/" + mode.mode +
                                     "/" + selector + "/" + report +
                                     (use_symlinks ? "/sym" : "/plain") + ": " + actual_file.string());
        if (use_symlinks && files_selected) {
            CHECK(fs::is_symlink(actual_file));
            CHECK(fs::read_symlink(actual_file) == file_link_text);
            CHECK(entry_inode(actual_file) == file_inode);
            CHECK(read(external_file) == "external file payload");
        } else if (use_symlinks) {
            CHECK(fs::is_symlink(actual_file));
            CHECK(fs::read_symlink(actual_file) == file_link_text);
            CHECK(entry_inode(actual_file) == file_inode);
        } else {
            CHECK(inode(actual_file) == file_inode);
            CHECK(read(actual_file) == "file payload");
        }

        const auto actual_dir_name = folders_selected ? std::string(mode.dir_after)
                                                      : std::string(mode.dir_before);
        const auto actual_dir = actual_root / actual_dir_name;
        CHECK(fs::is_directory(actual_dir));
        if (use_symlinks && folders_selected) {
            CHECK(fs::is_symlink(actual_dir));
            CHECK(fs::read_symlink(actual_dir) == dir_link_text);
            CHECK(entry_inode(actual_dir) == dir_inode);
        } else if (use_symlinks) {
            CHECK(fs::is_symlink(actual_dir));
            CHECK(fs::read_symlink(actual_dir) == dir_link_text);
            CHECK(entry_inode(actual_dir) == dir_inode);
        } else {
            CHECK(inode(actual_dir) == dir_inode);
        }

        const bool nested_selected = scans_nested && (extension || selector != "-fo");
        const auto nested_name = nested_selected ? std::string(mode.file_after)
                                                 : std::string(mode.file_before);
        const auto nested_path = (use_symlinks ? external_dir : actual_dir) / nested_name;
        CHECK(read(nested_path) == "nested payload");
    };

    for (const auto& mode : regular) {
        for (const auto& operation : {std::string("-c"), std::string("-cp")}) {
            if (operation == "-cp" && mode.mode == "sequence") continue;
            for (const auto& selector : {std::string{}, std::string("-fi"), std::string("-fo")}) {
                for (const auto& report : reports) {
                    for (const auto& depth_flags : depths) {
                        run_case(mode, false, operation, selector, report, depth_flags, false);
                        run_case(mode, false, operation, selector, report, depth_flags, true);
                    }
                }
            }
        }
    }
    for (const auto& mode : extensions) {
        for (const auto& report : reports) {
            for (const auto& depth_flags : depths) {
                run_case(mode, true, "-ce", {}, report, depth_flags, false);
                run_case(mode, true, "-ce", {}, report, depth_flags, true);
            }
        }
    }
}

void undo_partial_and_nested(Fixture& f) {
    auto log = f.temp.path / "undo";
    fs::create_directory(f.root / "Child");
    auto original = f.root / "Child/MiXeD";
    write(original, "original");
    fs::create_symlink("MiXeD", f.root / "Child/LiNk");
    for (auto n : {"A","a"}) write(f.root / n, n);
    f.invoke({"--journal",log,"-sym","-cp","lower"}, 1);
    auto renamed = f.temp.path / "parent/child/mixed";
    CHECK(read(renamed) == "original");
    CHECK(fs::read_symlink(renamed.parent_path() / "link") == "MiXeD");
    fs::create_directory(f.root);
    run({f.binary,"--undo",log}, 1, f.temp.path / "log");
    fs::remove(f.root);
    run({f.binary,"--undo",log}, 0);
    run({f.binary,"--undo",log}, 0);
    CHECK(read(original) == "original" && read(f.root/"A") == "A" && read(f.root/"a") == "a");
    CHECK(fs::read_symlink(f.root/"Child/LiNk") == "MiXeD");
    f.invoke({"--journal",log,"-c","upper"}, 1);
    f.invoke({"--journal",f.root/"newlog","-c","upper"}, 1);
    CHECK(read(original) == "original");
}

void case_edge_cases(Fixture& f) {
    write(f.root / "ςΣσıiİI", "Greek and Turkish");
    f.invoke({"-c","reverse"});
    CHECK(read(f.root / "ςσΣıIİi") == "Greek and Turkish");
    f.invoke({"-c","reverse"});
    CHECK(read(f.root / "ςΣσıiİI") == "Greek and Turkish");
    write(f.root / "!ab\\cd", "backslash");
    f.invoke({"-c","swap"});
    CHECK(read(f.root / "!Ab\\Cd") == "backslash");
}

void wait_for_output(int fd, const string& needle) {
    string output;
    char data[4096];
    while (output.find(needle) == string::npos) {
        pollfd event{fd, POLLIN, 0};
        CHECK(poll(&event, 1, 5000) == 1);
        auto n = ::read(fd, data, sizeof(data));
        CHECK(n > 0);
        output.append(data, n);
    }
}

void interrupt_terminal(Fixture& f) {
    for (int i = 0; i < 2048; ++i) write(f.root / ("File" + to_string(i)));
    int master = posix_openpt(O_RDWR | O_NOCTTY);
    CHECK(master >= 0 && grantpt(master) == 0 && unlockpt(master) == 0);
    int slave = open(ptsname(master), O_RDWR | O_NOCTTY);
    termios before{}, after{};
    CHECK(slave >= 0 && tcgetattr(slave, &before) == 0);
    auto path = f.root.string() + "/";
    auto pid = fork();
    CHECK(pid >= 0);
    if (!pid) {
        close(master);
        if (dup2(slave, 0) < 0 || dup2(slave, 1) < 0 || dup2(slave, 2) < 0) _exit(126);
        close(slave);
        alarm(10);
        execl(f.binary.c_str(), f.binary.c_str(), "-v", "-c", "lower", path.c_str(), nullptr);
        _exit(127);
    }
    try {
        wait_for_output(master, "(y/n)");
        CHECK(::write(master, "y\n", 2) == 2);
        wait_for_output(master, "Renamed");
        CHECK(kill(pid, SIGINT) == 0);
    } catch (...) {
        kill(pid, SIGKILL);
        waitpid(pid, nullptr, 0);
        close(master);
        close(slave);
        throw;
    }
    int status;
    CHECK(waitpid(pid, &status, 0) == pid);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGINT);
    CHECK(tcgetattr(slave, &after) == 0);
    close(slave);
    close(master);
    CHECK(after.c_lflag == before.c_lflag);
}

int main(int argc, char** argv) {
    if (argc != 2) { std::cerr << "Usage: regression RENAMER\n"; return 2; }
    if (setenv("OMP_NUM_THREADS", "4", 0) != 0) return 2;
    struct Case { const char* name; void (*run)(Fixture&); };
    const Case cases[] = {
        {"journal all modes", journal_roundtrips}, {"nested partial undo", undo_partial_and_nested},
        {"transformations across valid option combinations", transformation_option_matrix},
        {"case edge cases", case_edge_cases}, {"sequence round-trip", sequence_roundtrip},
        {"sequence ties", sequence_ties}, {"headless verbose sequence", headless_verbose_sequence},
        {"file collisions", collisions}, {"dangling destination", dangling_destination},
        {"overlapping roots", overlapping_roots}, {"link cycle", link_cycle},
        {"extension depth", extension_depth}, {"date round-trip", date_roundtrip},
        {"occupied cycle", occupied_cycle}, {"invalid CLI", invalid_cli},
        {"depth and scope matrix", depth_matrix}, {"extension modes", extension_modes},
        {"symlink scope", symlink_scope}, {"dangling symlink rename", dangling_symlink_rename},
        {"shortest alias depth", shortest_depth},
        {"special entries", special_entries}, {"parallel mixed outcomes", wide_mixed_outcomes},
        {"directory collisions", directory_collisions}, {"explicit root collisions", explicit_root_collisions},
        {"spelled symlink roots", spelled_symlink_roots}, {"Unicode and camel names", unicode_and_camel},
        {"uneven sequence", uneven_sequence}, {"interrupted terminal", interrupt_terminal}
    };
    int failed = 0;
    for (const auto& c : cases) {
        try {
            Fixture f(fs::absolute(argv[1]));
            c.run(f);
        } catch (const std::exception& e) {
            ++failed;
            std::cerr << "FAIL " << c.name << ": " << e.what() << '\n';
        }
    }
    std::cout << (std::size(cases) - failed) << '/' << std::size(cases) << " regression tests passed\n";
    return failed ? 1 : 0;
}

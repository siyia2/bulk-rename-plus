// SPDX-License-Identifier: GPL-3.0-or-later
#include "test_support.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>

using namespace test;
using std::string;
using std::to_string;

struct Workload {
    const char* name;
    int folders, files;
    bool deep;
    int tail_files = -1;
    int file_count(int i) const { return i && tail_files >= 0 ? tail_files : files; }
};

void benchmark(const std::array<string, 2>& binaries, const Workload& workload) {
    TempDir temp;
    std::vector<fs::path> directories;
    auto nested = temp.path;
    for (int i = 0; i < workload.folders; ++i) {
        auto dir = workload.deep ? nested : temp.path / to_string(i);
        directories.push_back(dir);
        fs::create_directories(dir);
        for (int j = 0; j < workload.file_count(i); ++j)
            write(dir / (to_string(j) + ".tXt"), to_string(i) + "-" + to_string(j));
        nested /= "sub";
    }

    constexpr std::array<int, 4> limits{1, 2, 4, 8};
    std::array<size_t, 8> order;
    std::iota(order.begin(), order.end(), 0);
    std::array<std::vector<double>, 8> times;
    for (unsigned rep = 0; rep < 6; ++rep) {
        std::mt19937 rng(rep);
        std::shuffle(order.begin(), order.end(), rng);
        for (auto index : order) {
            const string threads = to_string(limits[index % limits.size()]);
            if (setenv("OMP_NUM_THREADS", threads.c_str(), 1) != 0) system_failure("setenv");
            Args args{binaries[index / limits.size()], "-ni", "-ce", "reverse", temp.path.string() + "/"};
            auto start = std::chrono::steady_clock::now();
            run(args, 0, {}, 0);
            std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - start;
            if (rep != 0) times[index].push_back(elapsed.count());
        }
    }
    for (int i = 0; i < workload.folders; ++i) {
        for (int j = 0; j < workload.file_count(i); ++j) {
            auto path = directories[i] / (to_string(j) + ".tXt");
            if (read(path) != to_string(i) + "-" + to_string(j))
                throw std::runtime_error("incorrect contents: " + path.string());
        }
    }
    for (size_t b = 0; b < binaries.size(); ++b) {
        std::cout << workload.name << '\t' << binaries[b];
        for (size_t t = 0; t < limits.size(); ++t) {
            auto& samples = times[b * limits.size() + t];
            std::sort(samples.begin(), samples.end());
            std::cout << '\t' << samples[samples.size() / 2];
        }
        std::cout << '\n';
    }
}

int main(int argc, char** argv) {
    if (argc != 3) { std::cerr << "Usage: benchmark_threads OLD_BINARY NEW_BINARY\n"; return 2; }
    try {
        if (setenv("OMP_DYNAMIC", "FALSE", 1) != 0) system_failure("setenv");
        std::array<string, 2> binaries{fs::canonical(argv[1]).string(), fs::canonical(argv[2]).string()};
        std::cout << std::fixed << std::setprecision(2)
                  << "tree\tbinary\t1 thread (ms)\t2 threads\t4 threads\t8 threads\n";
        for (const Workload& w : {Workload{"wide", 64, 96, false}, {"flat", 1, 6144, false},
                                  {"deep", 16, 64, true}, {"four", 4, 1536, false},
                                  {"uneven", 24, 5800, false, 15}})
            benchmark(binaries, w);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}

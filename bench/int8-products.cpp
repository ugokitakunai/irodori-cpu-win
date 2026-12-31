// Warm int8 matrix products without a model. Select the kernel set with IRODORI_KERNELS.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#include "kernels.h"

using namespace irodori;

namespace {
void measure(const Kernels & k, int rows, int in, int out, int taps) {
    std::mt19937 rng(42);
    std::vector<float> x(rows * in), w(in * out * taps), b(out), y(rows * out);
    for (auto * v : {&x, &w, &b}) for (float & a : *v) a = (int(rng() % 255) - 127) / 127.f;
    Packed packed;
    k.pack({DType::F32, w.data(), in, out, taps}, Format::Int8, packed);
    auto run = [&] { k.conv1d(x.data(), rows, packed, b.data(), 1, y.data()); };
    for (int j = 0; j < 5; j++) run();
    const int repeats = int(5000000000LL / (int64_t(rows) * in * out * taps)) + 1;
    const auto start = std::chrono::steady_clock::now();
    for (int j = 0; j < repeats; j++) run();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    double sum = 0;
    for (float v : y) sum += v;
    std::printf("%s %d threads %dx%dx%d k%d %.4f ms checksum %.12g\n", k.name, threads(), rows, in, out, taps, ms / repeats, sum);
}
}  // namespace

int main(int argc, char ** argv) {
    set_threads(argc > 1 ? std::atoi(argv[1]) : 1);
    const Kernels k = select_kernels({Precision::Int8, Precision::Int8});
    measure(k, 128, 1280, 1280, 1);
    measure(k, 512, 192, 192, 7);
    measure(k, 1, 1280, 3840, 1);
}

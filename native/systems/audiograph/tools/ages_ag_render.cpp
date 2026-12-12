// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Offline renderer of the M1 sample graphs (tests/m1_graphs.hpp). Prints the SHA-256
// of each render's samples.
//
//   ages_ag_render [--wav DIR] [--fixtures DIR] [--check DIR]
//     --wav       write DIR/<name>.wav (32-bit float stereo)
//     --fixtures  write DIR/<name>.agraph and DIR/golden_m1.txt
//     --check     fail unless the blobs and hashes match those in DIR
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include "tests/m1_graphs.hpp"
#include "tools/sha256.hpp"

using namespace ages::ag::test;

namespace {

bool write_file(const std::string& path, const void* data, size_t size)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = fwrite(data, 1, size, f) == size;
    return fclose(f) == 0 && ok;
}

std::vector<uint8_t> read_file(const std::string& path)
{
    std::vector<uint8_t> data;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return data;
    uint8_t chunk[4096];
    for (size_t n; (n = fread(chunk, 1, sizeof chunk, f)) > 0;) data.insert(data.end(), chunk, chunk + n);
    fclose(f);
    return data;
}

std::vector<uint8_t> wav(const std::vector<float>& samples)
{
    std::vector<uint8_t> out;
    const auto text = [&](const char* s) { out.insert(out.end(), s, s + 4); };
    const auto number = [&](uint32_t v, int bytes) {
        for (int i = 0; i < bytes; ++i) out.push_back((uint8_t)(v >> (8 * i)));
    };
    const uint32_t data = (uint32_t)(samples.size() * sizeof(float));
    text("RIFF");
    number(36 + data, 4);
    text("WAVE");
    text("fmt ");
    number(16, 4);
    number(3, 2); // IEEE float
    number(kM1Channels, 2);
    number(kM1SampleRate, 4);
    number(kM1SampleRate * kM1Channels * 4, 4);
    number(kM1Channels * 4, 2);
    number(32, 2);
    text("data");
    number(data, 4);
    const uint8_t* p = reinterpret_cast<const uint8_t*>(samples.data());
    out.insert(out.end(), p, p + data);
    return out;
}

} // namespace

int main(int argc, char** argv)
{
    std::string wav_dir, fixture_dir, check_dir;
    for (int i = 1; i < argc; i += 2) {
        std::string* value = !strcmp(argv[i], "--wav")        ? &wav_dir
                             : !strcmp(argv[i], "--fixtures") ? &fixture_dir
                             : !strcmp(argv[i], "--check")    ? &check_dir
                                                              : nullptr;
        if (!value || i + 1 >= argc) {
            fprintf(stderr, "usage: ages_ag_render [--wav DIR] [--fixtures DIR] [--check DIR]\n");
            return 2;
        }
        *value = argv[i + 1];
    }

    std::string golden;
    bool ok = true;
    for (uint32_t which = 0; which < sizeof kM1Cases / sizeof *kM1Cases; ++which) {
        const char* name = kM1Cases[which].name;
        const std::vector<uint8_t> blob = kM1Cases[which].graph();
        const std::vector<float> samples = render_m1(which);
        double peak = 0.0;
        for (const float x : samples) peak = (double)(x < 0 ? -x : x) > peak ? (double)(x < 0 ? -x : x) : peak;
        const std::string line =
            std::string(name) + " " + ages::ag::tools::sha256_hex(samples.data(), samples.size() * sizeof(float));
        printf("%s  peak %.3f\n", line.c_str(), peak);
        golden += line + "\n";
        if (!wav_dir.empty()) {
            const std::vector<uint8_t> file = wav(samples);
            ok = write_file(wav_dir + "/" + name + ".wav", file.data(), file.size()) && ok;
        }
        if (!fixture_dir.empty())
            ok = write_file(fixture_dir + "/" + name + ".agraph", blob.data(), blob.size()) && ok;
        if (!check_dir.empty() && read_file(check_dir + "/" + name + ".agraph") != blob) {
            printf("%s: the graph differs from its fixture\n", name);
            ok = false;
        }
        // Silence would hash just as well: the renders must make sound.
        if (!(peak > 0.01 && peak < 16.0)) {
            printf("%s: implausible peak\n", name);
            ok = false;
        }
    }
    if (!fixture_dir.empty()) ok = write_file(fixture_dir + "/golden_m1.txt", golden.data(), golden.size()) && ok;
    if (!check_dir.empty()) {
        const std::vector<uint8_t> expected = read_file(check_dir + "/golden_m1.txt");
        if (std::string(expected.begin(), expected.end()) != golden) {
            printf("hashes differ from golden_m1.txt\n");
            ok = false;
        }
    }
    return ok ? 0 : 1;
}

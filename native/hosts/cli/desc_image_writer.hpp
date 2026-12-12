// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Writes desc images (desc_image.h) for a scenario's generated settings header.
// Used by system tests, which may include their system's derived header: they
// build the structs here and the scenario only ever sees bytes. Our own code.
#ifndef AGES_CLI_DESC_IMAGE_WRITER_HPP
#define AGES_CLI_DESC_IMAGE_WRITER_HPP

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

namespace descimage {

// One image: the root struct first (offset 0), then whatever it points to.
// Structs are copied as they are, so set every pointer field to null and link
// it afterwards.
class Image {
public:
    uint32_t put_bytes(const void* data, size_t size)
    {
        const uint32_t at = uint32_t(bytes_.size());
        bytes_.resize(at + ((size + 7) & ~size_t(7)), 0);
        if (size) memcpy(bytes_.data() + at, data, size);
        return at;
    }
    template <class T>
    uint32_t put(const T& value) { return put_bytes(&value, sizeof value); }
    template <class T>
    uint32_t put_array(const T* values, uint32_t count) { return put_bytes(values, sizeof(T) * count); }
    uint32_t put_string(const char* text) { return put_bytes(text, strlen(text) + 1); }
    // The pointer field at byte `field` points at byte `target`.
    void link(uint32_t field, uint32_t target)
    {
        const uint64_t offset = target;
        memcpy(bytes_.data() + field, &offset, sizeof offset);
        relocs_.push_back(field);
    }
    const std::vector<uint8_t>& bytes() const { return bytes_; }

    // C text defining `static const desc_image <name>`.
    std::string emit(const std::string& name) const
    {
        std::string out = "static const uint64_t " + name + "_words[] = {";
        char word[32];
        for (size_t i = 0; i < bytes_.size(); i += 8) {
            uint64_t w;
            memcpy(&w, bytes_.data() + i, sizeof w);
            snprintf(word, sizeof word, "%s0x%llxu", i == 0 ? "\n    " : i % 48 ? ", " : ",\n    ",
                     (unsigned long long)w);
            out += word;
        }
        out += "\n};\n";
        if (!relocs_.empty()) {
            out += "static const uint32_t " + name + "_relocs[] = {";
            for (size_t i = 0; i < relocs_.size(); ++i) out += (i ? ", " : "") + std::to_string(relocs_[i]) + "u";
            out += "};\n";
        }
        out += "static const desc_image " + name + " = {" + name + "_words, " + std::to_string(bytes_.size()) +
               "u, " + std::to_string(relocs_.size()) + "u, " +
               (relocs_.empty() ? std::string("0") : name + "_relocs") + "};\n";
        return out;
    }

private:
    std::vector<uint8_t> bytes_;
    std::vector<uint32_t> relocs_;
};

// The generated header: a banner, then every image. Compared against the file
// on disk unless AGES_WRITE_HOST_SETTINGS is set, in which case it is written.
// Returns 0 when the file on disk is current (or was written).
inline int write_or_check(const char* path, const std::string& banner, const std::string& body)
{
    const std::string text = banner + body;
    if (getenv("AGES_WRITE_HOST_SETTINGS")) {
        FILE* f = fopen(path, "wb");
        if (!f) return 1;
        fwrite(text.data(), 1, text.size(), f);
        fclose(f);
        printf("wrote %s\n", path);
        return 0;
    }
    std::string disk;
    if (FILE* f = fopen(path, "rb")) {
        char buffer[4096];
        size_t n;
        while ((n = fread(buffer, 1, sizeof buffer, f)) > 0) disk.append(buffer, n);
        fclose(f);
    }
    if (disk == text) return 0;
    fprintf(stderr, "%s is stale: rerun this test with AGES_WRITE_HOST_SETTINGS=1\n", path);
    return 1;
}

}  // namespace descimage

#endif

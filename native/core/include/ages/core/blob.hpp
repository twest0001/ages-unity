// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Writer and reader for the state blob format of ages_plugin.h.
#ifndef AGES_CORE_BLOB_HPP
#define AGES_CORE_BLOB_HPP

#include "ages/ages_plugin.h"
#include "ages/core/array.hpp"

namespace ages {

// IEEE CRC-32 (reflected, polynomial 0xEDB88320). crc32 of "123456789" is 0xCBF43926.
uint32_t crc32(const void* data, uint64_t size, uint32_t seed = 0);

// Builds a blob in host memory, then hands it to an ages_writer in one write.
// Errors are sticky: check the result of finish().
// Do not write structs that contain padding or pointers: their bytes go into the blob.
class BlobWriter {
public:
    // `system` is the plugin name (at most 15 chars); `schema` its state_schema.
    BlobWriter(Host host, const char* system, uint32_t schema);

    // A hint for large blobs: allocate once for `size` bytes instead of growing.
    void reserve(uint64_t size);
    bool begin_chunk(uint32_t tag, uint32_t version, uint32_t flags = 0);
    bool end_chunk();  // pads the payload to 8 bytes
    bool write(const void* data, uint64_t size);  // inside a chunk only
    template <class T>
    bool put(const T& value)
    {
        static_assert(__is_trivially_copyable(T), "POD only");
        return write(&value, sizeof(T));
    }
    bool ok() const { return error_ == AGES_OK; }
    uint64_t size() const { return buf_.size(); }  // bytes built so far
    // Fills in sizes, chunk count and CRC-32 and writes the whole blob. Call once.
    ages_result finish(const ages_writer* out);

private:
    bool fail(ages_result r);
    Array<uint8_t> buf_;
    uint32_t chunk_count_ = 0;
    uint32_t chunk_at_ = 0;  // offset of the open chunk header, 0 if none
    ages_result error_ = AGES_OK;
};

// Reads an untrusted blob. The data is borrowed, not copied, and may be unaligned.
// Every failure is AGES_ERR_CORRUPT_DATA.
class BlobReader {
public:
    // Checks magic, format, system name, size, CRC-32 and every chunk header.
    ages_result open(const void* data, uint64_t size, const char* system);

    // The writer's state_schema. The caller checks the range it can migrate from.
    uint32_t schema() const { return schema_; }

    // Advance to the next chunk; false after the last one. The read cursor is set to
    // the start of its payload.
    bool next_chunk(ages_state_chunk* out);
    void rewind();

    // Reads from the current chunk's payload only.
    ages_result read(void* out, uint64_t size);
    template <class T>
    ages_result get(T* out)
    {
        static_assert(__is_trivially_copyable(T), "POD only");
        return read(out, sizeof(T));
    }
    // Reads `count` elements into `out` (resized). The count is checked against the
    // chunk before anything is allocated.
    template <class T>
    ages_result read_array(Array<T>* out, uint32_t count)
    {
        if (uint64_t(count) * sizeof(T) > remaining()) return AGES_ERR_CORRUPT_DATA;
        if (!out->resize(count)) return AGES_ERR_OUT_OF_MEMORY;
        return read(out->data(), uint64_t(count) * sizeof(T));
    }
    uint64_t remaining() const { return end_ - at_; }  // unread bytes of the current chunk

private:
    const uint8_t* data_ = nullptr;
    uint64_t size_ = 0;
    uint64_t next_ = 0;  // offset of the next chunk header
    uint64_t at_ = 0;    // read cursor
    uint64_t end_ = 0;   // end of the current payload
    uint32_t schema_ = 0;
    uint32_t chunk_count_ = 0;
    uint32_t chunks_left_ = 0;
};

}  // namespace ages

#endif

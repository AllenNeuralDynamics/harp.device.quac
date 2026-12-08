#ifndef SD_WRITE_BUFFER_H
#define SD_WRITE_BUFFER_H

#include <array>
#include <cstdio>
#include <span>
#include "ff.h"
#include "pico/sha256.h"

// Streams file bytes to FatFs and the DMA-backed SHA-256 engine. The caller
// owns the open file and is responsible for closing it after finish or abort.
class SdWriteBuffer
{
    static constexpr size_t SECTOR_SIZE = 512;
    static constexpr size_t BUFFER_SIZE = 4096;
    static_assert(BUFFER_SIZE >= SECTOR_SIZE && BUFFER_SIZE % SECTOR_SIZE == 0);

public:
    SdWriteBuffer() = default;
    SdWriteBuffer(const SdWriteBuffer&) = delete;
    SdWriteBuffer& operator=(const SdWriteBuffer&) = delete;

    ~SdWriteBuffer() {abort();}

    bool begin(FIL& file)
    {
        const int result = pico_sha256_try_start(&sha_, SHA256_BIG_ENDIAN, true);
        if (result != PICO_OK)
        {
            std::printf("SD upload: could not start SHA-256 (%d)\n", result);
            return false;
        }
        file_ = &file;
        buffer_index_ = 0;
        filled_ = 0;
        return true;
    }

    // Fill this span directly from the input, then commit the bytes received.
    std::span<uint8_t> space()
    {return std::span(buffers_[buffer_index_]).subspan(filled_);}

    bool commit(size_t bytes)
    {
        filled_ += bytes;
        return filled_ != BUFFER_SIZE || flush();
    }

    bool finish(sha256_result_t& digest)
    {
        // Hash and write only the valid bytes in the final partial buffer.
        if (filled_ != 0 && !flush())
            return false;
        pico_sha256_finish(&sha_, &digest);
        file_ = nullptr;
        return true;
    }

    void abort()
    {
        if (file_ != nullptr)
        {
            // A null result discards the hash and releases the DMA channel.
            pico_sha256_finish(&sha_, nullptr);
            file_ = nullptr;
        }
    }

private:
    bool flush()
    {
        // The next SHA update waits for the previous DMA before that buffer
        // can become writable again. SD and SHA only read the current buffer.
        const auto* data = buffers_[buffer_index_].data();
        pico_sha256_update(&sha_, data, filled_);
        UINT written = 0;
        const FRESULT result = f_write(file_, data, filled_, &written);
        // FatFs can report FR_OK with fewer bytes written when the volume is full.
        if (result != FR_OK || written != filled_)
        {
            std::printf("SD upload: buffer write failed (%d, %u/%zu bytes)\n",
                        result, written, filled_);
            return false;
        }
        buffer_index_ ^= 1;
        filled_ = 0;
        return true;
    }

    alignas(4) std::array<std::array<uint8_t, BUFFER_SIZE>, 2> buffers_;
    pico_sha256_state_t sha_; // SHA accelerator and DMA state for one upload.
    FIL* file_ = nullptr; // Borrowed handle; non-null while SHA is active.
    size_t buffer_index_ = 0; // Buffer currently available for input.
    size_t filled_ = 0; // Valid bytes accumulated in that buffer.
};

#endif // SD_WRITE_BUFFER_H

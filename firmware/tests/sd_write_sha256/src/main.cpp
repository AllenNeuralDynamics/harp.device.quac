#include "sd_write_buffer.h"
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include <algorithm>
#include <array>
#include <cstdio>

namespace {

constexpr char test_path[] = "/QUACTST.BIN";

// Each case hashes a prefix of the same deterministic byte sequence.
struct TestVector
{
    size_t size;
    std::array<uint8_t, 32> digest;
};

// Reference digests computed independently of the Pico SHA accelerator.
constexpr TestVector vectors[] = {
    {511, {0x04, 0xb9, 0x5a, 0xce, 0x05, 0x56, 0x93, 0xad,
           0x02, 0x76, 0x90, 0x7b, 0x16, 0xef, 0x26, 0xb3,
           0xd9, 0x49, 0x07, 0x55, 0x89, 0xbb, 0xd1, 0xe6,
           0x22, 0xf1, 0x88, 0x88, 0x7e, 0x8f, 0x37, 0xc7}},
    {512, {0x47, 0x9a, 0xd7, 0x15, 0x98, 0xde, 0x18, 0x21,
           0x71, 0x23, 0x0a, 0xcb, 0xe3, 0x32, 0x2c, 0xda,
           0xc3, 0xb9, 0xbb, 0x9f, 0x70, 0x89, 0x4a, 0x7c,
           0xc3, 0xe7, 0xb5, 0x26, 0xbe, 0x46, 0x69, 0x3b}},
    {513, {0x63, 0x37, 0xdc, 0xf6, 0xa6, 0xc9, 0x8b, 0x4a,
           0xa7, 0x13, 0x28, 0x72, 0xa1, 0x70, 0x0b, 0xef,
           0xda, 0xda, 0x0e, 0xea, 0xc1, 0x33, 0x51, 0xc2,
           0x75, 0x21, 0x8d, 0x20, 0xca, 0x76, 0x78, 0xa8}},
    {1025, {0xcb, 0x49, 0x41, 0x8a, 0xf5, 0xa1, 0xc5, 0xdc,
            0x2f, 0xab, 0xca, 0xe2, 0x99, 0xec, 0xb6, 0x67,
            0x13, 0x72, 0xda, 0xc9, 0xcb, 0x6d, 0x15, 0xf0,
            0xb6, 0x9e, 0x72, 0x50, 0xd1, 0xf1, 0x04, 0xca}},
};

FATFS fs;
FIL file;
SdWriteBuffer writer; // Reused to check that finish and abort release resources.
std::array<uint8_t, 1026> readback; // Largest case plus one byte to detect padding.

uint8_t sample_at(size_t offset)
{return (offset * 13 + 7) & 255;}

bool write_fragmented(size_t size)
{
    // An input fragment does not normally align with a sector boundary.
    constexpr size_t fragment_size = 63;
    for (size_t offset = 0; offset < size;)
    {
        const auto dest = writer.space();
        const size_t count = std::min({size - offset, dest.size(), fragment_size});
        for (size_t i = 0; i < count; ++i)
            dest[i] = sample_at(offset + i);
        if (!writer.commit(count))
            return false;
        offset += count;
    }
    return true;
}

bool run_case(const TestVector& test, bool abandon_sector)
{
    const FRESULT opened = f_open(&file, test_path, FA_WRITE | FA_CREATE_NEW);
    if (opened != FR_OK)
    {
        std::printf("Could not create %s (%d); existing files are not overwritten.\n",
                    test_path, opened);
        return false;
    }

    sha256_result_t digest;
    bool ok = writer.begin(file) && write_fragmented(test.size);
    if (abandon_sector)
        writer.abort();
    else
    {
        ok = ok && writer.finish(digest) &&
             std::equal(test.digest.begin(), test.digest.end(), digest.bytes);
        writer.abort();
    }
    const FRESULT closed = f_close(&file);
    ok = ok && closed == FR_OK;

    if (!abandon_sector && ok)
    {
        if (f_open(&file, test_path, FA_READ) != FR_OK)
            ok = false;
        else
        {
            // Read one byte past the expected end to catch extra writes.
            UINT read = 0;
            ok = f_read(&file, readback.data(), test.size + 1, &read) == FR_OK &&
                 read == test.size;
            for (size_t i = 0; ok && i < test.size; ++i)
                ok = readback[i] == sample_at(i);
            ok = (f_close(&file) == FR_OK) && ok;
        }
    }
    return (f_unlink(test_path) == FR_OK) && ok;
}

} // namespace

int main()
{
    stdio_init_all();
    while (!stdio_usb_connected())
        sleep_ms(50);

    const FRESULT mounted = f_mount(&fs, "", 1);
    if (mounted != FR_OK)
        panic("Could not mount test SD card (%d)", mounted);

    // Submit a full sector to SHA DMA before aborting, then reuse the writer.
    bool ok = run_case(vectors[1], true);
    std::printf("Abort with SHA DMA started: %s\n", ok ? "PASS" : "FAIL");
    for (const auto& test : vectors)
    {
        const bool passed = run_case(test, false);
        std::printf("%zu bytes: %s\n", test.size, passed ? "PASS" : "FAIL");
        ok = ok && passed;
    }
    std::printf("SD write and SHA-256: %s\n", ok ? "PASS" : "FAIL");
}

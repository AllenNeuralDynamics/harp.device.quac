#include "quac_app.h"
#include "sd_write_buffer.h"
#include <etl/crc32.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <optional>
#include <span>
#include <strings.h>

// Read by the core-0 GPIO interrupt handler to suppress starts during SD access.
volatile bool sd_maintenance_active = false;

namespace {

constexpr const char* upload_directory = "/QUAC";
constexpr unsigned last_file_id = UINT8_MAX;
static_assert(sizeof(sha256_result_t{}.bytes) == app_regs.file_hash.size());

// A successful selection authorizes one upload attempt, not a series of writes.
bool upload_armed = false;
// Track validity separately from the digest bytes returned by FileHash.
bool hash_valid = false;
// One handle is shared by the data file and digest. Keep it if close fails so
// the next operation can retry closing it.
FIL storage_file{};
bool storage_file_open = false;
SdWriteBuffer sd_writer;

void clear_hash()
{
    app_regs.file_hash.fill(0);
    hash_valid = false;
}

// Scoped access to non-reentrant FatFs. Excludes core-1 playback reads and
// prevents external triggers from starting a transfer while the card is in use.
class SdAccess
{
public:
    explicit SdAccess(bool require_all_idle)
    {
        // Gate triggers before checking DMA state so a new transfer cannot
        // start between the idle check and acquisition of the mutex.
        sd_maintenance_active = true;
        for (size_t i = 0; i < NUM_CHANNELS; ++i)
        {
            if ((require_all_idle || app_regs.active_players[i] == player_t::file) &&
                bufs[i].is_transferring())
                return;
        }
        mutex_enter_blocking(&sd_playback_mutex);
        locked_ = true;
    }

    ~SdAccess()
    {
        if (locked_)
            mutex_exit(&sd_playback_mutex);
        sd_maintenance_active = false;
    }

    explicit operator bool() const {return locked_;}

private:
    // The trigger gate is set even if the idle check rejects mutex acquisition.
    bool locked_ = false;
};

// Releases playback handles before mutation and refreshes the affected players
// on scope exit. Must be used while SdAccess holds the mutex.
class PlaybackFiles
{
public:
    bool close()
    {
        for (size_t i = 0; i < NUM_CHANNELS; ++i)
        {
            auto& player = file_players[i];
            if (player.file_is_open())
            {
                const FRESULT result = player.close_file();
                if (result != FR_OK)
                {
                    std::printf("SD maintenance: could not close player %zu (%d)\n", i, result);
                    return false;
                }
            }
            rearm_[i] = app_regs.active_players[i] == player_t::file;
        }
        return true;
    }

    ~PlaybackFiles()
    {
        // Reload prefetched data after replacement; a deleted file stays unarmed.
        for (size_t i = 0; i < NUM_CHANNELS; ++i)
        {
            if (rearm_[i])
                file_players[i].setup();
        }
    }

private:
    // Mark selected file players only after their old handles are cleared, so
    // a partial close failure still rearms the players already processed.
    std::array<bool, NUM_CHANNELS> rearm_{};
};

// The data file and its binary digest share the same managed ID.
struct FilePaths
{
    explicit FilePaths(unsigned id)
    {
        std::snprintf(data, sizeof(data), "%s/%u.BIN", upload_directory, id);
        std::snprintf(hash, sizeof(hash), "%s/%u.SHA", upload_directory, id);
    }

    char data[sizeof("/QUAC/255.BIN")];
    char hash[sizeof("/QUAC/255.SHA")];
};

bool check_fatfs(FRESULT result, const char* operation, const char* path)
{
    if (result == FR_OK)
        return true;
    std::printf("SD %s %s failed (%d)\n", operation, path, result);
    return false;
}

bool missing(FRESULT result)
{return result == FR_NO_FILE || result == FR_NO_PATH;}

bool close_storage_file(const char* path)
{
    if (!storage_file_open)
        return true;
    if (!check_fatfs(f_close(&storage_file), "close", path))
        return false;
    storage_file_open = false;
    return true;
}

bool open_storage_file(const char* path, BYTE mode)
{
    if (!close_storage_file("after previous error") ||
        !check_fatfs(f_open(&storage_file, path, mode), "open", path))
        return false;
    storage_file_open = true;
    return true;
}

bool remove_file(const char* path)
{
    // Missing files need no cleanup, but a directory at a managed path is not a file.
    FILINFO info{};
    const FRESULT result = f_stat(path, &info);
    if (missing(result))
        return true;
    if (!check_fatfs(result, "stat", path))
        return false;
    if (info.fattrib & AM_DIR)
    {
        std::printf("SD delete refused: %s is a directory\n", path);
        return false;
    }
    return check_fatfs(f_unlink(path), "delete", path);
}

// Accepts only names that FilePaths can produce, such as "7.BIN". FAT names are
// case-insensitive, so "7.bin" is the same file. Leading zeros name other files.
std::optional<uint8_t> data_file_id(const FILINFO& info)
{
    if (info.fattrib & AM_DIR)
        return std::nullopt;
    const char* name = info.fname;
    unsigned id = 0;
    size_t digits = 0;
    for (; digits < 4 && std::isdigit(static_cast<unsigned char>(name[digits])); ++digits)
        id = id * 10 + unsigned(name[digits] - '0');
    if (digits == 0 || digits > 3 || (digits > 1 && name[0] == '0') || id > last_file_id ||
        strcasecmp(name + digits, ".BIN") != 0)
        return std::nullopt;
    return uint8_t(id);
}

bool scan_stored_files()
{
    app_regs.stored_files.fill(0);
    // Listing does not modify files, but FatFs is not safe to share with core 1.
    const SdAccess access(false);
    if (!access)
        return false;
    DIR directory{};
    FRESULT result = f_opendir(&directory, upload_directory);
    if (missing(result))
        return true;
    if (!check_fatfs(result, "open directory", upload_directory))
        return false;

    FILINFO info{};
    while ((result = f_readdir(&directory, &info)) == FR_OK && info.fname[0] != '\0')
    {
        if (const auto id = data_file_id(info))
            app_regs.stored_files[*id / 8] |= uint8_t(1u << (*id % 8));
    }
    const bool closed = check_fatfs(f_closedir(&directory), "close directory", upload_directory);
    if (!check_fatfs(result, "read directory", upload_directory) || !closed)
    {
        // Do not report a partial listing as complete.
        app_regs.stored_files.fill(0);
        return false;
    }
    return true;
}

bool refresh_hash(uint8_t id)
{
    if (!close_storage_file("after previous error"))
        return false;
    // Ignore any orphaned digest for a missing data file. A missing file or
    // digest is still a valid selection for a new upload.
    const FilePaths paths(id);
    FILINFO info{};
    FRESULT result = f_stat(paths.data, &info);
    if (missing(result))
        return true;
    if (!check_fatfs(result, "stat", paths.data) || (info.fattrib & AM_DIR))
        return false;

    result = f_open(&storage_file, paths.hash, FA_READ);
    if (missing(result))
        return true;
    if (!check_fatfs(result, "open", paths.hash))
        return false;
    storage_file_open = true;
    if (f_size(&storage_file) != app_regs.file_hash.size())
    {
        std::printf("SD hash has invalid size: %s\n", paths.hash);
        return close_storage_file(paths.hash);
    }

    UINT bytes_read = 0;
    result = f_read(&storage_file, app_regs.file_hash.data(),
                    app_regs.file_hash.size(), &bytes_read);
    if (result == FR_OK && bytes_read != app_regs.file_hash.size())
        std::printf("SD hash read was short: %s (%u bytes)\n", paths.hash, bytes_read);
    const bool closed = close_storage_file(paths.hash);
    if (!check_fatfs(result, "read", paths.hash) || !closed ||
        bytes_read != app_regs.file_hash.size())
    {
        clear_hash();
        return false;
    }
    hash_valid = true;
    return true;
}

// Streams one parsed Harp frame to the sector writer and verifies the wire CRC.
// The CRC covers the header and payload; the writer hashes only file bytes.
class UploadRequest
{
public:
    explicit UploadRequest(extended_msg_t& msg) : msg_(msg), remaining_(msg.payload_length() + 4)
    {
        const auto* header = reinterpret_cast<const uint8_t*>(&msg.header);
        crc_.add(header, header + sizeof(msg.header));
    }

    bool valid() const
    {
        const reg_type_t type = msg_.header.payload_type;
        return msg_.header.port == 255 && (type == reg_type_t::U8 || type == reg_type_t::Blob) &&
               msg_.payload_length() <= WAVEFORM_MAX_BYTES;
    }

    bool receive()
    {
        // Reserve the last four bytes for the trailer, not the file.
        while (remaining_ > 4)
        {
            const auto buffer = sd_writer.space();
            size_t copied = 0;
            if (!read(buffer.first(std::min<size_t>(buffer.size(), remaining_ - 4)), copied))
                return false;
            crc_.add(buffer.data(), buffer.data() + copied);
            if (!sd_writer.commit(copied))
                return false;
        }

        std::array<uint8_t, 4> trailer{};
        while (remaining_ != 0)
        {
            size_t copied = 0;
            if (!read(std::span(trailer).last(remaining_), copied))
                return false;
        }
        uint32_t received_crc = 0;
        for (size_t i = 0; i < trailer.size(); ++i)
            received_crc |= uint32_t(trailer[i]) << (8 * i);
        return received_crc == crc();
    }

    void drain()
    {
        // Discard only the unread part of this frame. Stop if the sender stalls.
        std::array<uint8_t, 64> discard;
        while (remaining_ != 0)
        {
            size_t copied = 0;
            if (!read(std::span(discard).first(std::min<size_t>(discard.size(), remaining_)), copied))
                return;
        }
    }

    uint32_t crc() const {return crc_.value();}

private:
    bool read(std::span<uint8_t> dest, size_t& copied)
    {
        if (!HarpCore::copy_ext_chunk(dest.data(), dest.size(), &copied))
            return false;
        // These bytes are off the wire even if committing them to SD fails.
        remaining_ -= copied;
        return true;
    }

    // Harp core owns the parsed header for the duration of the handler call.
    extended_msg_t& msg_;
    // Unread bytes after the header, including the CRC trailer.
    uint32_t remaining_;
    // Quac's CRC accumulator excludes the trailer. The core's CRC state is private.
    etl::crc32 crc_;
};

bool save_digest(const FilePaths& paths, const sha256_result_t& digest)
{
    if (!open_storage_file(paths.hash, FA_WRITE | FA_CREATE_NEW))
        return false;
    UINT written = 0;
    const FRESULT result = f_write(&storage_file, digest.bytes, sizeof(digest.bytes), &written);
    if (result == FR_OK && written != sizeof(digest.bytes))
        std::printf("SD hash write was short: %s (%u bytes)\n", paths.hash, written);
    const bool closed = close_storage_file(paths.hash);
    if (!check_fatfs(result, "write", paths.hash) || !closed || written != sizeof(digest.bytes))
        return false;
    // Publish only after FatFs has flushed and closed the digest file.
    std::copy_n(digest.bytes, app_regs.file_hash.size(), app_regs.file_hash.begin());
    hash_valid = true;
    return true;
}

bool store_upload(UploadRequest& request)
{
    const SdAccess access(true);
    if (!access || !close_storage_file("after previous error"))
        return false;
    // Declare after SdAccess so playback is restored before unlocking.
    PlaybackFiles players;
    if (!players.close())
        return false;

    // Invalidate the old digest before truncating the data file. Full sectors
    // are written during receive(); CRC verification gates the tail and digest.
    clear_hash();
    const FilePaths paths(app_regs.select_file);
    const FRESULT directory_result = f_mkdir(upload_directory);
    const bool directory_ready = directory_result == FR_EXIST ||
                                 check_fatfs(directory_result, "mkdir", upload_directory);

    sha256_result_t digest;
    if (directory_ready && remove_file(paths.hash) &&
        open_storage_file(paths.data, FA_WRITE | FA_CREATE_ALWAYS) &&
        sd_writer.begin(storage_file) && request.receive() && sd_writer.finish(digest) &&
        close_storage_file(paths.data) && save_digest(paths, digest))
        return true;

    // Replacement is in-place: release SHA/DMA and try to remove both files
    // instead of leaving a partial upload or trying to restore the prior file.
    sd_writer.abort();
    request.drain();
    close_storage_file("during upload cleanup");
    remove_file(paths.hash);
    remove_file(paths.data);
    return false;
}

bool delete_managed_files()
{
    const SdAccess access(true);
    if (!access || !close_storage_file("after previous error"))
        return false;
    reset_sd_upload();
    PlaybackFiles players;
    if (!players.close())
        return false;

    FILINFO directory{};
    const FRESULT result = f_stat(upload_directory, &directory);
    if (missing(result))
        return true;
    if (!check_fatfs(result, "stat", upload_directory) || !(directory.fattrib & AM_DIR))
        return false;

    // Try every managed path even if some deletions fail; report any failure.
    bool ok = true;
    for (unsigned id = 0; id <= last_file_id; ++id)
    {
        const FilePaths paths(id);
        if (!remove_file(paths.hash))
            ok = false;
        if (!remove_file(paths.data))
            ok = false;
    }
    return ok;
}

bool delete_stored_file(uint8_t id)
{
    // Only SD-backed playback must be idle; other players do not use the card.
    const SdAccess access(false);
    if (!access || !close_storage_file("after previous error"))
        return false;
    PlaybackFiles players;
    if (!players.close())
        return false;

    // The selected ID stays selected for upload, but its cached digest is stale.
    if (id == app_regs.select_file)
        clear_hash();
    // Remove the digest first, as uploads do, and try both even if one fails.
    const FilePaths paths(id);
    const bool hash_removed = remove_file(paths.hash);
    const bool data_removed = remove_file(paths.data);
    return hash_removed && data_removed;
}

bool valid_command(msg_t& msg)
{
    return msg.header.payload_type == reg_type_t::U8 && msg.payload_length() == 1;
}

void reply_to_command(msg_t& msg, bool ok)
{
    if (HarpCore::is_muted())
        return;
    if (ok)
        HarpCore::send_harp_reply(WRITE, msg.header.address);
    else
        HarpCore::write_reg_error(msg);
}

} // namespace

bool file_settings_playable(const FileSettings& settings)
{
    // The sender must include the terminator; the register is not cleared first.
    if (std::memchr(settings.path, '\0', sizeof(settings.path)) == nullptr)
        return false;
    // A lookup is brief, so other channels may keep playing; just exclude
    // core-1 FatFs reads while it runs.
    FILINFO info{};
    mutex_enter_blocking(&sd_playback_mutex);
    const FRESULT result = f_stat(settings.path, &info);
    mutex_exit(&sd_playback_mutex);
    return result == FR_OK && !(info.fattrib & AM_DIR) &&
           FilePlayer<T, READ_BUF_SIZE>::playable_size(info.fsize);
}

void reset_sd_upload()
{
    // Clear session state only; files and digests on the card are not modified.
    upload_armed = false;
    app_regs.select_file = 0;
    clear_hash();
}

void write_select_file(msg_t& msg)
{
    // A failed selection must not leave the previous ID armed.
    reset_sd_upload();
    bool ok = false;
    if (valid_command(msg))
    {
        const SdAccess access(false);
        const uint8_t id = *static_cast<const uint8_t*>(msg.payload);
        if (access && refresh_hash(id))
        {
            app_regs.select_file = id;
            upload_armed = true;
            ok = true;
        }
    }
    reply_to_command(msg, ok);
}

void read_file_hash(uint8_t address)
{
    if (HarpCore::is_muted())
        return;
    if (hash_valid)
        HarpCore::read_reg_generic(address);
    else
        HarpCore::read_reg_error(address);
}

void write_delete_all_files(msg_t& msg)
{
    constexpr uint8_t delete_command = 1;
    const bool ok = valid_command(msg) &&
                    *static_cast<const uint8_t*>(msg.payload) == delete_command &&
                    delete_managed_files();
    if (ok)
        app_regs.delete_all_files = delete_command;
    reply_to_command(msg, ok);
}

void read_stored_files(uint8_t address)
{
    if (HarpCore::is_muted())
        return;
    // Rescan on every read so the bitmap matches the card, not a cached view.
    if (scan_stored_files())
        HarpCore::read_reg_generic(address);
    else
        HarpCore::read_reg_error(address);
}

void write_delete_file(msg_t& msg)
{
    bool ok = false;
    if (valid_command(msg))
    {
        const uint8_t id = *static_cast<const uint8_t*>(msg.payload);
        ok = delete_stored_file(id);
        if (ok)
            app_regs.delete_file = id;
    }
    reply_to_command(msg, ok);
}

void write_upload_file_data(extended_msg_t& msg)
{
    UploadRequest request(msg);
    // Require a fresh SelectFile after any attempt that reaches this handler.
    const bool armed = std::exchange(upload_armed, false);
    const bool ok = armed && request.valid() && store_upload(request);
    if (!ok)
        request.drain();
    if (!HarpCore::is_muted())
    {
        // Echo the request CRC on success, never the file's SHA-256 digest.
        const uint32_t crc = ok ? request.crc() : 0;
        HarpCore::send_harp_reply(ok ? WRITE : WRITE_ERROR, msg.header.address,
                                 &crc, sizeof(crc), reg_type_t::U32);
    }
}

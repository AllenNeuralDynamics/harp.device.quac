#ifndef FILE_PLAYER_H
#define FILE_PLAYER_H
#include <cstring>
#include "ff.h"
#include "source_player.h"
#include "waveform_settings.h"

/**
 * \brief class for reading a file into a buffer
 */
template <typename T, size_t BUF_SIZE>
class FilePlayer: public SourcePlayer<T, BUF_SIZE>
{
public:
    FilePlayer()
    : SourcePlayer<T, BUF_SIZE>{}, filptr_{nullptr}, settings_{}
    {
        this->settings_ptr_ = &settings_;
    }

/**
 * \brief Put the FilePlayer in a state where it is ready to be triggered
 * immediately.
 */
    void setup() override
    {
        // After SD maintenance the path may be missing or contain incomplete
        // samples. Do not prefetch or arm playback unless it can produce samples.
        if (open_file() && playable_size(f_size(&fil_)))
            SourcePlayer<T, BUF_SIZE>::setup();
        else
            SourcePlayer<T, BUF_SIZE>::reset();
    }

/**
 * \brief true if a file of this size holds one or more whole samples.
 */
    static constexpr bool playable_size(FSIZE_t num_bytes)
    {return num_bytes >= sizeof(T) && num_bytes % sizeof(T) == 0;}

/**
 * \brief
 */
    bool apply_settings(FileSettings& settings)
    {
        /// FIXME: use FileSettings, not WaveformSettings to get file name.
        if ((this->buf_ptr_ == nullptr) || this->is_busy())
            return false;
        settings_ = settings; // copy settings so rewind_source() works.
        return apply_settings((WaveformSettings&)settings); // upcast.
    }

/**
 * \brief apply base waveform settings. Update current FileSettings to match.
 */
    bool apply_settings(WaveformSettings& settings) override
    {
        // Copy all WaveformSettings-related settings from
        // WaveformSettings parameter into our FileSettings member;
        static_cast<WaveformSettings&>(settings_) = settings;
        // Call parent to trigger the underlying reset().
        if (!SourcePlayer<T, BUF_SIZE>::apply_settings(settings)) // will reset()
            return false;
        // if the file is open, reopen it to refresh the update loop with
        // the new settings.
        if (file_is_open())
            return open_file(settings_.path);
        // A duration longer than the file needs no check: reaching the end of
        // the file ends the cycle early (see source_finished()).
        return true;
    }

/**
* \brief return a read-only reference to the current settings
*/
    const WaveformSettings& get_settings() const
    {return settings_;}

/**
 *  \brief open the previously specified file or a new one with the current
 *  settings. Arm the buffer (if specified).
 *  Idempotent.
 */
    inline bool open_file(const char* filepath = nullptr)
    {
        if (!filepath)
            filepath = settings_.path;
        if (file_is_open() && close_file() != FR_OK)
            return false;
        // Reopening the configured path already points into settings_.
        if (filepath != settings_.path)
            strcpy(settings_.path, filepath);
        // f_open will fail if FileSettings were never specified and
        // filename is not passed in or filename is not found on SD card.
        if (f_open(&fil_, filepath, FA_READ) != FR_OK)
        {return false;}
        filptr_ = &fil_;
        return true;
    }

/**
*  \brief close any previously opened file.
*/
    inline FRESULT close_file()
    {
        if (filptr_ != nullptr)
        {
            // Keep the handle on failure so SD maintenance cannot treat the
            // file as unlocked and proceed with replacement or deletion.
            const FRESULT result = f_close(&fil_);
            if (result != FR_OK)
                return result;
        }
        filptr_ = nullptr; // clear ptr to indicate closed file.
        this->reset(); // release armed or busy state conditions.
        return FR_OK;
    }

/**
 * \brief true if this class currently has any file open.
 */
    inline bool file_is_open()
    {return filptr_ != nullptr;}

/**
 * \brief release claimed resources.
 */
    void cleanup() override
    {
        SourcePlayer<T, BUF_SIZE>::cleanup();
        if (file_is_open())
            close_file();
    }

protected:
/**
 * \brief rewind file so it's ready to be played again from the beginning.
 */
    inline void rewind_source()
    {
        if (file_is_open())
            f_rewind(&fil_);
    }

/**
 * \brief transfer bytes from file to the address specified in \p dest.
 */
    inline void transfer_source_chunk(T* dest, size_t num_bytes,
                               size_t& bytes_transferred)
    {
        if (f_read(&fil_, dest, num_bytes, &bytes_transferred) != FR_OK)
        {
            // E.g. the card was removed. Stop this channel, not the device.
            bytes_transferred = 0;
            this->handle_source_error();
        }
    }

/**
 * \brief true if the file has been fully read to the end.
 */
    inline bool source_finished()
    {return f_eof(&fil_);}

private:
    FIL fil_;
    FIL* filptr_; // pointer to fil_ to track if file is open.
    FileSettings settings_;
};
#endif // FILE_PLAYER_H

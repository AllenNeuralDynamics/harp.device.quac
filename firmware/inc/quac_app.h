#ifndef QUAC_H
#define QUAC_H
#include <utility>
#include <array>
#include <cstdint>
#include <cstring> // for memcpy
#include "pico/util/queue.h"
#include "pico/multicore.h"
#include "hardware/timer.h"
#include "config.h"
#include "core1_file_player.h"
#include "harp_core.h"
#include "harp_c_app.h"
#include "harp_message.h"
#include "reg_spec.h"
#include "dma_double_buffer.h"
#include "file_player.h"
#include "sine_wave_player.h"
#include "trapezoid_player.h"
#include "multi_transfer_manager.h"
#include "waveform_settings.h"
#include "pio_ltc264x.h"

using enum reg_type_t;

extern std::array<PIO_LTC264x, NUM_CHANNELS> dacs;
extern queue_t ext_trigger_event_queue;
extern queue_t scheduler_error_event_queue;

extern std::array<TimerPacedDMADoubleBuffer<T, READ_BUF_SIZE>, NUM_CHANNELS> bufs;
extern std::array<DMADoubleBuffer<T, READ_BUF_SIZE>*, NUM_CHANNELS> buf_ptrs;
extern std::array<FilePlayer<T, READ_BUF_SIZE>, NUM_CHANNELS> file_players;
extern std::array<SinePlayer<T, READ_BUF_SIZE>, NUM_CHANNELS> sine_players;
extern std::array<TrapezoidPlayer<T, READ_BUF_SIZE>, NUM_CHANNELS> trapezoid_players;
extern MultiTransferManager<T, READ_BUF_SIZE, NUM_CHANNELS> transfer_manager;
extern RegSpec app_reg_specs[];

extern const size_t APP_REG_COUNT;
inline constexpr size_t DAC_START_ADDRESS = HarpCore::APP_REG_START_ADDRESS + 11;
inline constexpr size_t DAC_FINISHED_ADDRESS = HarpCore::APP_REG_START_ADDRESS + 14;
inline constexpr size_t DAC_SCHEDULER_ERROR_ADDRESS = HarpCore::APP_REG_START_ADDRESS + 15;

enum player_t: uint8_t
{
    file = 0,
    sine = 1,
    trapezoid = 2
};

enum class DIPinMode: uint8_t
{
    INPUT = 0,
    EXTERNAL_TRIGGER = 1,
    BLANKING = 2
};

enum class DOPinMode: uint8_t
{
    OUTPUT = 0,
    TRACKING = 1
};

struct ext_trigger_event_t
{
    uint32_t channel_start_mask;
    uint64_t timestamp;
};

struct scheduler_error_event_t
{
    uint32_t channel_mask;
    uint64_t timestamp;
};

#pragma pack(push, 1)
struct app_regs_t
{
    // Digital Output
    uint8_t digital_output_port_state;
    uint8_t digital_output_port_set;
    uint8_t digital_output_port_clear;

    // Triggers.
    uint8_t di_port_state;
    uint8_t di_port_invert;

    float analog_output_port_state[NUM_CHANNELS];
    float& analog_output_channel_0  = analog_output_port_state[0];
    float& analog_output_channel_1  = analog_output_port_state[1];
    float& analog_output_channel_2  = analog_output_port_state[2];
    float& analog_output_channel_3  = analog_output_port_state[3];

    // DAC state masks.
    uint8_t dac_ready;
    uint8_t dac_start;
    uint8_t dac_pause; // 1-bit: pause active channel, 0-bit: unpause paused channel
    uint8_t dac_abort;
    uint8_t dac_finished;
    uint8_t dac_scheduler_error; // AO channels that could not produce samples in time.

    // DAC DI Pin Modes
    uint8_t di_pin_modes[NUM_CHANNELS];
    uint8_t& di0_pin_mode = di_pin_modes[0];
    uint8_t& di1_pin_mode = di_pin_modes[1];
    uint8_t& di2_pin_mode = di_pin_modes[2];
    uint8_t& di3_pin_mode = di_pin_modes[3];

    // DI0-3 pin mapping to one or more analog output channels.
    // i.e: Which analog outputs are assigned to digital inputs 0-3.
    uint8_t ao_channels_assigned_to_di[NUM_CHANNELS];
    uint8_t& ao_channels_assigned_to_di0 = ao_channels_assigned_to_di[0];
    uint8_t& ao_channels_assigned_to_di1 = ao_channels_assigned_to_di[1];
    uint8_t& ao_channels_assigned_to_di2 = ao_channels_assigned_to_di[2];
    uint8_t& ao_channels_assigned_to_di3 = ao_channels_assigned_to_di[3];

    // DAC DO Pin Modes
    uint8_t do_pin_modes[NUM_CHANNELS];
    uint8_t& do0_pin_mode = do_pin_modes[0];
    uint8_t& do1_pin_mode = do_pin_modes[1];
    uint8_t& do2_pin_mode = do_pin_modes[2];
    uint8_t& do3_pin_mode = do_pin_modes[3];

    // DO0-3 pin mapping to one or more analog output channels.
    // i.e: Which analog outputs are assigned to digital inputs 0-3.
    uint8_t ao_channels_assigned_to_do[NUM_CHANNELS];
    uint8_t& ao_channels_assigned_to_do0 = ao_channels_assigned_to_do[0];
    uint8_t& ao_channels_assigned_to_do1 = ao_channels_assigned_to_do[1];
    uint8_t& ao_channels_assigned_to_do2 = ao_channels_assigned_to_do[2];
    uint8_t& ao_channels_assigned_to_do3 = ao_channels_assigned_to_do[3];

    // Which player is active per channel.
    uint8_t active_players[NUM_CHANNELS];

    // Settings for each distinct player.
    FileSettings file_settings[NUM_CHANNELS];
    FunctionSettings sine_settings[NUM_CHANNELS];
    TrapezoidSettings trapezoid_settings[NUM_CHANNELS];
    //TrapezoidSettings (&sawtooth_settings)[NUM_CHANNELS] = trapezoid_settings;
    //TrapezoidSettings (&triangle_settings)[NUM_CHANNELS] = trapezoid_settings;

    uint8_t select_file; // Selected SD file ID, not a DAC channel index.
    std::array<uint8_t, 32> file_hash; // Cached binary digest of the selected file.
    // Bit (id % 8) of byte (id / 8) is set if that file ID is stored.
    std::array<uint8_t, 32> stored_files;
    uint8_t delete_file; // Last file ID deleted, for the command's write echo.
    uint8_t delete_all_files; // Backing byte for the command's write echo.
};
#pragma pack(pop)

extern app_regs_t app_regs;

void read_digital_output_port_state(uint8_t address);
void write_digital_output_port_state(msg_t& msg);

void write_digital_output_port_set(msg_t& msg);

void write_digital_output_port_clear(msg_t& msg);

void read_di_port_state(uint8_t address);

void write_di_port_invert(msg_t& msg);

void read_analog_output_port_state(uint8_t address);
void write_analog_output_port_state(msg_t& msg);

void read_any_analog_output_channel(uint8_t address);
void write_any_analog_output_channel(msg_t& msg);

void read_dac_ready(uint8_t address);

void write_dac_start(msg_t& msg);

void write_dac_pause(msg_t& msg);

void write_dac_abort(msg_t& msg);

void write_any_di_pin_mode(msg_t& msg);

void write_assign_ao_channels_to_di_pin(msg_t& msg);

void write_any_do_pin_mode(msg_t& msg);

void write_assign_ao_channels_to_do_pin(msg_t& msg);

void write_any_channel_active_player(msg_t& msg);

void select_player(size_t channel, player_t player);

// True if the path is null-terminated and names a file with whole U16 samples.
bool file_settings_playable(const FileSettings& settings);



/**
 * \brief handler function to write any settings to a specific player type.
 * \details templated function such that it can be specialized to a specific
 *  player type.
 */
template <typename SETTINGS, SETTINGS* settings_arr, player_t PLAYER_ENUM>
void write_settings(msg_t& msg)
{
    // Convert address to output channel with pointer arithmetic.
    const RegSpec& spec = HarpCore::reg_address_to_spec(msg.header.address);
    size_t i = ((SETTINGS*)spec.base_ptr - settings_arr);
    // Error if we try to change the specified channel while it's busy.
    if (bufs[i].is_transferring())
    {
        if (!HarpCore::is_muted())
            HarpCore::send_harp_reply(WRITE_ERROR, msg.header.address);
        return;
    }
    const SETTINGS old_settings = settings_arr[i];
    HarpCore::copy_msg_payload_to_register(msg);
    // Reject a file path that cannot be played now and keep the old settings.
    if constexpr (PLAYER_ENUM == player_t::file)
    {
        if (!file_settings_playable(settings_arr[i]))
        {
            settings_arr[i] = old_settings;
            if (!HarpCore::is_muted())
                HarpCore::send_harp_reply(WRITE_ERROR, msg.header.address);
            return;
        }
    }
    // Re-setup the player if it is active. (i.e: apply_settings() and setup())
    if (player_t(app_regs.active_players[i]) == PLAYER_ENUM)
        select_player(i, PLAYER_ENUM);
    if (!HarpCore::is_muted())
        HarpCore::send_harp_reply(WRITE, msg.header.address);
}

// These are generated from the above function template
void write_any_file_settings(msg_t& msg);
void write_any_sine_settings(msg_t& msg);
void write_any_trapezoid_settings(msg_t& msg);

// Gates external DAC starts during access without disabling the GPIO interrupt.
extern volatile bool sd_maintenance_active;
void write_select_file(msg_t& msg);
void read_file_hash(uint8_t address);
void write_delete_all_files(msg_t& msg);
void read_stored_files(uint8_t address);
void write_delete_file(msg_t& msg);
// Extended WRITE only; the payload streams to FatFs rather than into app_regs.
void write_upload_file_data(extended_msg_t& msg);
void reset_sd_upload();

bool player_is_ready(size_t channel, player_t player_type);

inline void update_do_tracking_state(uint8_t changed_ao_channels, uint8_t ao_port_state);

void enable_ao_channel_start_to_trigger_isr(uint32_t ao_channel_mask);

void disable_ao_channel_to_trigger_isr(uint32_t channel_mask);

void reset_app();
void update_app();


/// Callbacks

/**
 * \brief ISR that triggers when any AO channel finishes. This fn should handle
 * any behavior outside the scope of MultiTransferManager.
 * \details because this function is called from inside MultiTransferManager's
 * interrupt, this ISR can ignore acknowledging the interrupt.
 */
void handle_end_of_transfer();

/**
 * \brief callback invoked (from core1) when a SourcePlayer misses its deadline
 *  to produce samples. Queues an event for core0 to dispatch.
 * \param player the player that missed its deadline.
 */
void handle_scheduler_error(SourcePlayer<T, READ_BUF_SIZE>* player);

/**
 * \brief
 */
void handle_digital_input();


/**
 * \brief write to registers related to DI pin functionality and ensure settings
 * will be valid.
 */
template <typename DI_SETTING_TYPE>
void write_di_setting(msg_t& msg, DI_SETTING_TYPE* base_address)
{
    using std::to_underlying;
    // Convert address to output channel with pointer arithmetic.
    const RegSpec& spec = HarpCore::reg_address_to_spec(msg.header.address);
    size_t di_index = ((DI_SETTING_TYPE*)spec.base_ptr - base_address);
    // Error if we try to change the DI setting while any of its
    // assigned analog outputs are busy playing.
    for (size_t ao_chan = 0; ao_chan < NUM_CHANNELS; ++ao_chan)
    {
        // Skip checking unassigned analog output channels.
        if (!((app_regs.ao_channels_assigned_to_di[di_index] >> ao_chan) & 1u))
            continue;
        // Check if this analog output channel is busy.
        if (bufs[ao_chan].is_transferring())
        {
            if (!HarpCore::is_muted())
                HarpCore::send_harp_reply(WRITE_ERROR, msg.header.address);
            return;
        }
    }
    // Check if resulting blanking settings are valid.
    // i.e: 2 DI pins cannot blank the same AO pin.
    // i.e: do pairwise combination of all ao blanking masks to make sure any AO
    // channel is being blanked by at most 1 DI pin. (oof.)
    // Save current settings.
    DI_SETTING_TYPE old_setting = base_address[di_index];
    // Temporarily write the settings.
    HarpCore::copy_msg_payload_to_register(msg);
    bool valid_settings = true;
    for (size_t i = 0; i < NUM_DIS; ++i)
    {
        // Only check overlapping BLANKING settings.
        if (app_regs.di_pin_modes[i] != to_underlying(DIPinMode::BLANKING))
            continue;
        for (size_t j = i+1; j < NUM_DIS; ++j)
        {
            if (app_regs.di_pin_modes[j] != to_underlying(DIPinMode::BLANKING))
                continue;
            if (app_regs.ao_channels_assigned_to_di[i] &
                app_regs.ao_channels_assigned_to_di[j])
                valid_settings = false;
        }
    }
    if (!valid_settings)
    {
        // restore settings. Harp error.
        base_address[di_index] = old_setting;
        if (!HarpCore::is_muted())
            HarpCore::send_harp_reply(WRITE_ERROR, msg.header.address);
        return;
    }
    // Write the setting
    HarpCore::write_reg_generic(msg);
}


#endif // QUAC_H

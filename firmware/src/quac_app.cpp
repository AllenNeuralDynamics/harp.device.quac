#include "quac_app.h"
#include "bitmask_gen.h"
#include "config.h"
#include "harp_message.h"
#include "multi_transfer_manager.h"
#include "pio_ltc264x.h"
#include "waveform_settings.h"
#include <hardware/gpio.h>
#include <hardware/regs/intctrl.h>
#include <hardware/timer.h>
#include <pico/platform/sections.h>

using std::to_underlying;

app_regs_t __not_in_flash("app_regs") app_regs;
queue_t __not_in_flash("ext_trigger_event_queue") ext_trigger_event_queue;
queue_t __not_in_flash("scheduler_error_event_queue") scheduler_error_event_queue;

RegSpec app_reg_specs[]
{
    RegSpec::U8(&app_regs.digital_output_port_state,
        read_digital_output_port_state, write_digital_output_port_state),
    RegSpec::U8(&app_regs.digital_output_port_set,
        HarpCore::read_reg_error, write_digital_output_port_set),
    RegSpec::U8(&app_regs.digital_output_port_clear,
        HarpCore::read_reg_error, write_digital_output_port_clear),
    RegSpec::U8(&app_regs.di_port_state,
        read_di_port_state, HarpCore::write_reg_error),
    RegSpec::U8(&app_regs.di_port_invert,
        HarpCore::read_reg_generic, write_di_port_invert),

    RegSpec::FloatArray(&app_regs.analog_output_port_state,
        std::size(app_regs.analog_output_port_state),
        read_analog_output_port_state, write_analog_output_port_state),
    RegSpec::Float(&app_regs.analog_output_channel_0,
        read_any_analog_output_channel, write_any_analog_output_channel),
    RegSpec::Float(&app_regs.analog_output_channel_1,
        read_any_analog_output_channel, write_any_analog_output_channel),
    RegSpec::Float(&app_regs.analog_output_channel_2,
        read_any_analog_output_channel, write_any_analog_output_channel),
    RegSpec::Float(&app_regs.analog_output_channel_3,
        read_any_analog_output_channel, write_any_analog_output_channel),

    RegSpec::U8(&app_regs.dac_ready,
        read_dac_ready, HarpCore::write_reg_error),
    RegSpec::U8(&app_regs.dac_start,
        HarpCore::read_reg_error, write_dac_start),
    RegSpec::U8(&app_regs.dac_pause,
        HarpCore::read_reg_generic, write_dac_pause),
    RegSpec::U8(&app_regs.dac_abort,
        HarpCore::read_reg_error, write_dac_abort),
    RegSpec::U8(&app_regs.dac_finished,
        HarpCore::read_reg_error, HarpCore::write_reg_error),
    RegSpec::U8(&app_regs.dac_scheduler_error,
        HarpCore::read_reg_error, HarpCore::write_reg_error),

    RegSpec::U8(&app_regs.di0_pin_mode,
        HarpCore::read_reg_generic, write_any_di_pin_mode),
    RegSpec::U8(&app_regs.di1_pin_mode,
        HarpCore::read_reg_generic, write_any_di_pin_mode),
    RegSpec::U8(&app_regs.di2_pin_mode,
        HarpCore::read_reg_generic, write_any_di_pin_mode),
    RegSpec::U8(&app_regs.di3_pin_mode,
        HarpCore::read_reg_generic, write_any_di_pin_mode),

    RegSpec::U8(&app_regs.ao_channels_assigned_to_di0,
        HarpCore::read_reg_generic, write_assign_ao_channels_to_di_pin),
    RegSpec::U8(&app_regs.ao_channels_assigned_to_di1,
        HarpCore::read_reg_generic, write_assign_ao_channels_to_di_pin),
    RegSpec::U8(&app_regs.ao_channels_assigned_to_di2,
        HarpCore::read_reg_generic, write_assign_ao_channels_to_di_pin),
    RegSpec::U8(&app_regs.ao_channels_assigned_to_di3,
        HarpCore::read_reg_generic, write_assign_ao_channels_to_di_pin),

    RegSpec::U8(&app_regs.do0_pin_mode,
        HarpCore::read_reg_generic, write_any_do_pin_mode),
    RegSpec::U8(&app_regs.do1_pin_mode,
        HarpCore::read_reg_generic, write_any_do_pin_mode),
    RegSpec::U8(&app_regs.do2_pin_mode,
        HarpCore::read_reg_generic, write_any_do_pin_mode),
    RegSpec::U8(&app_regs.do3_pin_mode,
        HarpCore::read_reg_generic, write_any_do_pin_mode),

    RegSpec::U8(&app_regs.ao_channels_assigned_to_do0,
        HarpCore::read_reg_generic, write_assign_ao_channels_to_do_pin),
    RegSpec::U8(&app_regs.ao_channels_assigned_to_do1,
        HarpCore::read_reg_generic, write_assign_ao_channels_to_do_pin),
    RegSpec::U8(&app_regs.ao_channels_assigned_to_do2,
        HarpCore::read_reg_generic, write_assign_ao_channels_to_do_pin),
    RegSpec::U8(&app_regs.ao_channels_assigned_to_do3,
        HarpCore::read_reg_generic, write_assign_ao_channels_to_do_pin),


    RegSpec::U8(&app_regs.active_players[0],
        HarpCore::read_reg_generic, write_any_channel_active_player),
    RegSpec::U8(&app_regs.active_players[1],
        HarpCore::read_reg_generic, write_any_channel_active_player),
    RegSpec::U8(&app_regs.active_players[2],
        HarpCore::read_reg_generic, write_any_channel_active_player),
    RegSpec::U8(&app_regs.active_players[3],
        HarpCore::read_reg_generic, write_any_channel_active_player),

    RegSpec::U8Array(&app_regs.file_settings[0], sizeof(FileSettings),
        HarpCore::read_reg_generic, write_any_file_settings),
    RegSpec::U8Array(&app_regs.file_settings[1], sizeof(FileSettings),
        HarpCore::read_reg_generic, write_any_file_settings),
    RegSpec::U8Array(&app_regs.file_settings[2], sizeof(FileSettings),
        HarpCore::read_reg_generic, write_any_file_settings),
    RegSpec::U8Array(&app_regs.file_settings[3], sizeof(FileSettings),
        HarpCore::read_reg_generic, write_any_file_settings),

    RegSpec::U8Array(&app_regs.sine_settings[0], sizeof(FunctionSettings),
        HarpCore::read_reg_generic, write_any_sine_settings),
    RegSpec::U8Array(&app_regs.sine_settings[1], sizeof(FunctionSettings),
        HarpCore::read_reg_generic, write_any_sine_settings),
    RegSpec::U8Array(&app_regs.sine_settings[2], sizeof(FunctionSettings),
        HarpCore::read_reg_generic, write_any_sine_settings),
    RegSpec::U8Array(&app_regs.sine_settings[3], sizeof(FunctionSettings),
        HarpCore::read_reg_generic, write_any_sine_settings),

    RegSpec::U8Array(&app_regs.trapezoid_settings[0], sizeof(TrapezoidSettings),
        HarpCore::read_reg_generic, write_any_trapezoid_settings),
    RegSpec::U8Array(&app_regs.trapezoid_settings[1], sizeof(TrapezoidSettings),
        HarpCore::read_reg_generic, write_any_trapezoid_settings),
    RegSpec::U8Array(&app_regs.trapezoid_settings[2], sizeof(TrapezoidSettings),
        HarpCore::read_reg_generic, write_any_trapezoid_settings),
    RegSpec::U8Array(&app_regs.trapezoid_settings[3], sizeof(TrapezoidSettings),
        HarpCore::read_reg_generic, write_any_trapezoid_settings),

    // Append SD operations so the existing register addresses do not move.
    RegSpec::U8(&app_regs.select_file,
        HarpCore::read_reg_error, write_select_file),
    RegSpec::U8Array(app_regs.file_hash.data(), app_regs.file_hash.size(),
        read_file_hash, HarpCore::write_reg_error),
    RegSpec::U8Array(app_regs.stored_files.data(), app_regs.stored_files.size(),
        read_stored_files, HarpCore::write_reg_error),
    // Blob selects the core's extended dispatcher; the handler checks the wire type.
    RegSpec::Blob(nullptr, WAVEFORM_MAX_BYTES,
        HarpCore::read_reg_error, write_upload_file_data),
    RegSpec::U8(&app_regs.delete_file,
        HarpCore::read_reg_error, write_delete_file),
    RegSpec::U8(&app_regs.delete_all_files,
        HarpCore::read_reg_error, write_delete_all_files),
};

const size_t APP_REG_COUNT = std::size(app_reg_specs);

void read_digital_output_port_state(uint8_t address)
{
    app_regs.digital_output_port_state =
        uint8_t((DO_PORT_MASK & gpio_get_all64()) >> DO_PORT_BASE);
    HarpCore::read_reg_generic(address);
}


void write_digital_output_port_state(msg_t& msg)
{
    HarpCore::copy_msg_payload_to_register(msg);
    uint64_t digital_output_state_mask =
        uint64_t(app_regs.digital_output_port_state) << DO_PORT_BASE;
    gpio_put_masked64(DO_PORT_MASK, digital_output_state_mask);
    if (!HarpCore::is_muted())
        HarpCore::send_harp_reply(WRITE, msg.header.address);
}


void write_digital_output_port_set(msg_t& msg)
{
    HarpCore::copy_msg_payload_to_register(msg);
    uint64_t digital_output_set_mask =
        uint64_t(app_regs.digital_output_port_set) << DO_PORT_BASE;
    gpio_put_masked64(digital_output_set_mask, digital_output_set_mask);
    if (!HarpCore::is_muted())
        HarpCore::send_harp_reply(WRITE, msg.header.address);
}


void write_digital_output_port_clear(msg_t& msg)
{
    HarpCore::copy_msg_payload_to_register(msg);
    uint64_t digital_output_clr_mask = uint64_t(app_regs.digital_output_port_clear) << DO_PORT_BASE;
    gpio_put_masked64(digital_output_clr_mask, 0);
    if (!HarpCore::is_muted())
        HarpCore::send_harp_reply(WRITE, msg.header.address);
}


void read_di_port_state(uint8_t address)
{
    app_regs.di_port_state =
        uint8_t((DI_PORT_MASK & gpio_get_all64()) >> DI_PORT_BASE);
    HarpCore::read_reg_generic(address);
}


void write_di_port_invert(msg_t& msg)
{
    HarpCore::copy_msg_payload_to_register(msg);
    for (size_t i = 0; i < NUM_DIS; ++i)
    {
        gpio_override override_setting = (app_regs.di_port_invert & (1u << i))?
            GPIO_OVERRIDE_INVERT:
            GPIO_OVERRIDE_NORMAL;
        gpio_set_inover(DI_PORT_BASE + i, override_setting);
    }
    if (!HarpCore::is_muted())
        HarpCore::send_harp_reply(WRITE, msg.header.address);
}


void read_analog_output_port_state(uint8_t address)
{
    if (HarpCore::is_muted())
        return;
    // Ensure no channels are busy.
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
    {
        if (bufs[i].is_transferring())
        {
            HarpCore::send_harp_reply(READ_ERROR, address);
            return;
        }
    }
    // Update register contents.
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
    {
        app_regs.analog_output_port_state[i] =
            FunctionSettings::volts_16bit_to_float(dacs[i].get_last_value());
    }
    HarpCore::send_harp_reply(READ, address);
}


void write_analog_output_port_state(msg_t& msg)
{
    const float& MIN_VOLTS = FunctionSettings::MIN_VOLTS;
    const float& MAX_VOLTS = FunctionSettings::MAX_VOLTS;
    // Ensure no channels are busy.
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
    {
        if (bufs[i].is_transferring())
        {
            HarpCore::send_harp_reply(WRITE_ERROR, msg.header.address);
            return;
        }
    }
    // Limits check:
    float old_outputs[NUM_CHANNELS];
    memcpy(old_outputs, app_regs.analog_output_port_state, sizeof(old_outputs));
    HarpCore::copy_msg_payload_to_register(msg);
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
    {
        float& value = app_regs.analog_output_port_state[i];
        if (value < MIN_VOLTS || value > MAX_VOLTS)
        {
            // Restore old value.
            memcpy(app_regs.analog_output_port_state, old_outputs, sizeof(old_outputs));
            HarpCore::send_harp_reply(WRITE_ERROR, msg.header.address);
            return;
        }
    }
    // Apply the write.
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
    {
        float& volts = app_regs.analog_output_port_state[i];
        uint16_t volts_16bit = FunctionSettings::volts_float_to_16bit(volts);
        dacs[i].write_value(volts_16bit);
    }
    if (!HarpCore::is_muted())
        HarpCore::send_harp_reply(WRITE, msg.header.address);
}


void read_any_analog_output_channel(uint8_t address)
{
    if (HarpCore::is_muted())
        return;
    // Convert address to output channel with pointer arithmetic.
    const RegSpec& specs = HarpCore::reg_address_to_spec(address);
    size_t channel = ((float*)specs.base_ptr - app_regs.analog_output_port_state);
    if (bufs[channel].is_transferring())
    {
        HarpCore::send_harp_reply(READ_ERROR, address);
        return;
    }
    app_regs.analog_output_port_state[channel] =
        FunctionSettings::volts_16bit_to_float(dacs[channel].get_last_value());
    HarpCore::send_harp_reply(READ, address);
}


void write_any_analog_output_channel(msg_t& msg)
{
    const float& MIN_VOLTS = FunctionSettings::MIN_VOLTS;
    const float& MAX_VOLTS = FunctionSettings::MAX_VOLTS;
    // Convert address to output channel with pointer arithmetic.
    const RegSpec& specs = HarpCore::reg_address_to_spec(msg.header.address);
    size_t channel = ((float*)specs.base_ptr - app_regs.analog_output_port_state);
    if (bufs[channel].is_transferring())
    {
        if (!HarpCore::is_muted())
            HarpCore::send_harp_reply(WRITE_ERROR, msg.header.address);
        return;
    }
    // Limits Check
    float old_value = app_regs.analog_output_port_state[channel];
    HarpCore::copy_msg_payload_to_register(msg);
    float& volts = app_regs.analog_output_port_state[channel];
    if (volts < MIN_VOLTS || volts > MAX_VOLTS)
    {
        // Restore old value.
        app_regs.analog_output_port_state[channel] = old_value;
        HarpCore::send_harp_reply(WRITE_ERROR, msg.header.address);
        return;
    }
    // FYI: also updates the individual register representation bc it's a ref.
    uint16_t volts_16bit = FunctionSettings::volts_float_to_16bit(volts);
    dacs[channel].write_value(volts_16bit);
    if (!HarpCore::is_muted())
        HarpCore::send_harp_reply(WRITE, msg.header.address);
}


void read_dac_ready(uint8_t address)
{
    // Aggregate is_ready commands for active channels.
    uint32_t dac_ready = 0;
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
    {
        player_t active_player = player_t(app_regs.active_players[i]);
        if (player_is_ready(i, active_player))
            dac_ready |= (1u << i);
        else
            dac_ready &= ~(1u << i);
    }
    app_regs.dac_ready = static_cast<uint8_t>(dac_ready);
    HarpCore::read_reg_generic(address);
}


void write_dac_start(msg_t& msg)
{
    // TODO: handle paused logic.
    // Ensure specified channels are ready.
    uint32_t started_dacs = app_regs.dac_start; // Save old setting.
    HarpCore::copy_msg_payload_to_register(msg); // update dac_start
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
    {
        bool error = false;
        if (!((app_regs.dac_start >> i) & 1u)) // Skip untriggered channels.
            continue;
        // Error if the player has already been started but hasn't finished.
        if ((started_dacs >> i) & 1u)
            error = true;
        // Error if any specified channel is not ready.
        if (!player_is_ready(i, player_t(app_regs.active_players[i])))
            error = true;
        if (error)
        {
            if (!HarpCore::is_muted())
                HarpCore::send_harp_reply(WRITE_ERROR, msg.header.address);
            // Restore original register value.
            app_regs.dac_start = started_dacs;
            return;
        }
    }
    // Apply any BLANKING settings such that AO channel outputs starts in a state
    // consistent with the associated BLANKING pin state.
    uint32_t di_port_state = (gpio_get_all64() & DI_PORT_MASK) >> DI_PORT_BASE;
    uint32_t ao_blanking_mask = 0;
    uint32_t ao_blanking_state = 0;
    // Identify any AO channels also controlled by a blanking setting and apply
    // the blanking state before starting the AO channel.
    for (size_t i = 0; i < NUM_DIS; ++i)
    {
        if (app_regs.di_pin_modes[i] != to_underlying(DIPinMode::BLANKING))
            continue;
        // Only apply blanking settings to AO channels triggered.
        if (!(app_regs.ao_channels_assigned_to_di[i] & app_regs.dac_start))
            continue;
        ao_blanking_mask |= (app_regs.ao_channels_assigned_to_di[i] &
                             app_regs.dac_start);
        // Apply pin setting. Assume BLANKING settings are valid.
        // i.e: only max-1 DI pin can drive the state of this AO channel.
        if ((di_port_state >> i) & 1u)  // If DI pin is HIGH
            ao_blanking_state |= app_regs.ao_channels_assigned_to_di[i];
        else
            ao_blanking_state &= ~app_regs.ao_channels_assigned_to_di[i];
    }
    // Apply BLANKING settings first so we don't "chirp" any externally
    // triggered output.
    if (ao_blanking_mask)
        transfer_manager.mute_outputs(ao_blanking_mask, ao_blanking_state);
    // Start the channel.
    uint32_t newly_started_mask = uint32_t(app_regs.dac_start) & ~started_dacs;
    enable_ao_channel_start_to_trigger_isr(newly_started_mask);
    transfer_manager.start(uint32_t(app_regs.dac_start)); // Can start from core0.
    if (!HarpCore::is_muted())
        HarpCore::send_harp_reply(WRITE, msg.header.address);
}


void write_dac_pause(msg_t& msg)
{
    // TODO: implement this.
}


void write_dac_abort(msg_t& msg)
{
    HarpCore::copy_msg_payload_to_register(msg); // update dac_start
    transfer_manager.abort(app_regs.dac_abort);
    // Update DacStart Register state to reflect aborted state.
    app_regs.dac_start &= ~app_regs.dac_abort;
    // Cancel any not-yet-observed DO Tracking arm for aborted channels so a
    // stale one-shot CS interrupt can't mis-fire a DO update later.
    disable_ao_channel_to_trigger_isr(app_regs.dac_abort);
    if (!HarpCore::is_muted())
        HarpCore::send_harp_reply(WRITE, msg.header.address);
}


void write_any_di_pin_mode(msg_t &msg)
{write_di_setting<uint8_t>(msg, app_regs.di_pin_modes);}


void write_assign_ao_channels_to_di_pin(msg_t& msg)
{write_di_setting<uint8_t>(msg, app_regs.ao_channels_assigned_to_di);}


void write_any_do_pin_mode(msg_t &msg)
{
    // Deduce DO index with pointer arithmetic.
    const RegSpec& specs = HarpCore::reg_address_to_spec(msg.header.address);
    size_t do_pin = ((uint8_t*)specs.base_ptr - app_regs.do_pin_modes);
    uint8_t old_do_pin_mode = app_regs.do_pin_modes[do_pin];
    HarpCore::copy_msg_payload_to_register(msg);
    // Enum Bounds check.
    if (app_regs.do_pin_modes[do_pin] > to_underlying(DOPinMode::TRACKING))
    {
        app_regs.do_pin_modes[do_pin] = old_do_pin_mode;
        HarpCore::send_harp_reply(WRITE_ERROR, msg.header.address);
        return;
    }
    HarpCore::write_reg_generic(msg);
}


void write_assign_ao_channels_to_do_pin(msg_t &msg)
{
    // Deduce DO index with pointer arithmetic.
    const RegSpec& spec = HarpCore::reg_address_to_spec(msg.header.address);
    size_t do_index = ((uint8_t*)spec.base_ptr - app_regs.ao_channels_assigned_to_do);
    // Error if we try to change the DO setting while any of its
    // assigned analog outputs are busy playing.
    for (size_t ao_chan = 0; ao_chan < NUM_CHANNELS; ++ao_chan)
    {
        // Skip checking unassigned analog output channels.
        if (!((app_regs.ao_channels_assigned_to_di[do_index] >> ao_chan) & 1u))
            continue;
        // Check if this analog output channel is busy.
        if (bufs[ao_chan].is_transferring())
        {
            if (!HarpCore::is_muted())
                HarpCore::send_harp_reply(WRITE_ERROR, msg.header.address);
            return;
        }
    }
    HarpCore::write_reg_generic(msg);
}


void write_any_channel_active_player(msg_t &msg)
{
    // Convert address to output channel with pointer arithmetic.
    const RegSpec& spec = HarpCore::reg_address_to_spec(msg.header.address);
    size_t i = ((uint8_t*)spec.base_ptr - app_regs.active_players);
    // Error if we try to change the specified channel while it's busy.
    if (bufs[i].is_transferring())
    {
        if (!HarpCore::is_muted())
            HarpCore::send_harp_reply(WRITE_ERROR, msg.header.address);
        return;
    }
    // Error if active player enum does not exist.
    uint8_t active_player_old = app_regs.active_players[i];
    HarpCore::copy_msg_payload_to_register(msg);
    if (app_regs.active_players[i] > size_t(player_t::trapezoid))
    {
        app_regs.active_players[i] = active_player_old; // Restore old value.
        if (!HarpCore::is_muted())
            HarpCore::send_harp_reply(WRITE_ERROR, msg.header.address);
        return;
    }
    select_player(i, (player_t)app_regs.active_players[i]); // also updates reg.
    if (!HarpCore::is_muted())
        HarpCore::send_harp_reply(WRITE, msg.header.address);
}

void write_any_file_settings(msg_t& msg)
{write_settings<FileSettings, app_regs.file_settings, player_t::file>(msg);}


void write_any_sine_settings(msg_t& msg)
{write_settings<FunctionSettings, app_regs.sine_settings, player_t::sine>(msg);}


void write_any_trapezoid_settings(msg_t& msg)
{
    write_settings<TrapezoidSettings, app_regs.trapezoid_settings,
                   player_t::trapezoid>(msg);
}


void update_app()
{
    // FYI: external triggers are handled via interrupts on this core,
    // But events capturing when they started (or if they errored out)
    // are collected and dispatched over USB in this loop.

    // Send Harp replies for externally-triggered events.
    ext_trigger_event_t trigger_event;
    end_of_transfer_event_t transfer_done_event;
    // Dispatch any externally-triggered transfer-started events.
    while (queue_try_remove(&ext_trigger_event_queue, &trigger_event))
    {
        app_regs.dac_start = trigger_event.channel_start_mask;
        if (!HarpCore::is_muted())
            HarpCore::send_harp_reply(EVENT, DAC_START_ADDRESS,
                HarpCore::system_to_harp_us_64(trigger_event.timestamp));
    }
    // Dispatch any transfer-finished events.
    uint8_t finished_transfers = 0;
    while (transfer_manager.get_finished_transfers(&transfer_done_event))
    {
        app_regs.dac_finished = uint8_t(transfer_done_event.finished_channels_mask);
        finished_transfers |= app_regs.dac_finished; // Collect for batch reset.
        if (!HarpCore::is_muted())
            HarpCore::send_harp_reply(EVENT, DAC_FINISHED_ADDRESS,
                HarpCore::system_to_harp_us_64(transfer_done_event.timestamp_us));
        app_regs.dac_finished = 0; // Clear it since it's event-only.
    }
    // Dispatch any scheduler error events.
    // Players that missed a deadline have already aborted their transfer.
    scheduler_error_event_t scheduler_error_event;
    uint8_t errored_transfers = 0;
    while (queue_try_remove(&scheduler_error_event_queue, &scheduler_error_event))
    {
        app_regs.dac_scheduler_error = uint8_t(scheduler_error_event.channel_mask);
        errored_transfers |= app_regs.dac_scheduler_error;
        if (!HarpCore::is_muted())
            HarpCore::send_harp_reply(EVENT, DAC_SCHEDULER_ERROR_ADDRESS,
                HarpCore::system_to_harp_us_64(scheduler_error_event.timestamp));
        app_regs.dac_scheduler_error = 0; // Clear it since it's event-only.
    }
    if (errored_transfers)
    {
        // Ensure errored channels are fully stopped and idle.
        transfer_manager.abort(errored_transfers);
        disable_ao_channel_to_trigger_isr(errored_transfers);
        app_regs.dac_start &= ~errored_transfers;
        update_do_tracking_state(errored_transfers, app_regs.dac_start);
    }
    // TODO: mixed inputs.
    // Re-arm any finished (or errored) waveforms.
    // In the future, have SourcePlayer FSM preload waveforms as soon as the
    // last dma transfer from the previous run starts.
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
    {
        // Skip unfinished/untriggered channels.
        if (!(((finished_transfers | errored_transfers) >> i) & 1u))
            continue;
        // Do the reset. (select player is the lazy way.)
        // This also clears any player scheduler error.
        select_player(i, player_t(app_regs.active_players[i]));
    }
    // Clear all started dacs that have finished.
    app_regs.dac_start &= ~finished_transfers;
}


void select_player(size_t channel, player_t player_type)
{
    size_t& i = channel;
    // Collect all players for the corresponding channel.
    SourcePlayer<T, READ_BUF_SIZE>* players[] =
        {&file_players[i], &sine_players[i], &trapezoid_players[i]};
    // Unclaim the shared buffer first.
    for (auto& player: players)
    {
        player->reset();
        player->unclaim_buffer();
    }
    players[player_type]->claim_buffer(&bufs[i]);
    switch (player_type) // Call child class method on specific settings type.
    {
        case file:
            file_players[i].apply_settings(app_regs.file_settings[i]);
            break;
        case sine:
            sine_players[i].apply_settings(app_regs.sine_settings[i]);
            break;
        case trapezoid:
            trapezoid_players[i].apply_settings(app_regs.trapezoid_settings[i]);
            break;
        default:
            break;
    }
    players[player_type]->setup();
    app_regs.active_players[i] = player_type; // Update Harp register.
}


bool player_is_ready(size_t channel, player_t player_type)
{
    switch (player_type)
    {
        case file:
            return file_players[channel].is_ready();
        case sine:
            return sine_players[channel].is_ready();
        case trapezoid:
            return trapezoid_players[channel].is_ready();
    }
    return false;
}

void reset_app()
{
    // Disarm uploads and clear the hash cache without removing saved files.
    reset_sd_upload();
    // Init all digital inputs and outputs.
    for (size_t i = DI_PORT_BASE; i < DI_PORT_BASE + NUM_DIS; ++i)
    {
        gpio_init(i);
        gpio_set_inover(i, GPIO_OVERRIDE_NORMAL); // uninvert all DI pins.
    }
    for (size_t i = DO_PORT_BASE; i < DO_PORT_BASE + NUM_DOS; ++i)
        gpio_init(i);

    // Reset External Triggers to all-inputs.
    gpio_set_dir_masked64(DI_PORT_MASK, 0); // 0-bit: input.

    // Reset Digital Outputs.
    gpio_set_dir_masked64(DO_PORT_MASK, DO_PORT_MASK); // 1-bit: output.
    gpio_put_masked64(DO_PORT_MASK, 0); // Set all outputs LOW.

    // Reset app reg values that are not write-only and are not updated
    // inside their handlers.
    app_regs.dac_pause = 0;
    // Reset Digital Input Pin Function Settings.
    // Default: DI[i] triggers AO[i] in external trigger mode.
    for (size_t i = 0; i < NUM_DIS; ++i)
    {
        app_regs.di_pin_modes[i] = to_underlying(DIPinMode::EXTERNAL_TRIGGER);
        app_regs.ao_channels_assigned_to_di[i] = (1u << i);
    }
    // Reset Digital Output Pin Function Settings
    for (size_t i = 0; i < NUM_DOS; ++i)
    {
        app_regs.do_pin_modes[i] = to_underlying(DOPinMode::OUTPUT);
        app_regs.ao_channels_assigned_to_do[i] = 0;
    }
    // Reset all Player settings to defaults.
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
    {
        app_regs.file_settings[i] = FileSettings();
        strcpy(app_regs.file_settings[i].path, DEFAULT_FILENAMES[i]);
        app_regs.sine_settings[i] = FunctionSettings();
        app_regs.trapezoid_settings[i] = TrapezoidSettings();
    }
    transfer_manager.reset();
    // Drain any stale scheduler errors and attach the handler to all players.
    scheduler_error_event_t stale_scheduler_error_event;
    while (queue_try_remove(&scheduler_error_event_queue,
                            &stale_scheduler_error_event)){}
    for (auto player_ptr: player_ptrs)
        player_ptr->set_scheduler_error_callback(handle_scheduler_error);
    app_regs.dac_scheduler_error = 0;
    // Unmute everything
    transfer_manager.mute_outputs(nwide_mask<uint32_t>(NUM_CHANNELS), 0);
    transfer_manager.enable_end_of_transfer_interrupt(TRANSFER_MANAGER_DMA_IRQ_NUM,
        handle_end_of_transfer);
    // Update Harp register with default value.
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
        app_regs.analog_output_port_state[i] =
            FunctionSettings::volts_16bit_to_float(dacs[i].get_last_value());
    // Select default player (also does a reset).
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
        select_player(i, player_t::sine); // claims buffer & applies settings.
    // Hold the mutex while resetting core1 so it cannot be stopped while owning it.
    mutex_enter_blocking(&sd_playback_mutex);
    multicore_reset_core1();
    mutex_exit(&sd_playback_mutex);
    (void)multicore_fifo_pop_blocking(); // Wait until core1 is ready.
    multicore_launch_core1(core1main);
    disable_ao_channel_to_trigger_isr(nwide_mask<uint32_t>(NUM_CHANNELS));
    // Setup External Trigger Callback
    // Enable all External Trigger GPIOS to trigger the callback.
    irq_set_exclusive_handler(IO_IRQ_BANK0, handle_digital_input);
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
        gpio_set_irq_enabled(i + DI_PORT_BASE,
            GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL, true);
    irq_set_enabled(IO_IRQ_BANK0, true);
}


void update_do_tracking_state(uint8_t changed_ao_channels, uint8_t ao_port_state)
{
    // Iterate through every DO's assigned AO channels.
    uint64_t do_port_state = 0;
    uint64_t final_do_port_mask = 0;//DO_PORT_MASK;
    for (size_t i = 0; i < NUM_DOS; ++i)
    {
        // if any assigned AO channels are on, set the DO pin HIGH.
        // if all assigned AO channels are now off, set the DO pin LOW.
        bool do_state = ao_port_state & app_regs.ao_channels_assigned_to_do[i];
        // Only apply the change if the AO channel changed.
        if (changed_ao_channels & app_regs.ao_channels_assigned_to_do[i])
            final_do_port_mask |= uint64_t{1u} << (DO_PORT_BASE + i);
        do_port_state |= uint64_t{do_state} << (DO_PORT_BASE + i);
    }
    gpio_put_masked64(final_do_port_mask, do_port_state); // Set all DOs simultaneously.
}


void enable_ao_channel_start_to_trigger_isr(uint32_t ao_channels_mask)
{
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
    {
        if ((ao_channels_mask >> i) & 1u)
            gpio_set_irq_enabled(DAC_PINS[i].cs, GPIO_IRQ_EDGE_RISE, true);
    }
}


void disable_ao_channel_to_trigger_isr(uint32_t channel_mask)
{
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
    {
        if (!((channel_mask >> i) & 1u))
            continue;
        uint32_t cs_pin = DAC_PINS[i].cs;
        gpio_set_irq_enabled(cs_pin, GPIO_IRQ_EDGE_RISE, false);
        // Acknowledge in case the edge already latched.
        gpio_acknowledge_irq(cs_pin, GPIO_IRQ_EDGE_RISE);
    }
}


void __not_in_flash_func(handle_end_of_transfer)()
{
    // Handle DO Tracking.
    // Deduce the current AO state.
    // Because this ISR fires before the update loop, we must create the latest
    // state from both the current state and most recently finished transfer.
    // Get most recent AO channels mask that caused the end of transfer.
    const uint8_t& finished_ao_transfers =
        transfer_manager.get_latest_transfer_event().finished_channels_mask;
    uint8_t current_ao_port_state = app_regs.dac_start; // current state
    current_ao_port_state &= ~finished_ao_transfers; // mask off finished channels.
    update_do_tracking_state(finished_ao_transfers, current_ao_port_state);
}


void __not_in_flash_func(handle_scheduler_error)(
    SourcePlayer<T, READ_BUF_SIZE>* player)
{
    uint64_t timestamp = time_us_64();
    // Deduce the AO channel from the player's position in player_ptrs, which
    // is grouped by player type, then by channel.
    for (size_t i = 0; i < player_ptrs.size(); ++i)
    {
        if (player_ptrs[i] != player)
            continue;
        scheduler_error_event_t event{.channel_mask = 1u << (i % NUM_CHANNELS),
                                      .timestamp = timestamp};
        queue_try_add(&scheduler_error_event_queue, &event);
        return;
    }
}


// FYI: this ISR will fire for every rising edge event on said pins--even if
// all channels are busy.
void __not_in_flash_func(handle_digital_input)()
{
    static uint32_t old_di_port_state = 0;
    // Note: we must read gpios here directly because we are not on a clean
    // multiple of 8-boundary, so it's cumbersome to assemble the interrupt
    // state from multiple reads.
    uint32_t di_port_state = ((gpio_get_all64() & DI_PORT_MASK) >> DI_PORT_BASE);
    uint32_t changed_pins = di_port_state ^ old_di_port_state;
    old_di_port_state = di_port_state;

    // Deduce overall External Trigger result.
    // For any DI Pin in EXTERNAL_TRIGGER mode that rose, mark all of its
    // assigned AO channels to be started.
    uint32_t ao_ext_trigger_mask = 0;
    for (size_t i = 0; i < NUM_DIS; ++i)
    {
        // Suppress starts, but let the ISR continue to track pin changes and
        // acknowledge interrupts so maintenance edges are not replayed.
        if (sd_maintenance_active ||
            app_regs.di_pin_modes[i] != to_underlying(DIPinMode::EXTERNAL_TRIGGER))
            continue;
        if (((di_port_state & changed_pins) >> i) & 1u)
            ao_ext_trigger_mask |= app_regs.ao_channels_assigned_to_di[i];
    }
    // Skip busy channels and file players that could not rearm after SD changes.
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
    {
        if (!((ao_ext_trigger_mask >> i) & 1u))
            continue;
        if (bufs[i].is_transferring() ||
            (app_regs.active_players[i] == player_t::file && !file_players[i].is_ready()))
            ao_ext_trigger_mask &= ~(1u << i);
    }

    // Deduce overall BLANKING result.
    // Note: the Harp register write functions will prevent us from invalid
    // settings where multiple DO pins are BLANKING the same AO channel.
    uint32_t ao_blanking_mask = 0;
    uint32_t ao_blanking_state = 0;
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
    {
        if (app_regs.di_pin_modes[i] != to_underlying(DIPinMode::BLANKING))
            continue;
        // Only apply blanking settings for the pins that actually changed OR
        // pins that are about to be externally triggered. i.e:
        // Bail early if the pin did not change AND any AO channels controlled
        // by this BLANKING pin are not about to be externally triggered
        bool di_pin_changed = (changed_pins >> i) & 1u;
        if (!di_pin_changed &&
            !(app_regs.ao_channels_assigned_to_di[i] & ao_ext_trigger_mask))
            continue;
        ao_blanking_mask |= di_pin_changed?
                                app_regs.ao_channels_assigned_to_di[i]:
                                ao_ext_trigger_mask;
        // Apply pin setting.
        if ((di_port_state >> i) & 1u)  // If DI pin is HIGH
            ao_blanking_state |= app_regs.ao_channels_assigned_to_di[i];
        else
            ao_blanking_state &= ~app_regs.ao_channels_assigned_to_di[i];
    }

    // Apply BLANKING settings first so we don't "chirp" any externally
    // triggered output.
    if (ao_blanking_mask)
        transfer_manager.mute_outputs(ao_blanking_mask, ao_blanking_state);
    // apply EXTERNAL_TRIGGER settings after BLANKING settings.
    if (ao_ext_trigger_mask)
    {
        ext_trigger_event_t trigger_event;
        enable_ao_channel_start_to_trigger_isr(ao_ext_trigger_mask);
        transfer_manager.start(ao_ext_trigger_mask); // Can be started from core1.
        trigger_event.channel_start_mask = ao_ext_trigger_mask;
        trigger_event.timestamp = time_us_64();
        // Push Harp message for external trigger event.
        queue_try_add(&ext_trigger_event_queue, &trigger_event);
        // Update which dacs have started.
        app_regs.dac_start |= ao_ext_trigger_mask;
    }

    // Handle DO Tracking for AO channels awaiting their first DAC update.
    // Each channel's CS pin will rise when the first setting has been written.

    // Deduce which AO channels just started and clear the event mask so we
    // don't trigger on subsequent CS pin rising edges.
    uint32_t started_ao_channels = 0;
    for (size_t i = 0; i < NUM_CHANNELS; ++i)
    {
        const uint32_t& cs_pin = DAC_PINS[i].cs;
        if (gpio_get_irq_event_mask(cs_pin) & GPIO_IRQ_EDGE_RISE)
        {
            started_ao_channels |= (1u << i);
            gpio_acknowledge_irq(cs_pin, GPIO_IRQ_EDGE_RISE);
            gpio_set_irq_enabled(cs_pin, GPIO_IRQ_EDGE_RISE, false);
        }
    }
    if (started_ao_channels)
        update_do_tracking_state(started_ao_channels, app_regs.dac_start);

    // Acknowledge interrupts on DI pins. Assume nothing else is setting these pins.
    // Clear the INTR[n] state since we dealt with all pin changes.
    // Clear by "writing a 1" to the set bits.
    io_bank0_hw->intr[DI_PORT_BASE >> 3] = 0xFFFFFFFF; // >> 3: floor-divide by 8
    // Do it twice since we are not on a clean multiple of 8 boundary.
    io_bank0_hw->intr[(DI_PORT_BASE + NUM_CHANNELS) >> 3] = 0xFFFFFFFF;
}

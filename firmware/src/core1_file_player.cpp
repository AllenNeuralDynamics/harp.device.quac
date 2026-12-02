#include "core1_file_player.h"

mutex_t sd_playback_mutex;

void core1main()
{
    // Note: Commands like Pause/Resume/Stop are handled by core0.
    while (true)
    {
        for (size_t i = 0; i < player_ptrs.size(); ++i)
        {
            auto* player = player_ptrs[i];
            if (!player->is_busy())
                continue;
            // The first NUM_CHANNELS entries are the SD-backed players.
            if (i < NUM_CHANNELS)
            {
                // Skip this file player during maintenance without stalling the loop.
                if (!mutex_try_enter(&sd_playback_mutex, nullptr))
                    continue;
                // The transfer may have ended since the initial busy check.
                if (player->is_busy())
                    player->update();
                mutex_exit(&sd_playback_mutex);
            }
            else
                player->update();
        }
    }
}

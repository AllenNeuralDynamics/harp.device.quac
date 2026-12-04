#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.12"
# dependencies = [
#     "harp",
# ]
# ///
"""Trigger four file-based waveforms across all analog output channels.

Upload the waveforms first; FILE_IDS maps each channel to QUAC/<id>.BIN.
Files must contain one or more complete little-endian U16 samples.

From the repository root, upload the same 1 s multi-sine waveform sampled at
10 kHz to files QUAC/0.BIN through QUAC/3.BIN (replace COM3 as needed):

    uv run software/python/test_sd_upload.py --port COM3 --upload --sine-waveform --file-id 0
    uv run software/python/test_sd_upload.py --port COM3 --upload --sine-waveform --file-id 1
    uv run software/python/test_sd_upload.py --port COM3 --upload --sine-waveform --file-id 2
    uv run software/python/test_sd_upload.py --port COM3 --upload --sine-waveform --file-id 3

Uploads require unused IDs. If an ID already has a digest, either reuse its
existing waveform or deliberately delete it before uploading a replacement:

    uv run software/python/test_sd_upload.py --port COM3 --delete --file-id 0

Repeat deletion only for the IDs you intend to replace. Uploads verify the
stored SHA-256 digest automatically. To verify a file again without uploading:

    uv run software/python/test_sd_upload.py --port COM3 --verify-only --sine-waveform --file-id 0

Set COM_PORT to the same port, FILE_IDS = [0, 1, 2, 3], and
update_frequency_hz = 10_000 below, then run:

    uv run software/python/sw_trigger_single_shot_waveform.py
"""

import os
import threading
from time import sleep

from harp import serial
from harp.device.client import DeviceError
from harp.protocol import HarpMessage

import device as quac

# ----CUSTOM SETTINGS------------------------------------------------
COM_PORT = "/dev/ttyACM0" if os.name == "posix" else "COM3"

WAVEFORM_TYPE = quac.PlayerType.FILE
NUM_CHANNELS = 4
FILE_IDS = [0, 1, 2, 3] # use [0, 1, 2, 3] for separate uploaded files

duration_us = 0 # play the whole file
cycles = 1 # play once
update_frequency_hz = 10_000

# ----END OF CUSTOM SETTINGS-----------------------------------------

ACTIVE_PLAYERS = [quac.ActivePlayer0, quac.ActivePlayer1, quac.ActivePlayer2, quac.ActivePlayer3]
FILE_SETTINGS = [
    quac.FileSettings0, quac.FileSettings1, quac.FileSettings2, quac.FileSettings3,
]

# Open the device (validates WhoAmI against device.yml) and print the info on
# screen. There is no built-in raw-traffic dump file in the new package (the
# old "ibl.bin" argument); use device.subscribe_all() if that's needed again.
with serial.open_device(quac, port=COM_PORT) as device:

    # Check availability before changing any players. The bitmap proves
    # existence only; the FileSettings write also validates the sample count.
    bitmap = device.read(quac.StoredFiles).payload_bytes
    stored_ids = [i for i in range(256) if bitmap[i // 8] & (1 << (i % 8))]
    missing_ids = sorted(set(FILE_IDS) - set(stored_ids))
    if missing_ids:
        raise RuntimeError(
            f"Missing waveform file IDs: {missing_ids}. "
            f"Stored file IDs: {stored_ids}. Upload the missing files or change FILE_IDS."
        )

    settings = [
        FILE_SETTINGS[i].payload_class(
            cycles=cycles, duration=duration_us,
            update_frequency=update_frequency_hz, path=f"QUAC/{FILE_IDS[i]}.BIN",
        )
        for i in range(NUM_CHANNELS)
    ]

    print(f"Setting all active players to {WAVEFORM_TYPE.name}")
    for i in range(NUM_CHANNELS):
        reply = device.write(ACTIVE_PLAYERS[i], WAVEFORM_TYPE)
        print(f" Read back: {reply.payload.name} ({reply.message_type.name}), "
            f"time: {reply.timestamp}")
    print()

    # Apply settings.
    for i in range(NUM_CHANNELS):
        print(f"Applying FileSettings for waveform {i}: {settings[i].path}.")
        try:
            reply = device.write(FILE_SETTINGS[i], settings[i])
        except DeviceError as exc:
            raise RuntimeError(
                f"FileSettings{i} rejected {settings[i].path!r}. "
                "Ensure the channel is idle and the SD file is readable and "
                "contains a nonzero, even number of bytes (U16 samples). "
                "The error reply contains the previous settings, not the rejected path."
            ) from exc
        print(f"Read back: ({reply.message_type.name}) {reply.payload}")

    # Ensure waveform is ready.
    channels_ready = False
    while not channels_ready:
        reply = device.read(quac.DacReady)
        channels_ready = int(reply.payload) == 0b1111
        if not channels_ready:
            print(f"Not all channels are ready.... Current state: {int(reply.payload):02x}")
            sleep(0.1)
    print("Channels are all ready.")

    # Wait for one end-of-waveform event per channel; subscribe *before*
    # triggering so a fast finish can't be missed.
    waveform_replies_left = NUM_CHANNELS
    all_finished = threading.Event()


    def on_dac_finished(msg: HarpMessage) -> None:
        global waveform_replies_left
        print(msg)
        print()
        waveform_replies_left -= 1
        if waveform_replies_left <= 0:
            all_finished.set()


    with device.subscribe(quac.DacFinished, on_dac_finished):
        # Start each channel offset by 0.5 sec.
        for i in range(NUM_CHANNELS):
            value = int(1) << i
            print(f"Writing: 0x{value:02x}", end = " ")
            reply = device.write(quac.DacStart, value)
            print(f" Read back: 0x{int(reply.payload):02x} ({reply.message_type.name}), time: {reply.timestamp}")
            sleep(0.5)

        print("Waiting for end-of-message replies")
        all_finished.wait()

    print("Done.")

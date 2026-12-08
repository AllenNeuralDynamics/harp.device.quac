## Setting up the Build Environment

### Install Submodules
This project uses [Harp Pico Core](https://github.com/AllenNeuralDynamics/harp.core.pico)
as a submodule. The SD upload firmware pins a commit from the upstream
[extended-length branch](https://github.com/AllenNeuralDynamics/harp.core.pico/tree/feat-extended-length-message).
From the repository root, synchronize the URL in existing checkouts and
install the pinned submodules:
````
git submodule sync --recursive
git submodule update --init
````

### Install Pico SDK
This project uses the [Pico SDK](https://github.com/raspberrypi/pico-sdk/tree/master).
The SDK needs to be downloaded and installed to a known folder on your PC.
Note that the PICO SDK also contains submodules (including TinyUSB), so you must ensure that they are also fetched with:
````
git clone git clone git@github.com:raspberrypi/pico-sdk.git
git submodule update --init --recursive
````

### Point to Pico SDK
Recommended, but optional: define the `PICO_SDK_PATH` environment variable to point to the location where the pico-sdk was downloaded. i.e:
````
PICO_SDK_PATH=/home/username/projects/pico-sdk
````
On Linux, it may be preferrable to put this in your `.bashrc` file.

## Compiling the Firmware

### Without an IDE
From this directory, create a directory called build, enter it, and invoke cmake with:
````
mkdir build
cd build
cmake ..
````
If you did not define the `PICO_SDK_PATH` as an environment variable, you must pass it in here like so:
````
mkdir build
cd build
cmake -DPICO_SDK_PATH=/path/to/pico-sdk ..
````
After this point, you can invoke the auto-generated Makefile with `make`

## Flashing the Firmware
Press-and-hold the Pico's BOOTSEL button and power it up (i.e: plug it into usb).
At this point you do one of the following:
* drag-and-drop the created **\*.uf2** file into the mass storage device that appears on your pc.
* flash with [picotool](https://github.com/raspberrypi/picotool)

## Uploading files to the SD card

1. Write a file ID (`U8`, 0–255) to `SelectFile` (80). This does not change the SD card. Read `FileHash` (81) to get the selected file's 32-byte binary SHA-256 digest, or `READ_ERROR` if the file or a complete digest is missing.
2. With the DACs idle, send one extended Harp WRITE to `UploadFileData` (83).
   The payload is the exact file contents (up to 10,000,000 bytes). \
   Select the ID again before every upload attempt, including retries.
   A successful upload replaces the selected file.
3. After the write reply, read `FileHash` again and compare it with the SHA-256 of the file contents. The device stores the file as `QUAC/<id>.BIN` and its digest as `QUAC/<id>.SHA`. Both persist across resets; select the ID again after a reset. Uploading bytes does not start playback; see [Playing uploaded files](#playing-uploaded-files).

## Playing uploaded files

Set `FileSettings<n>.Path` to `QUAC/<id>.BIN` to play the file uploaded with that ID on channel `n`. After a reset, each channel's path defaults to the ID that matches the channel (`QUAC/0.BIN` to `QUAC/3.BIN`).

A `FileSettings` write fails with `WRITE_ERROR` and keeps the previous settings in any of these cases:
- the path is not null-terminated within its 33 bytes;
- the file does not exist or is a directory;
- the file does not hold one or more complete little-endian U16 samples.

Upload the file before writing the settings.

Re-uploading a file replaces it on channels that play it; channels whose active player is the file player reload it automatically. If a file is deleted, its channel stays unarmed (`DacReady` is clear) until the file is uploaded again or the settings change.

A `Duration` longer than the file plays the whole file once per cycle. If the card cannot be read during playback, the channel stops and the device sends a `DacSchedulerError` event for it instead of halting.

## Listing and deleting files

Read `StoredFiles` (82) to get a 32-byte bitmap of the stored file IDs: bit `id % 8` of byte `id / 8` is set if `QUAC/<id>.BIN` exists. The device rescans the card on every read. A set bit does not guarantee a digest; select the ID and read `FileHash` to check it.

Write a file ID (`U8`) to `DeleteFile` (84) to delete `QUAC/<id>.BIN` and `QUAC/<id>.SHA`. Deleting an ID that has no files also succeeds. If the ID is selected, `FileHash` is cleared, but the upload stays armed. A file player whose path points at the deleted file is left unarmed.

Write `U8` value `1` to `DeleteAllFiles` (85) with the DACs idle to remove the managed files and digests. It does not format the card or delete unrelated files.
Upload and `DeleteAllFiles` reject running or paused transfers on any channel and do not accept external starts while using the card. `SelectFile`, `StoredFiles`, and `DeleteFile` reject only active SD-backed playback. Other Harp commands must wait for the in-flight response.
Allow longer response timeouts for large uploads and for deleting many files.

The current Toolkit does not generate an extended-WRITE API. If constructing the `UploadFileData` request directly, use this format:

| Field | Encoding |
|---|---|
| Message type | `0x12` (WRITE + ExtendedLength) |
| Length | U32 little-endian, payload size + 7 |
| Address, port, payload type | `83`, `255`, `0x01` (U8) |
| Payload | File bytes, no timestamp or padding |
| Checksum | U32 little-endian CRC-32/ISO-HDLC over all preceding bytes |

Use extended framing even for short payloads. The firmware also accepts the legacy Blob type (`0x0D`) for extended uploads.

Wait for an ordinary `WRITE` reply with a `TimestampedU32` payload equal to the request CRC. 
An extended upload `WRITE_ERROR` carries zero in place of the CRC. Replies are suppressed when Harp reply muting is enabled. If receipt stalls for two seconds, stop sending the incomplete frame before retrying.
Once an upload has begun replacing a file, an error clears `FileHash` and the device attempts to remove both files. If the card is removed or fails, cleanup may not be possible; check the card before retrying.

The firmware separates transport integrity from file integrity: it checks the CRC over the header and payload, while the SHA-256 digest covers only the file bytes. 
Two 4 KiB buffers let the SHA accelerator and FatFs share each batch without copying a whole upload into RAM. Each full buffer gives FatFs eight sectors at once for multi-block writes where possible; the final partial buffer is written without padding. SD maintenance excludes core-1 file reads and refreshes idle file players before triggering resumes.

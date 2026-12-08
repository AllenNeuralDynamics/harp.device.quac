# Python Example Suite

## Pre-requisites
You must have [uv](https://docs.astral.sh/uv/) installed.

## Running Examples
These examples are self-contained scripts.
To run them simply invoke them with uv like so:

```bash
uv run wait_for_events.py
```

## Benchmarking the SD write pipeline

Use a spare SD card and an unused file ID. If the card is not blank, make sure neither `QUAC/<id>.BIN` nor `QUAC/<id>.SHA` exists: the firmware only lists `.BIN` files and an upload can replace an orphaned digest. Keep all DACs idle (not paused) and avoid external triggers and other clients during the run.

From the repository root:

```bash
uv run software/python/benchmark_sd_write.py --port COM5 --file-id 250 --output-dir card_a
```

The default sweep runs three uploads per size, from 512 bytes to the firmware limit of 10,000,000 bytes. For a quicker run, add `--sizes 512 32768 1048576 --repeats 2`. 
Each trial uploads to the same scratch ID, checks `FileHash` against the local SHA-256, and deletes the test file before starting the next trial. If the run stops with an error, inspect the scratch ID before retrying. Use a fresh output directory for each run.

- `results.csv` records payload bytes, elapsed seconds and effective MiB/s for
  each verified trial.
- `throughput.png` shows individual trials and median throughput at each size.

Timing starts when the client begins the upload and stops when it receives and validates the write reply. It includes host framing, USB transfer, firmware CRC and SHA-256 processing, and writing and closing both SD files. It excludes payload generation, `SelectFile`, the separate `FileHash` read, and deletion.
Use large payloads to compare sustained **pipeline** throughput; these are not raw SD card write-speed measurements.

The benchmark sends each upload as one Harp frame split into 64 KiB serial writes to avoid a single multi-megabyte write to the USB serial driver. A `Serial write failed` message means the host did not finish sending the frame; increasing `--timeout` only extends the wait for a Harp reply after sending.
If a transfer still fails, try smaller sizes (for example, `--sizes 512 32768 1048576`). Verified trials already written to `results.csv` are kept.


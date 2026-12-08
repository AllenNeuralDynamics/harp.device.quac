#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.12"
# dependencies = [
#     "harp-protocol @ git+https://github.com/bruno-f-cruz/pyharp.git@ea76d59ae8160feeaff5f1f481bd5bc508986e84#subdirectory=src/packages/harp-protocol",
#     "harp-device @ git+https://github.com/bruno-f-cruz/pyharp.git@ea76d59ae8160feeaff5f1f481bd5bc508986e84#subdirectory=src/packages/harp-device",
#     "harp-serial @ git+https://github.com/bruno-f-cruz/pyharp.git@ea76d59ae8160feeaff5f1f481bd5bc508986e84#subdirectory=src/packages/harp-serial",
#     "numpy>=1.24",
#     "matplotlib>=3.8",
# ]
# ///
"""Benchmark end-to-end Harp uploads to a disposable SD card on a Quac."""

import argparse
import csv
import hashlib
import math
from pathlib import Path
from statistics import median
from time import perf_counter
from typing import TextIO

import numpy as np
from harp.device.client import Device, DeviceError, TransportError, WriteVerificationError
from harp.protocol import HarpParseError
from harp.serial import SerialTransport
from matplotlib.backends.backend_agg import FigureCanvasAgg
from matplotlib.figure import Figure

import device as quac
from test_sd_upload import MAX_UPLOAD_BYTES, UploadFileData, make_test_payload, stored_file_ids

MIB = 1024**2
DEFAULT_SIZES = (512, 4096, 32_768, 262_144, MIB, 4 * MIB, MAX_UPLOAD_BYTES)
SERIAL_CHUNK_BYTES = 64 * 1024
HARP_ERRORS = (DeviceError, HarpParseError, TimeoutError, TransportError, WriteVerificationError)


class ChunkedSerialTransport(SerialTransport):
    def write(self, data: bytes) -> None:
        # Keep one Harp frame, but avoid submitting it as one multi-megabyte
        # write to the Windows USB serial driver.
        for offset in range(0, len(data), SERIAL_CHUNK_BYTES):
            try:
                super().write(data[offset:offset + SERIAL_CHUNK_BYTES])
            except TransportError as exc:
                raise TransportError(
                    f"Serial write failed at frame offset {offset:,} of {len(data):,} bytes: {exc}"
                ) from exc


def benchmark_uploads(
    dev: Device,
    file_id: int,
    sizes: list[int],
    repeats: int,
    timeout: float,
    csv_file: TextIO,
) -> dict[int, list[float]]:
    if file_id in stored_file_ids(dev):
        raise RuntimeError(f"File ID {file_id} already exists. Choose an unused ID.")

    writer = csv.writer(csv_file)
    writer.writerow(("payload_bytes", "trial", "elapsed_seconds", "mib_per_second"))
    results: dict[int, list[float]] = {}
    for size in sizes:
        data = make_test_payload(size)
        samples = np.frombuffer(data, dtype=np.uint8)
        expected_digest = hashlib.sha256(data).digest()
        speeds = results[size] = []
        for trial in range(1, repeats + 1):
            label = f"{size:>10,} bytes, trial {trial}/{repeats}"
            print(label, flush=True)
            operation = "SelectFile"
            try:
                dev.write(quac.SelectFile, file_id)
                operation = "UploadFileData"
                start = perf_counter()
                dev.write(UploadFileData, samples, timeout=timeout)
                elapsed = perf_counter() - start

                operation = "FileHash"
                if dev.read(quac.FileHash).payload_bytes != expected_digest:
                    raise RuntimeError(f"{label.strip()}: FileHash mismatch.")

                speed = size / MIB / elapsed
                speeds.append(speed)
                writer.writerow((size, trial, f"{elapsed:.9f}", f"{speed:.6f}"))
                csv_file.flush()
                # Start the next trial with a fresh file. Don't send this if an
                # upload fails: the device may still be receiving that frame.
                operation = "DeleteFile"
                dev.write(quac.DeleteFile, file_id)
            except HARP_ERRORS as exc:
                raise RuntimeError(f"{label.strip()}: {operation}: {exc}") from exc
            print(f"  {elapsed:.3f} s, {speed:.3f} MiB/s")
        print(f"  Median: {median(speeds):.3f} MiB/s")
    return results


def plot_results(results: dict[int, list[float]], output: Path) -> None:
    figure = Figure(figsize=(8, 4.5), layout="constrained")
    FigureCanvasAgg(figure)
    ax = figure.subplots()
    sizes = sorted(results)
    ax.scatter(
        [size for size in sizes for _ in results[size]],
        [speed for size in sizes for speed in results[size]],
        alpha=0.45,
        label="Individual trials",
    )
    ax.plot(sizes, [median(results[size]) for size in sizes], "o-", label="Median")
    ax.set(
        xscale="log",
        xlabel="Payload size (bytes)",
        ylabel="Upload throughput (MiB/s)",
        title="Quac SD write pipeline (host to verified Harp reply)",
        ylim=(0, None),
    )
    ax.grid(True, alpha=0.3)
    ax.legend()
    figure.savefig(output, dpi=150)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True, help="Quac serial port, e.g. COM5")
    parser.add_argument(
        "--file-id", type=int, required=True,
        help="Unused ID (0-255) on a disposable SD card; the test file is deleted after each trial",
    )
    parser.add_argument(
        "--sizes", type=int, nargs="+", default=DEFAULT_SIZES, metavar="BYTES",
        help="Even payload sizes in bytes (default: %(default)s)",
    )
    parser.add_argument("--repeats", type=int, default=3, help="Trials per size (default: %(default)s)")
    parser.add_argument(
        "--timeout", type=float, default=120.0, help="Upload reply timeout in seconds (default: %(default)s)",
    )
    parser.add_argument(
        "--output-dir", type=Path, default=Path("sd_write_benchmark"),
        help="New directory for results.csv and throughput.png (default: %(default)s)",
    )
    args = parser.parse_args()
    if not 0 <= args.file_id <= 255:
        parser.error("--file-id must be between 0 and 255")
    if any(size < 2 or size > MAX_UPLOAD_BYTES or size % 2 for size in args.sizes):
        parser.error(f"--sizes must be even integers between 2 and {MAX_UPLOAD_BYTES}")
    if args.repeats < 1:
        parser.error("--repeats must be positive")
    if not math.isfinite(args.timeout) or args.timeout <= 0:
        parser.error("--timeout must be finite and positive")

    try:
        args.output_dir.mkdir(parents=True)
        csv_path = args.output_dir / "results.csv"
        plot_path = args.output_dir / "throughput.png"
        with Device(ChunkedSerialTransport(args.port), quac) as dev, csv_path.open(
            "x", newline="", encoding="utf-8"
        ) as csv_file:
            results = benchmark_uploads(
                dev, args.file_id, sorted(set(args.sizes)), args.repeats, args.timeout, csv_file
            )
        plot_results(results, plot_path)
    except (*HARP_ERRORS, OSError, RuntimeError) as exc:
        parser.exit(1, f"Benchmark failed: {exc}\n")
    print(f"Results: {csv_path}\nPlot: {plot_path}")


if __name__ == "__main__":
    main()

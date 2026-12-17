"""Compress SnowTrails .height files into res/*.lz for Win32 RCDATA embedding.

Usage:
    python embed-heights.py <height_dir> [--merge-cache <SnowTrails-v1.cache>]

If --merge-cache is provided, any new valid 8m surveyed tiles in the runtime
cache (height range 1000..11000 mm, x/y divisible by 8) are merged into
SA-surveys.height before LZNT1 compression into res/SA-surveys.height.lz.
"""

import argparse
import ctypes
import os
import struct
import sys

FILES = [
    (101, "SA-surveys.height"),
    (102, "LV-strip.height"),
    (103, "LV-highway.height"),
    (104, "RC-12898.height"),
    (105, "LV-8469.height"),
    (106, "LV-grid.height"),
]

STRIDE = 12 + 21 * 21 * 2  # Survey payload in SA-surveys.height (894 bytes)
CACHE_RECORD = 900  # sizeof(Survey) in SnowTrails-v1.cache (894 + 2 pad + 4 checksum)


def fnv1a_bytes(data: bytes) -> int:
    h = 2166136261
    for b in data:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def survey_checksum(heights: tuple) -> int:
    h = 2166136261
    for v in heights:
        h = ((h ^ v) * 16777619) & 0xFFFFFFFF
    return h


def parse_surveys(raw: bytes) -> dict:
    if len(raw) < 12 or raw[:4] != b"STS1":
        raise ValueError("Invalid SA-surveys.height header")
    count, expected_hash = struct.unpack_from("<II", raw, 4)
    payload = raw[12:]
    if len(payload) != count * STRIDE:
        raise ValueError(f"Size mismatch: {len(payload)} vs {count * STRIDE}")
    if fnv1a_bytes(payload) != expected_hash:
        raise ValueError("SA-surveys.height checksum mismatch")
    tiles = {}
    for i in range(0, len(payload), STRIDE):
        x, y, level = struct.unpack_from("<iii", payload, i)
        tiles[(x, y, level)] = payload[i : i + STRIDE]
    return tiles


def merge_runtime_cache(tiles: dict, cache_path: str) -> int:
    with open(cache_path, "rb") as f:
        raw = f.read()
    added = 0
    for pos in range(0, len(raw) - (len(raw) % CACHE_RECORD), CACHE_RECORD):
        slot = raw[pos : pos + CACHE_RECORD]
        checksum = struct.unpack_from("<I", slot, 896)[0]
        if checksum == 0:
            continue
        x, y, level = struct.unpack_from("<iii", slot, 0)
        if (x % 8) != 0 or (y % 8) != 0:
            continue
        heights = struct.unpack_from("<441H", slot, 12)
        if checksum != survey_checksum(heights):
            continue
        if all(1000 <= (v & 32767) <= 11000 for v in heights):
            key = (x, y, level)
            if key not in tiles:
                tiles[key] = slot[:STRIDE]
                added += 1
    return added


def pack_surveys(tiles: dict) -> bytes:
    keys = sorted(tiles.keys())
    payload = b"".join(tiles[k] for k in keys)
    return b"STS1" + struct.pack("<II", len(keys), fnv1a_bytes(payload)) + payload


def lznt1_compress(raw: bytes) -> bytes:
    ntdll = ctypes.windll.ntdll
    ws_buf = ctypes.c_ulong(0)
    ws_frag = ctypes.c_ulong(0)
    fmt = 0x0102  # COMPRESSION_FORMAT_LZNT1 | COMPRESSION_ENGINE_MAXIMUM
    st = ntdll.RtlGetCompressionWorkSpaceSize(fmt, ctypes.byref(ws_buf), ctypes.byref(ws_frag))
    if st != 0:
        raise RuntimeError(f"RtlGetCompressionWorkSpaceSize failed: {st:#x}")
    work = ctypes.create_string_buffer(ws_buf.value)
    out = ctypes.create_string_buffer(len(raw) + 65536)
    out_len = ctypes.c_ulong(0)
    st = ntdll.RtlCompressBuffer(
        fmt, raw, len(raw), out, len(out), 4096, ctypes.byref(out_len), work
    )
    if st != 0:
        raise RuntimeError(f"RtlCompressBuffer failed: {st:#x}")
    comp = out.raw[: out_len.value]
    # Round-trip verify with RtlDecompressBuffer(2)
    check = ctypes.create_string_buffer(len(raw))
    check_len = ctypes.c_ulong(0)
    st = ntdll.RtlDecompressBuffer(2, check, len(raw), comp, len(comp), ctypes.byref(check_len))
    if st != 0 or check_len.value != len(raw) or check.raw != raw:
        raise RuntimeError("LZNT1 round-trip verification failed")
    return struct.pack("<I", len(raw)) + comp


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("height_dir", help="Directory containing the 6 .height files")
    parser.add_argument("--merge-cache", help="Optional SnowTrails-v1.cache to merge into SA-surveys.height")
    args = parser.parse_args()

    res_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), "res")
    os.makedirs(res_dir, exist_ok=True)

    total_raw = 0
    total_lz = 0
    rc_lines = []

    for res_id, name in FILES:
        src_path = os.path.join(args.height_dir, name)
        with open(src_path, "rb") as f:
            raw = f.read()
        if name == "SA-surveys.height" and args.merge_cache:
            tiles = parse_surveys(raw)
            added = merge_runtime_cache(tiles, args.merge_cache)
            print(f"Merged {added} new tiles from cache -> {len(tiles)} total surveys")
            raw = pack_surveys(tiles)
            with open(src_path, "wb") as f:
                f.write(raw)
        blob = lznt1_compress(raw)
        lz_name = name + ".lz"
        with open(os.path.join(res_dir, lz_name), "wb") as f:
            f.write(blob)
        rc_lines.append(f'{res_id} RCDATA "{lz_name}"')
        total_raw += len(raw)
        total_lz += len(blob)
        print(f"[{res_id}] {name}: {len(raw):,} -> {len(blob):,} bytes")

    with open(os.path.join(res_dir, "SnowTrails.rc"), "w", encoding="ascii", newline="\r\n") as f:
        f.write("\n".join(rc_lines) + "\n")

    print(f"Total: {total_raw:,} -> {total_lz:,} bytes ({100.0 * total_lz / total_raw:.1f}%)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

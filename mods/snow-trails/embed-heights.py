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
    """Return dict[(x, y, level)] -> tuple of 289 uint16 (17x17 core samples, rows 0..16 cols 0..16)."""
    if len(raw) < 12:
        raise ValueError("Invalid SA-surveys.height header")
    magic = raw[:4]
    count, expected_hash = struct.unpack_from("<II", raw, 4)
    payload = raw[12:]
    if fnv1a_bytes(payload) != expected_hash:
        raise ValueError("SA-surveys.height checksum mismatch")
    tiles = {}
    if magic == b"STS1":
        if len(payload) != count * STRIDE:
            raise ValueError(f"STS1 size mismatch: {len(payload)} vs {count * STRIDE}")
        for i in range(0, len(payload), STRIDE):
            x, y, level = struct.unpack_from("<iii", payload, i)
            h21 = struct.unpack_from("<441H", payload, i + 12)
            h17 = tuple(h21[(r + 2) * 21 + (c + 2)] for r in range(17) for c in range(17))
            tiles[(x, y, level)] = h17
        return tiles
    if magic == b"STS2":
        hdr_len = count * 6
        soft_len = count * 37
        dz_len = count * 289
        if len(payload) != hdr_len + soft_len + dz_len * 2:
            raise ValueError(f"STS2 size mismatch: {len(payload)}")
        soft_off = hdr_len
        lo_off = soft_off + soft_len
        hi_off = lo_off + dz_len
        for idx in range(count):
            tx8, ty8, level = struct.unpack_from("<hhh", payload, idx * 6)
            x, y = tx8 * 8, ty8 * 8
            s_base = soft_off + idx * 37
            l_base = lo_off + idx * 289
            h_base = hi_off + idx * 289
            prev = 6000
            h17 = [0] * 289
            for k in range(289):
                dz = payload[l_base + k] | (payload[h_base + k] << 8)
                if dz == 0x8000:
                    val = 0
                else:
                    if dz >= 0x8000:
                        dz -= 0x10000
                    val = prev + dz
                    prev = val
                soft = 0x8000 if (payload[s_base + (k >> 3)] & (1 << (k & 7))) else 0
                h17[k] = (val | soft) if val else 0
            tiles[(x, y, level)] = tuple(h17)
        return tiles
    raise ValueError(f"Unknown SA-surveys.height magic: {magic!r}")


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
        h17 = tuple(heights[(r + 2) * 21 + (c + 2)] for r in range(17) for c in range(17))
        nz = sum(1 for v in h17 if v != 0)
        if nz >= 16 and all(v == 0 or (10 <= (v & 32767) <= 11000) for v in h17):
            key = (x, y, level)
            if key not in tiles:
                tiles[key] = h17
                added += 1
            else:
                old_nz = sum(1 for v in tiles[key] if v != 0)
                if nz > old_nz:
                    tiles[key] = h17
                    added += 1
    return added


def pack_surveys(tiles: dict) -> bytes:
    """Pack into STS2: 17x17 byte-split row-delta format (~3.2x smaller under LZNT1)."""
    keys = sorted(tiles.keys())
    buf_hdr = bytearray()
    buf_soft = bytearray()
    buf_lo = bytearray()
    buf_hi = bytearray()
    for key in keys:
        x, y, level = key
        h17 = tiles[key]
        buf_hdr += struct.pack("<hhh", x // 8, y // 8, level)
        soft_bits = bytearray(37)
        prev = 6000
        for k, v in enumerate(h17):
            if v & 0x8000:
                soft_bits[k >> 3] |= (1 << (k & 7))
            val = v & 0x7FFF
            if val == 0:
                dz = 0x8000
            else:
                dz = (val - prev) & 0xFFFF
                prev = val
            buf_lo.append(dz & 0xFF)
            buf_hi.append((dz >> 8) & 0xFF)
        buf_soft += soft_bits
    payload = bytes(buf_hdr) + bytes(buf_soft) + bytes(buf_lo) + bytes(buf_hi)
    return b"STS2" + struct.pack("<II", len(keys), fnv1a_bytes(payload)) + payload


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


def lznt1_decompress(blob: bytes) -> bytes:
    raw_len = struct.unpack_from("<I", blob, 0)[0]
    comp = blob[4:]
    out = ctypes.create_string_buffer(raw_len)
    out_len = ctypes.c_ulong(0)
    st = ctypes.windll.ntdll.RtlDecompressBuffer(2, out, raw_len, comp, len(comp), ctypes.byref(out_len))
    if st != 0 or out_len.value != raw_len:
        raise RuntimeError(f"RtlDecompressBuffer failed: {st:#x}")
    return out.raw


def parse_ini_sections(text: str):
    settings_lines = []
    zones = []
    surfaces = {}
    removed = set()
    sec = "other"
    for raw_line in text.splitlines():
        line = raw_line.rstrip("\r\n")
        trimmed = line.strip()
        if len(trimmed) >= 2 and trimmed[0] == "[" and trimmed[-1] == "]":
            name = trimmed[1:-1].strip().lower()
            if name == "zones":
                sec = "zones"
                continue
            elif name == "surfaces":
                sec = "surfaces"
                continue
            elif name == "removed":
                sec = "removed"
                continue
            else:
                sec = "other"
                settings_lines.append(line)
                continue
        if sec == "other":
            settings_lines.append(line)
            continue
        if not trimmed or trimmed[0] in (";", "#") or "=" not in line:
            continue
        k, v = line.split("=", 1)
        k, v = k.strip(), v.strip()
        if not k or not v:
            continue
        if sec == "zones":
            if k.isdigit() and int(k) > 0:
                zones.append((int(k), v))
        elif sec == "surfaces":
            if k.isdigit() and int(k) != 0:
                surfaces[int(k)] = v
        elif sec == "removed":
            if k.isdigit() and int(k) > 0 and v != "0":
                removed.add(int(k))
    zones.sort(key=lambda x: x[0])
    return settings_lines, zones, surfaces, removed


def bake_zones(ini_path: str, res_dir: str, clean_ini: bool = True) -> None:
    lz_path = os.path.join(res_dir, "SA-zones.ini.lz")
    builtin_zones = []
    builtin_surfaces = {}
    if os.path.exists(lz_path):
        prev_text = lznt1_decompress(open(lz_path, "rb").read()).decode("ascii", errors="ignore")
        _, builtin_zones, builtin_surfaces, _ = parse_ini_sections(prev_text)

    ini_text = open(ini_path, "r", encoding="utf-8", errors="ignore").read()
    settings_lines, file_zones, file_surfaces, removed_ids = parse_ini_sections(ini_text)

    merged_surfaces = dict(builtin_surfaces)
    merged_surfaces.update(file_surfaces)

    merged_zones = []
    seen_raw = set()
    for zid, raw in builtin_zones:
        if zid in removed_ids:
            continue
        if raw not in seen_raw:
            seen_raw.add(raw)
            merged_zones.append(raw)
    for _, raw in file_zones:
        if raw not in seen_raw:
            seen_raw.add(raw)
            merged_zones.append(raw)

    # Keep only surfaces still referenced by active zones
    used_shapes = set()
    for raw in merged_zones:
        parts = raw.split(",")
        if len(parts) >= 11 and parts[10].strip().isdigit():
            sh = int(parts[10].strip())
            if sh != 0:
                used_shapes.add(sh)

    out_lines = ["[Zones]"]
    for idx, raw in enumerate(merged_zones, 1):
        out_lines.append(f"{idx}={raw}")
    if used_shapes:
        out_lines.append("")
        out_lines.append("[Surfaces]")
        for sh in sorted(used_shapes):
            if sh in merged_surfaces:
                out_lines.append(f"{sh}={merged_surfaces[sh]}")
    packed = ("\r\n".join(out_lines) + "\r\n").encode("ascii")
    blob = lznt1_compress(packed)
    with open(lz_path, "wb") as f:
        f.write(blob)
    print(
        f"[107] SA-zones.ini: {len(merged_zones)} zones, {len(used_shapes)} surfaces "
        f"({len(packed):,} -> {len(blob):,} bytes, {100.0 * len(blob) / len(packed):.1f}%)"
    )

    if clean_ini:
        while settings_lines and settings_lines[-1].strip() == "":
            settings_lines.pop()
        clean_text = "\r\n".join(settings_lines) + "\r\n"
        with open(ini_path, "wb") as f:
            f.write(clean_text.encode("ascii"))
        print(f"Cleaned {ini_path} to settings-only ({len(clean_text):,} bytes)")


def bake_roads(gta3_img_path: str, res_dir: str) -> None:
    """Extract all 64 GTA SA nodes*.dat vehicle road segments into res/SA-roads.bin.lz (STR1)."""
    nodes = {}
    navis = {}
    links = {}
    nlinks = {}
    with open(gta3_img_path, "rb") as f:
        _, count = struct.unpack("<4sI", f.read(8))
        entries = []
        for _ in range(count):
            off, sz1, _, name = struct.unpack("<IHH24s", f.read(32))
            n = name.split(b"\x00", 1)[0].decode("ascii", "ignore").lower()
            if n.startswith("nodes") and n.endswith(".dat"):
                entries.append((int(n[5:-4]), off * 2048, sz1 * 2048))
        for area, off, sz in sorted(entries):
            f.seek(off)
            data = f.read(sz)
            n_nodes, n_veh, _, n_navi, n_links = struct.unpack_from("<5I", data, 0)
            pos = 20
            for nid in range(n_nodes):
                cx, cy, cz, _, adj_idx, _, _, width, _, flags = struct.unpack_from("<hhhhHHHBBI", data, pos + 8)
                adj_cnt = flags & 0xF
                water = (flags >> 7) & 1
                interior = (flags >> 11) & 1
                speed = (flags >> 12) & 3
                density = (flags >> 16) & 0xF
                special = (flags >> 20) & 0xF
                if nid < n_veh and not water and not interior:
                    nodes[(area, nid)] = (cx / 8.0, cy / 8.0, cz / 8.0, width, density, speed, special, adj_idx, adj_cnt)
                pos += 28
            for idx in range(n_navi):
                nx, ny, ta, ti, dx, dy, nw, fl1, _ = struct.unpack_from("<hhHHbbbBB", data, pos)
                navis[(area, idx)] = (nw, fl1 & 7, (fl1 >> 3) & 7)
                pos += 14
            links[area] = [struct.unpack_from("<HH", data, pos + 4 * i) for i in range(n_links)]
            pos += 4 * n_links + 768
            nlinks[area] = [
                (v >> 10, v & 0x3FF)
                for (v,) in (struct.unpack_from("<H", data, pos + 2 * i) for i in range(n_links))
            ]

    seen = set()
    segs = []
    for (area, nid), (x0, y0, z0, w0, den0, spd0, spc0, adj_idx, adj_cnt) in nodes.items():
        for k in range(adj_cnt):
            li = adj_idx + k
            if li >= len(links[area]):
                continue
            tb = links[area][li]
            if tb not in nodes:
                continue
            key = ((area, nid), tb) if (area, nid) < tb else (tb, (area, nid))
            if key in seen:
                continue
            seen.add(key)
            x1, y1, z1, w1, den1, spd1, spc1, _, _ = nodes[tb]
            dx, dy = x1 - x0, y1 - y0
            seg_len2 = dx * dx + dy * dy
            if seg_len2 < 0.25 or seg_len2 > 40000.0:
                continue
            na, ni = nlinks[area][li]
            left, right, nw = 1, 1, max(w0, w1)
            if (na, ni) in navis:
                nwidth, lL, rL = navis[(na, ni)]
                if lL + rL > 0:
                    left, right = lL, rL
                if nwidth > 0:
                    nw = nwidth
            total_lanes = max(1, min(4, left + right))
            one_way = 1 if (left == 0 or right == 0) else 0
            spd = max(spd0, spd1)
            den = max(den0, den1)
            if spc0 or spc1 or total_lanes == 1 or spd == 0 or den < 10:
                tier = 0
            elif spd >= 2 or (one_way and total_lanes >= 2):
                tier = 2
            else:
                tier = 1
            lane_w_dm = 42 if nw <= 0 else max(34, min(50, int(round((nw / 8.0) * 10.0))))
            flags_b = (total_lanes & 7) | ((tier & 3) << 3) | ((one_way & 1) << 5) | ((spd & 3) << 6)
            segs.append((
                int(round(x0 * 4.0)), int(round(y0 * 4.0)), int(round(z0 * 4.0)),
                int(round(x1 * 4.0)), int(round(y1 * 4.0)), int(round(z1 * 4.0)),
                flags_b, lane_w_dm,
            ))

    payload = bytearray()
    for s in segs:
        payload += struct.pack("<6hBB", *s)
    packed = b"STR1" + struct.pack("<II", len(segs), fnv1a_bytes(payload)) + bytes(payload)
    blob = lznt1_compress(packed)
    out_path = os.path.join(res_dir, "SA-roads.bin.lz")
    with open(out_path, "wb") as f:
        f.write(blob)
    t_cnt = [sum(1 for s in segs if ((s[6] >> 3) & 3) == t) for t in range(3)]
    print(
        f"[108] SA-roads.bin (STR1): {len(segs):,} segments (tier0={t_cnt[0]:,}, tier1={t_cnt[1]:,}, tier2={t_cnt[2]:,}), "
        f"{len(packed):,} -> {len(blob):,} bytes ({100.0 * len(blob) / len(packed):.1f}%)"
    )


def bake_tracks(tracks_bin_path: str, res_dir: str) -> None:
    """Merge SnowTrails-tracks.bin (STT1) into res/SA-tracks.bin.lz (RCDATA 108)."""
    lz_path = os.path.join(res_dir, "SA-tracks.bin.lz")
    segs = []
    seen = set()
    def add_blob(raw: bytes):
        if len(raw) < 12 or raw[:4] != b"STT1":
            raise ValueError("Invalid STT1 header")
        cnt, expected = struct.unpack_from("<II", raw, 4)
        payload = raw[12:]
        if len(payload) != cnt * 28 or fnv1a_bytes(payload) != expected:
            raise ValueError("STT1 size/checksum mismatch")
        for i in range(cnt):
            rec = payload[i * 28 : (i + 1) * 28]
            if rec not in seen:
                seen.add(rec)
                segs.append(rec)
    if os.path.exists(lz_path):
        add_blob(lznt1_decompress(open(lz_path, "rb").read()))
    add_blob(open(tracks_bin_path, "rb").read())
    payload = b"".join(segs)
    packed = b"STT1" + struct.pack("<II", len(segs), fnv1a_bytes(payload)) + payload
    blob = lznt1_compress(packed)
    with open(lz_path, "wb") as f:
        f.write(blob)
    print(f"[108] SA-tracks.bin (STT1): {len(segs):,} segments ({len(packed):,} -> {len(blob):,} bytes, {100.0 * len(blob) / len(packed):.1f}%)")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("height_dir", nargs="?", help="Directory containing the 6 .height files")
    parser.add_argument("--merge-cache", help="Optional SnowTrails-v1.cache to merge into SA-surveys.height")
    parser.add_argument("--merge-only", help="Merge SnowTrails-surveys.bin or SnowTrails-v1.cache into res/SA-surveys.height.lz (STS2)")
    parser.add_argument("--repack", action="store_true", help="Convert existing res/SA-surveys.height.lz to STS2 format")
    parser.add_argument("--bake-zones", help="Bake [Zones]+[Surfaces] from SnowTrails.ini into res/SA-zones.ini.lz and clean INI")
    parser.add_argument("--bake-tracks", help="Merge SnowTrails-tracks.bin into res/SA-tracks.bin.lz (RCDATA 108)")
    parser.add_argument("--bake-roads", help="Extract GTA SA vehicle road segments from gta3.img into res/SA-roads.bin.lz (STR1)")
    args = parser.parse_args()

    res_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), "res")
    os.makedirs(res_dir, exist_ok=True)

    did_action = False
    if args.bake_roads:
        bake_roads(args.bake_roads, res_dir)
        did_action = True
    if args.bake_tracks:
        bake_tracks(args.bake_tracks, res_dir)
        did_action = True

    if args.merge_only or args.repack:
        lz_path = os.path.join(res_dir, "SA-surveys.height.lz")
        raw = lznt1_decompress(open(lz_path, "rb").read())
        tiles = parse_surveys(raw)
        before = len(tiles)
        added = merge_runtime_cache(tiles, args.merge_only) if args.merge_only else 0
        packed = pack_surveys(tiles)
        blob = lznt1_compress(packed)
        with open(lz_path, "wb") as f:
            f.write(blob)
        if args.merge_only:
            print(f"Merged {added} new/improved tiles ({before} -> {len(tiles)} total)")
        print(f"[101] SA-surveys.height (STS2): {len(packed):,} -> {len(blob):,} bytes ({100.0 * len(blob) / len(packed):.1f}%)")
        did_action = True

    if args.bake_zones:
        bake_zones(args.bake_zones, res_dir, clean_ini=True)
        did_action = True

    if did_action and not args.height_dir:
        return 0

    if not args.height_dir:
        parser.error("Provide height_dir, --merge-only <cache>, or --bake-zones <ini>")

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

"""Build the SnowTrails D3D9 shaders on Windows, keeping compilation off the game thread."""
import ctypes as c
import json
from pathlib import Path
import struct
import sys
import time

folder = Path(__file__).resolve().parent
ptr = c.c_void_p
string = c.c_char_p
compile_shader = c.WinDLL("d3dcompiler_47.dll", winmode=0x800).D3DCompile
compile_shader.argtypes = [string, c.c_size_t, string, ptr, ptr, string, string,
                           c.c_uint, c.c_uint, c.POINTER(ptr), c.POINTER(ptr)]
compile_shader.restype = c.c_long


def take_blob(blob):
    if not blob.value:
        return b""
    table = c.cast(blob, c.POINTER(c.POINTER(ptr))).contents
    try:
        data = c.WINFUNCTYPE(ptr, ptr)(table[3])(blob)
        size = c.WINFUNCTYPE(c.c_size_t, ptr)(table[4])(blob)
        return c.string_at(data, size)
    finally:
        c.WINFUNCTYPE(c.c_ulong, ptr)(table[2])(blob)


def build(name, source, defines):
    code = (folder / (source + ".hlsl")).read_text().encode()
    if b"treadShade(" in code:
        code = (folder / "treadShader.hlsl").read_text().encode() + code
    macros = (string * (2 * len(defines) + 2))()
    for i, (key, value) in enumerate(defines.items()):
        macros[i*2], macros[i*2+1] = key.encode(), value.encode()
    vertex = name.endswith("VS")
    profile = b"vs_3_0" if vertex else b"ps_3_0"
    out, err = ptr(), ptr()
    status = compile_shader(code, len(code), name.encode(), macros, None, b"main",
                            profile, 1 << 15, 0, c.byref(out), c.byref(err))
    data, diagnostic = take_blob(out), take_blob(err)
    if status < 0 or not data:
        raise RuntimeError(name + " " + diagnostic.decode(errors="replace"))
    words = struct.unpack("<%dI" % (len(data)//4), data)
    if words[0] != (0xfffe0300 if vertex else 0xffff0300) or words[-1] != 0xffff:
        raise ValueError(name)
    lines = ["{ static const DWORD code[] = {"]
    for i in range(0, len(words), 12):
        lines.append(",".join("0x%08x" % w for w in words[i:i+12]) + ",")
    kind = "Vertex" if vertex else "Pixel"
    lines.append("}; dev->Create%sShader(code, &%s); }" % (kind, name))
    return "\n".join(lines)


if __name__ == "__main__":
    start = time.perf_counter()
    target = Path(sys.argv[1])
    variants = json.loads((folder / "variants.json").read_text())
    output = [build(name, *args) for name, args in variants.items()]
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text("\n".join(output) + "\n")
    print("Compiled %d snow shaders in %.3f seconds" % (len(output), time.perf_counter()-start))

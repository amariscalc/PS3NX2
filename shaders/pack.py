"""Validate the two single-program UAM2 modules before embedding."""
import struct
from pathlib import Path


def validate(data, expected):
    if len(data) < 88 or len(data) > 16 * 1024 * 1024:
        raise ValueError("invalid module size")
    magic, header, ctrl, code, offset, count = struct.unpack_from("<6I", data)
    if (magic != 0x48534B44 or header != 24 or count != 1 or
            ctrl % 256 or not code or code % 256 or ctrl + code != len(data)
            or not header <= offset <= ctrl - 64):
        raise ValueError("invalid DKSH layout")
    stage, entry = struct.unpack_from("<II", data, offset)
    if stage != expected or entry >= code:
        raise ValueError("incorrect shader stage or entry point")


if __name__ == "__main__":
    lines = []
    for expected, stage in enumerate(("vert", "frag")):
        data = Path(f"build/{stage}.dksh").read_bytes()
        validate(data, expected)
        print(f"UAM2 {stage} OK ({len(data)} bytes)")
        lines.append(f"_Alignas(256) static const unsigned char {stage}[] = {{")
        for i in range(0, len(data), 24):
            lines.append(",".join(map(str, data[i:i+24])) + ",")
        lines.append("};")
    Path("build/triangle_data.h").write_text("\n".join(lines) + "\n")

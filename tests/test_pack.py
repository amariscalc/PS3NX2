"""Small synthetic fixtures for the host packaging step."""
import struct
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "shaders"))
from pack import validate

for stage in (0, 1):
    data = bytearray(512)
    struct.pack_into("<8I", data, 0, 0x48534B44, 24, 256, 256, 24, 1, stage, 0)
    validate(data, stage)
    for offset, value in [(0, 0), (8, 257), (12, 0), (16, 200), (20, 2),
                          (24, 1-stage), (28, 256)]:
        bad = data.copy()
        struct.pack_into("<I", bad, offset, value)
        try:
            validate(bad, stage)
        except ValueError:
            continue
        raise AssertionError((stage, offset))
print("PASS: DKSH stage, layout and entry validation")

#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Turns the test module into a stand-in for a firmware library: fake_module.py <MODULE.PRX> <out> <library> <function>
It checks which provider a title is linked to. No firmware is involved."""
import struct, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from gen_hle import nid
data = bytearray(Path(sys.argv[1]).read_bytes()); library = sys.argv[3].encode()
name = b"TestModule\0"; assert len(library) < len(name)
assert data.count(name) >= 1
data = data.replace(name, library.ljust(len(name), b"\0"))
old = struct.pack(">I", nid("module_mix")); assert data.count(old) == 1
Path(sys.argv[2]).write_bytes(data.replace(old, struct.pack(">I", nid(sys.argv[4]))))

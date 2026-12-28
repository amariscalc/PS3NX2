# RPCS3 upstream integration

The upstream source is pinned as a Git submodule. Initialize it with `git submodule update --init --recursive`. This is source integration only: the existing NRO does not link RPCS3. Keep upstream license notices intact. Before linking, implement and validate the Horizon platform backend, virtual memory, threading, LLVM dependencies and graphics support. Do not treat a desktop build as a Switch 2 build.

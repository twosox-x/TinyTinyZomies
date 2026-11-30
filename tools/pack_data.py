#!/usr/bin/env python3
"""Builds the sealed data.pak (config/, assets/, shaders/compiled) for a public build.

The pack is written by the native `ttz_pack` tool of a public build directory (C++: it shares the exact HMAC code
and the per-build key header with the game, which a separate Python implementation could not):
    tools/pack_data.py [BUILD_DIR] [OUT.pak]      (defaults: build-pack, BUILD_DIR/data.pak)
A BUILD_DIR configured with -DTTZ_PUBLIC_BUILD=ON is required (tools/package_public.sh does all of it).
"""
import os, subprocess, sys

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
build = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "build-pack")
out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(build, "data.pak")
subprocess.check_call(["cmake", "--build", build, "--target", "ttz_pack"])
exe = os.path.join(build, "ttz_pack.exe" if os.name == "nt" else "ttz_pack")
sys.exit(subprocess.call([exe, out, root]))

#!/usr/bin/env python3
"""Stage collected .gcda files into the mangled layout GCC -fprofile-use expects.

Usage: pgo_stage_gcda.py <build-dir> <stage-dir>

Collected profiles live next to their objects under the build dir (copied there by
pgo_collect.py from the training log's named paths). GCC with
-fprofile-use=<stage> -fprofile-prefix-path=<build> looks them up under
<stage>/D~/ps2/ps22switch/build/<build-dir-name>/ with '/' replaced by '#'
(observed from -Wmissing-profile diagnostics; the compile paths are absolute
D:/ps2/... on this host). Hard-links (falls back to copy) each .gcda.
"""
import os
import shutil
import sys

BUILD = sys.argv[1]
STAGE = sys.argv[2]
build_name = os.path.basename(os.path.normpath(BUILD))
os.makedirs(STAGE, exist_ok=True)

made = 0
for root, _dirs, files in os.walk(BUILD):
    for fn in files:
        if not fn.endswith('.gcda'):
            continue
        src = os.path.join(root, fn)
        if os.path.getsize(src) == 0:
            continue
        rel = os.path.relpath(src, BUILD).replace('\\', '/')
        mangled = rel.replace('/', '#')
        dst = os.path.join(STAGE, 'D~', 'ps2', 'ps22switch', 'build', build_name, mangled)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        if not os.path.exists(dst):
            try:
                os.link(src, dst)
            except OSError:
                shutil.copy2(src, dst)
            made += 1
print('staged', made, 'gcda under', STAGE)

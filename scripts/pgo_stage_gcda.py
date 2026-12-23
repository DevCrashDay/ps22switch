#!/usr/bin/env python3
"""Stage collected .gcda files into the mangled layout GCC -fprofile-use expects.

Usage: pgo_stage_gcda.py <build-dir> <stage-dir>

Collected profiles live next to their objects under the build dir (copied there by
pgo_collect.py from the training log's named paths). GCC with
-fprofile-use=<stage> -fprofile-prefix-path=<build> looks for them in <stage> itself, by
their path below the build dir with '/' replaced by '#' (since CMakeLists.txt gives the
prefix with backslashes, cc261a4; before that below <stage>/D~/...). A profile that is not
found is only a -Wmissing-profile warning: count those in the build's log.
Hard-links (falls back to copy) each .gcda.
"""
import os
import shutil
import sys

BUILD = sys.argv[1]
STAGE = sys.argv[2]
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
        dst = os.path.join(STAGE, mangled)
        if os.path.exists(dst):
            os.remove(dst)  # of an earlier recording
        try:
            os.link(src, dst)
        except OSError:
            shutil.copy2(src, dst)
        made += 1
print('staged', made, 'gcda under', STAGE)

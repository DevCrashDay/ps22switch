#!/usr/bin/env python3
"""Remove flow-inconsistent .gcda profiles from a staged PGO tree.

Usage: pgo_filter_profiles.py <use-build-log> <stage-dir>

Parses a GCC USE-build log for 'error: corrupted profile info' lines, maps each offending
.cpp back to its staged .gcda (mangled-name staging from pgo_stage_gcda.py), and deletes it.
Re-run the USE build until it exits 0; -fprofile-partial-training covers the excluded TUs.
Handles UTF-16 logs (PowerShell redirection) as well as UTF-8.
"""
import glob
import os
import re
import sys

log_path, stage = sys.argv[1], sys.argv[2]
raw = open(log_path, 'rb').read()
log = raw.decode('utf-16') if raw[:2] in (b'\xff\xfe', b'\xfe\xff') or b'\x00' in raw[:4096] else raw.decode(errors='replace')
bad = sorted(set(re.findall(r'(\S+\.cpp):\d+:\d+: error: corrupted', log)))
print('corrupted TUs:', bad)
removed = 0
for tu in bad:
    base = os.path.basename(tu)[:-4] + '.gcda'
    for p in glob.glob(stage + r'\**\*' + base, recursive=True):
        os.remove(p)
        removed += 1
        print('removed', p)
print('removed', removed, 'profiles')

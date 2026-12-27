#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Save & Apply restarts baresip when its accounts, its configuration or its line map changed (issue #13: a corrected SIP
password was written, and baresip kept the old one). procd compares an instance's parameters, and the content of the files
named with `procd_set_param file`; baresip's command line never changes. So: every file the init script writes for baresip
is declared, in baresip's own instance, and the service tells dect-stubd to refuse a call while baresip does not run
(issue #14)."""
import os
import re
import sys

INIT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'openwrt', 'net', 'opendectcell', 'files',
                    'opendectcell.init')
failed = 0


def check(cond, what):
    global failed
    if not cond:
        failed += 1
        print('FAIL:', what)


with open(INIT, encoding='utf-8') as f:
    src = f.read()

inst = re.search(r'procd_open_instance baresip\n(.*?)procd_close_instance', src, re.S)
check(inst, 'there is a baresip instance')
declared = set()
if inst:
    for line in re.findall(r'^\s*procd_set_param file (.*)$', inst.group(1), re.M):
        declared |= set(re.findall(r'\$BS_DIR/(\w+)', line))
written = set(re.findall(r'>>?\s*"\$BS_DIR/(\w+)"', src))
check({'accounts', 'config', 'lines'} <= written, 'the files for baresip were found: %s' % sorted(written))
check(written == declared, 'written %s, declared to procd %s' % (sorted(written), sorted(declared)))

opts = re.search(r'^\s*options="(mask=[^$]*)\$\{(?:audio_opts|options)', src, re.M)
check(opts and 'bridgeonly' in opts.group(1).split(','), 'the service passes bridgeonly, before the user\'s options')

if failed:
    sys.exit(1)
print('test_sip_reload.py: ok')

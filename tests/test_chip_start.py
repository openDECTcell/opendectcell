#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The init script never boots the DECT chip while dect-stubd still runs. The functions are cut out of opendectcell.init
and run with stand-ins for procd, the modules, dect-fwload and the daemon, which takes a second to park after SIGTERM, as
the real one does. Found 2026-12-16: in cell mode, Save & Apply and cell_leave uploaded under the running daemon."""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
INIT = os.path.join(ROOT, 'openwrt', 'net', 'opendectcell', 'files', 'opendectcell.init')
failed = 0


def check(cond, what):
    global failed
    if not cond:
        failed += 1
        print('FAIL:', what)


with open(INIT, encoding='utf-8') as f:
    src = f.read()


def func(name):
    m = re.search(r'^%s\(\) \{\n.*?^\}\n' % re.escape(name), src, re.M | re.S)
    if not m:
        raise SystemExit('function %s not found in opendectcell.init' % name)
    return m.group(0)


lib = ''.join(func(n) for n in (
    'load_chip', 'chip_unhold', 'stubd_wait', 'park_guard', 'service_stopped', 'cell_stop_running', 'start_service',
    'cell_leave_config', 'cell_leave_restart', 'cell_leave', 'cell_leave_start'))

PRE = r'''
T=%(dir)s; ROLE=%(role)s; CONFIRMED=%(confirmed)d; STUCK=%(stuck)d
log() { echo "log $*" >> $T/events; }
ev() { if [ -e $T/alive ]; then echo "$* RUNNING"; else echo "$* stopped"; fi >> $T/events; }
pidof() { [ -e $T/alive ]; }
# procd: a delete sends SIGTERM and returns at once
term() { [ $STUCK = 1 ] || ( command sleep 1; rm -f $T/alive; [ $CONFIRMED = 1 ] && : > $T/run/parked ) >/dev/null 2>&1 & }
procd_kill() { [ -e $T/alive ] && term; return 0; }
stop() { procd_kill opendectcell; service_stopped; }
start() { start_service; }
restart() { stop; start; }
sleep() { command sleep 0.2; }
grep() { case "$*" in *%(dir)s/modules) return 0 ;; esac; command grep "$@"; }
insmod() { ev insmod; }
rmmod() { ev rmmod; }
fwload() { ev upload; }
uci_get() { case $2 in firmware_dir) eval "$1=$T/fw" ;; uart) eval "$1=/dev/null" ;; *) eval "$1=\$3" ;; esac; }
uci_ok() { return 0; }
config_load() { :; }
config_get() { case $3 in role) eval "$1=$ROLE" ;; *) eval "$1=\$4" ;; esac; }
config_get_bool() { case $3 in enabled) eval "$1=1" ;; *) eval "$1=\$4" ;; esac; }
uci() { case "$*" in *role=base*) ROLE=base ;; esac; }
fw_known() { return 0; }
console_claim() { :; }
rfpi_test() { return 1; }
ui_dir() { :; }
warm_chip() { :; }
reset_gpio() { echo 30; }
# what start_service does once the chip is up: the daemon runs
start_cell() { ev cell; : > $T/alive; }
overrides_write() { ev base; : > $T/alive; exit 0; }
CELL=/bin/true
fw_firstlevel=a; fw_secondlevel=b; uart=/dev/null; strap=1; dect_mode=0; factory_mtd=; factory_offset=0
reset_chip=x; reset_line=30
mkdir -p $T/run $T/fw $T/gpio/gpio30
: > $T/fw/a; : > $T/fw/b; : > $T/modules; : > $T/alive; echo b > $T/run/stub.second
'''


def run(action, role, confirmed=1, stuck=0):
    with tempfile.TemporaryDirectory() as d:
        body = lib.replace('/var/run/opendectcell', d + '/run').replace('/proc/modules', d + '/modules')
        body = body.replace('/usr/sbin/dect-fwload', 'fwload').replace('/sys/class/gpio', d + '/gpio')
        pre = PRE % {'dir': d, 'role': role, 'confirmed': confirmed, 'stuck': stuck}
        r = subprocess.run(['sh', '-c', pre + body + '\n' + action + '\nrc=$?\nwait\nexit $rc'],
                           capture_output=True, text=True, timeout=60)
        check(not r.stderr, '%s (%s): stderr %r' % (action, role, r.stderr))
        with open(d + '/events', encoding='utf-8') as f:
            ev = f.read().splitlines()
        return r.returncode, [e for e in ev if not e.startswith('log ')], [e for e in ev if e.startswith('log ')]


# the base keeps a chip whose park was confirmed, and boots it again after one that was not
check(run('restart', 'base')[1] == ['base stopped'], 'base restart: %r' % (run('restart', 'base'),))
got = run('restart', 'base', confirmed=0)
check(got[1] == ['upload stopped', 'base stopped'], 'base restart, park not confirmed: %r' % (got,))
# Save & Apply on a base does not touch the chip or the daemon before procd has compared the command lines
got = run('start', 'base')
check(got[1] == ['base RUNNING'], 'base reload: %r' % (got,))

# a cell boots the chip at every start, always after the daemon has gone
for action in ('restart', 'start'):
    for confirmed in (1, 0):
        got = run(action, 'cell', confirmed)
        check(got[1] == ['upload stopped', 'cell stopped'], 'cell %s, park confirmed=%d: %r' % (action, confirmed, got))
        check(bool(confirmed) != any('held in reset' in e for e in got[2]), 'cell %s: reset hold: %r' % (action, got))

# leaving cell mode: the same, and the base starts on a chip booted afresh
for action in ('cell_leave', 'cell_leave_start'):
    got = run(action, 'cell')
    check(got[1] == ['upload stopped', 'base stopped'], '%s: %r' % (action, got))

# a daemon that cannot be stopped: no upload under it
got = run('start', 'cell', stuck=1)
check(got[0] != 0 and got[1] == [] and any('did not stop' in e for e in got[2]), 'cell start, daemon stuck: %r' % (got,))

if failed:
    sys.exit(1)
print('test_chip_start.py: ok')

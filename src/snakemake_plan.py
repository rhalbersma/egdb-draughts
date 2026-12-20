#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

"""The plan of a per-material build, shared by the Snakefiles of thompson86 and tbgen (synthesis section 7.3).

Each engine reports, per material, its sizes and the memory a build needs at each rung of the memory ladder (its
`configure` command, estimated from its own data structures and calibrated against measured peaks). From that:

  - the memory budget: `--resources mem_mb=N` when given (Snakemake then never runs jobs whose claims exceed it
    together), else `config memory` (MiB, or 44G; 0: none), else `config mem_mb`, else 75 % of the physical memory
    (the rest for the page cache of finished files);
  - a job's claim: its rung-0 need if that fits the budget, else the whole budget, so that a big material waits for
    the whole machine instead of squeezing other jobs, and the engine takes the highest rung that fits its claim;
  - a job's priority: the critical path, its own work plus the longest chain of jobs that need it (0 to 1000), so that
    the long chains of the DAG start first;
  - the check: a material that needs more than the budget even at its lowest rung fails the workflow before any job
    runs, since it could only run over the budget (config mem_check=0 turns the check off).
"""

import functools
import os
import subprocess
import sys


def memory_budget_mb(workflow, config):
    if 'mem_mb' in workflow.global_resources:
        v = workflow.global_resources['mem_mb']
        return int(getattr(v, 'value', v))                 # Snakemake 9 wraps a resource in an object
    total_mb = physical_memory_mb()
    if 'memory' in config:                                 # MiB, or 512M, 44G, 1T; 0: no budget (the whole memory)
        mb = parse_memory_mb(config['memory'])
        return mb if mb > 0 else total_mb
    if 'mem_mb' in config:
        return int(config['mem_mb'])
    return int(total_mb * 0.75)


def physical_memory_mb():
    """the physical memory in MiB: sysconf on Linux and macOS, GlobalMemoryStatusEx on Windows"""
    if sys.platform == 'win32':
        import ctypes

        class MemoryStatus(ctypes.Structure):
            _fields_ = [('length', ctypes.c_ulong), ('load', ctypes.c_ulong)] + \
                       [(k, ctypes.c_ulonglong) for k in ('total_phys', 'avail_phys', 'total_page_file', 'avail_page_file',
                                                          'total_virtual', 'avail_virtual', 'avail_extended_virtual')]
        m = MemoryStatus()
        m.length = ctypes.sizeof(m)
        if not ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m)):
            raise OSError('GlobalMemoryStatusEx failed: give config memory=...')
        return m.total_phys // 2**20
    return os.sysconf('SC_PHYS_PAGES') * os.sysconf('SC_PAGE_SIZE') // 2**20


def parse_memory_mb(v):
    """a memory setting in MiB: a plain number is MiB (as VMware, QEMU -m, chesstb --mem); M, G or T scale it"""
    s = str(v).strip().upper().removesuffix('IB').removesuffix('B')
    scale = {'M': 1, 'G': 1024, 'T': 1024 * 1024}
    if s and s[-1] in scale:
        return int(float(s[:-1]) * scale[s[-1]])
    return int(s)


def load_plan(command):
    """material name -> slots, positions, groups, max_group, rung0, rung1 (MB), from the engine's `plan` command"""
    out = subprocess.run(command, capture_output=True, text=True, check=True).stdout
    plan = {}
    for line in out.splitlines():
        if not line or line.startswith('#'):
            continue
        f = line.split('\t')
        plan[f[0]] = dict(slots=int(f[1]), positions=int(f[2]), groups=int(f[3]), max_group=int(f[4]),
                          rung0=int(f[5]), rung1=int(f[6]))
    return plan


def claim_mb(p, budget):
    """rung 0 if it fits the budget, else the whole budget (the engine then takes a lower rung if it has one)"""
    return p['rung0'] if p['rung0'] <= budget else budget


def priorities(plan, deps):
    """critical path per material: its positions plus the longest chain of materials that need it, scaled to 0..1000;
    deps: material name -> the names of the materials it needs"""
    users = {m: [] for m in plan}
    for m, ds in deps.items():
        for d in ds:
            if d in users and m in plan:
                users[d].append(m)

    @functools.lru_cache(maxsize=None)
    def rank(m):
        return plan[m]['positions'] + max((rank(u) for u in users[m]), default=0)

    top = max((rank(m) for m in plan), default=1) or 1
    return {m: int(1000 * rank(m) / top) for m in plan}


def criticality(plan, deps):
    """per material, the longest chain of work that passes through it (the materials it needs, itself, the materials
    that need it) as a fraction of the longest chain of the run: 1 on the critical path. With unlimited cores the run
    still takes as long as its longest chain, so the jobs on it are the ones worth running on many cores."""
    users = {m: [] for m in plan}
    for m, ds in deps.items():
        for d in ds:
            if d in users and m in plan:
                users[d].append(m)

    @functools.lru_cache(maxsize=None)
    def after(m):
        return plan[m]['positions'] + max((after(u) for u in users[m]), default=0)

    @functools.lru_cache(maxsize=None)
    def before(m):
        return plan[m]['positions'] + max((before(d) for d in deps.get(m, []) if d in plan), default=0)

    longest = max((after(m) for m in plan), default=1) or 1
    return {m: (before(m) + after(m) - plan[m]['positions']) / longest for m in plan}, longest


def check_budget(plan, budget, config):
    """raise if any material needs more than the budget at its lowest rung (rung 1), unless config mem_check=0"""
    over = sorted((min(p['rung0'], p['rung1']), m) for m, p in plan.items() if min(p['rung0'], p['rung1']) > budget)
    if over and str(config.get('mem_check', '1')) != '0':
        worst = ', '.join(f'{m} ({mb:,} MB)' for mb, m in reversed(over[-5:]))
        raise ValueError(f'{len(over)} materials need more than the memory budget of {budget:,} MB even at rung 1: '
                         f'{worst}. Give more memory (--resources mem_mb, or EGDB_MEMORY in a database project, config memory), '
                         f'a finer granularity, or config mem_check=0 to run over the budget anyway.')


def report(plan, budget, claim):
    """one line for the log: how many materials fit at rung 0, how many need a lower rung, the largest needs"""
    fit = sum(p['rung0'] <= budget for p in plan.values())
    lower = sum(p['rung0'] > budget >= p['rung1'] for p in plan.values())
    over = sum(min(p['rung0'], p['rung1']) > budget for p in plan.values())
    big = max(plan, key=lambda m: plan[m]['rung0'])
    return (f'plan: {len(plan)} materials, budget {budget:,} MB: {fit} at rung 0, {lower} at rung 1, {over} over the budget '
            f'even at rung 1; largest {big} (rung 0 {plan[big]["rung0"]:,} MB, rung 1 {plan[big]["rung1"]:,} MB, claim '
            f'{claim(plan[big]):,} MB)')

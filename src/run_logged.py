#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

# A Snakemake job's command, logged: in Python, so that the rule's shell line means the same to bash and to cmd.exe
# (Snakemake's shell on Windows without bash).
#
#   python run_logged.py <log> [--env NAME=VALUE]... [--touch <file>] -- <command> [<argument>...]
#
# Runs the command with NAME=VALUE added to its environment, its output and errors to <log>. On success it touches
# <file>, if given. On failure it writes <log> with .fail for .log: the date and time, "exit <status>" and the last 5
# lines of the log; and exits with the command's status (128 + the signal for a command killed by one, as a shell
# says). The .fail file of an earlier attempt is removed first, so that only the latest attempt counts.

import datetime
import os
import subprocess
import sys


def fail_path(log):
    return (log[:-len('.log')] if log.endswith('.log') else log) + '.fail'


def tail(path, n):
    with open(path, 'rb') as f:
        lines = f.read().decode(errors='replace').splitlines()
    return lines[-n:]


def main(argv):
    if len(argv) < 3 or '--' not in argv:
        sys.exit('usage: run_logged.py <log> [--env NAME=VALUE]... [--touch <file>] -- <command> [<argument>...]')
    split = argv.index('--')
    log, options, command = argv[0], argv[1:split], argv[split + 1:]
    env, touch = dict(os.environ), None
    while options:
        option, value, options = options[0], options[1] if len(options) > 1 else None, options[2:]
        if option == '--env' and value and '=' in value:
            name, _, v = value.partition('=')
            env[name] = v
        elif option == '--touch' and value:
            touch = value
        else:
            sys.exit(f'run_logged.py: unknown option {option}')
    if not command:
        sys.exit('run_logged.py: no command')
    fail = fail_path(log)
    if os.path.exists(fail):
        os.remove(fail)
    with open(log, 'wb') as out:
        try:
            status = subprocess.run(command, stdout=out, stderr=subprocess.STDOUT, env=env).returncode
        except OSError as e:                    # no such program, not executable
            out.write(f'{command[0]}: {e.strerror}\n'.encode())
            status = 127
    if status < 0:
        status = 128 - status
    if status != 0:
        with open(fail, 'w') as f:
            f.write(datetime.datetime.now().strftime('%Y-%m-%d %H:%M:%S') + '\n')
            f.write(f'exit {status}\n')
            for line in tail(log, 5):
                f.write(line + '\n')
        sys.exit(status)
    if touch:
        with open(touch, 'a'):
            os.utime(touch)


if __name__ == '__main__':
    main(sys.argv[1:])

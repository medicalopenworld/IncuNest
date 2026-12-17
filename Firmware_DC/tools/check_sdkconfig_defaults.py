#!/usr/bin/env python3
"""Checks that every line of sdkconfig.defaults took effect in sdkconfig.

Kconfig drops, without an error, any option it does not know: a typo, an option
renamed by a new ESP-IDF version, or one that belongs to a component left out
of the build (MINIMAL_BUILD). The first IncuNest-DC build lost its PSRAM and
core dump settings that way. This script turns that silence into a failure.

Usage, after a build:  python check_sdkconfig_defaults.py <project dir>...
Exit code 0 if every default is present in the generated sdkconfig, 1 if not.
"""
import pathlib
import re
import sys

SET_RE = re.compile(r"^(CONFIG_[A-Za-z0-9_]+)=(.*)$")
UNSET_RE = re.compile(r"^# (CONFIG_[A-Za-z0-9_]+) is not set$")


def parse(path):
    """Returns {option: value}; value is None for '# CONFIG_X is not set'."""
    options = {}
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        match = SET_RE.match(line)
        if match:
            options[match.group(1)] = match.group(2)
            continue
        match = UNSET_RE.match(line)
        if match:
            options[match.group(1)] = None
    return options


def check(project):
    defaults_path = project / "sdkconfig.defaults"
    generated_path = project / "sdkconfig"
    if not generated_path.exists():
        print(f"ERROR: {generated_path} not found; build the project first")
        return False
    wanted = parse(defaults_path)
    actual = parse(generated_path)
    ok = True
    for option, value in wanted.items():
        if option not in actual:
            # An option explicitly unset in the defaults and absent from the
            # result is still "not set"; anything else was dropped.
            if value is None:
                continue
            print(f"ERROR: {project.name}: {option}={value} was ignored (option unknown to this build)")
            ok = False
        elif actual[option] != value:
            shown = "not set" if actual[option] is None else actual[option]
            print(f"ERROR: {project.name}: {option} is {shown}, sdkconfig.defaults asks for {value}")
            ok = False
    if ok:
        print(f"OK: {project.name}: {len(wanted)} options of sdkconfig.defaults in effect")
    return ok


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 1
    results = [check(pathlib.Path(arg)) for arg in argv[1:]]
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))

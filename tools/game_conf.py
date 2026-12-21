"""A game's core603.conf, as core603's Python tools read it.

core603's tools run from a game's folder (its root: the folder with
core603.conf, normally the current one) and take from that file what
they need to know of the game: its programs' names, its sets, the
EEPROMs its runs start from, the inputs that reach a race. The file is
shell syntax, KEY=value or KEY="value", one per line, # comments on their
own lines (bash sources it: tools/game_conf.sh).
"""
import os, shlex, sys


def find_root(start=None):
    d = os.path.abspath(start or os.getcwd())
    while True:
        if os.path.isfile(os.path.join(d, "core603.conf")):
            return d
        up = os.path.dirname(d)
        if up == d:
            return None
        d = up


def load(required=True, start=None):
    """The game's settings as a dict (ROOT = its folder); {} when there is
    none and required is False."""
    root = find_root(start)
    if root is None:
        if required:
            sys.exit("no core603.conf here or above: run core603's tools from a game's folder")
        return {}
    conf = {"ROOT": root}
    for n, line in enumerate(open(os.path.join(root, "core603.conf")), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        key, eq, value = line.partition("=")
        if not eq or not key.isidentifier():
            sys.exit(f"core603.conf:{n}: not KEY=value")
        words = shlex.split(value, comments=True)
        conf[key] = " ".join(words)
    return conf


def sets(conf):
    return conf.get("SETS", "").split()


def eeprom(conf, game):
    """The EEPROM a run of this set starts from (a path under ROOT), or None."""
    p = conf.get("EEPROM_" + game)
    return os.path.join(conf["ROOT"], p) if p else None

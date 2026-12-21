# A game's core603.conf, as core603's bash tools read it (sourced:
# `. "$(dirname "$0")/game_conf.sh"`, or ../game_conf.sh from tools/dev/).
# Leaves the shell in the game's folder (the one with core603.conf, here or
# above) with its keys set (tools/game_conf.py says what the file is), and
# CORE603 = core603's own folder (absolute).
CORE603=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
game_root=$PWD
while [ ! -f "$game_root/core603.conf" ] && [ "$game_root" != / ]; do game_root=$(dirname "$game_root"); done
[ -f "$game_root/core603.conf" ] || { echo "no core603.conf here or above: run core603's tools from a game's folder" >&2; exit 1; }
cd "$game_root" || exit 1
. ./core603.conf
unset game_root
# the EEPROM a run of set $1 starts from (empty: none)
game_eeprom() { local v="EEPROM_$1"; echo "${!v:-}"; }
# the game's environment variable $1 (e.g. KEYSTORE: CAB603_KEYSTORE with ENV_PREFIX=CAB603)
game_env() { local v="${ENV_PREFIX}_$1"; echo "${!v:-}"; }

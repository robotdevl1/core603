# One check at a time in a game's folder: the check scripts clear and fill the
# same folders under out/. Sourced from the game's folder, before the first is
# cleared; a second check waits here for the first (an hour at most). The lock
# is flock's on out/check.lock, let go when the script and its programs end,
# however they end: the file stays and means nothing by itself. Its text: who
# had it last. A check started by a check goes under the first's lock.
# (Cab603's and Reel603's regress.sh have these lines themselves.)
if [ "${CHECK_LOCK_HELD:-}" != "$PWD" ]; then
  mkdir -p out
  exec 9>>out/check.lock
  if ! flock -n 9; then
    echo "another check runs in this folder, waiting for it: $(cat out/check.lock)" >&2
    flock -w 3600 9 || { echo "still running after an hour: given up" >&2; exit 3; }
  fi
  echo "$0 $*, pid $$, since $(date '+%F %T')" > out/check.lock
  export CHECK_LOCK_HELD=$PWD
fi

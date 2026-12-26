#!/bin/sh
# setuid-watch.sh - start a setuid-root program and look at its credentials
# while it waits for a password. Usage: setuid-watch.sh [nnp|strace]
# "nnp": start the program under no_new_privs (setpriv);
# "strace": start it under a tracer without CAP_SYS_PTRACE.
PROG=${PROG:-/usr/bin/su}

if [ ! -u "$PROG" ]; then
	echo "skip: $PROG is not setuid" >&2
	exit 0
fi

WRAP=""
[ "$1" = "nnp" ] && WRAP="setpriv --no-new-privs"
[ "$1" = "strace" ] && WRAP="strace -o /dev/null"

# stdin is a pipe that stays open for 2 seconds: su waits for a password.
( sleep 2 ) | $WRAP "$PROG" root -c true 2>/dev/null &
sleep 0.5
PID=$(pgrep -n -x "$(basename "$PROG")")
echo "pid $PID: $(ls -l "$PROG" | cut -d' ' -f1,3,4) $PROG"
grep -E '^(Uid|Gid|CapPrm|CapEff|NoNewPrivs)' "/proc/$PID/status"
wait

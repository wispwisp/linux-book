#!/bin/sh
# Run the chapter 12 examples and check that they behave as the text says.
set -eu
cd "$(dirname "$0")"
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }

# race: lock incq never loses updates; plain ++ on several CPUs usually does
out=$($B/race lock 4 200000)
echo "$out" | grep -q 'lost=0 ' || fail "race lock: $out"
out=$($B/race plain 1 200000)
echo "$out" | grep -q 'lost=0 ' || fail "race plain 1 thread: $out"
out=$($B/race plain 4 2000000)
echo "$out" | grep -Eq 'lost=[1-9]' || fail "race plain 4 threads lost nothing: $out"

# atomcost: format only, the numbers depend on the machine
out=$($B/atomcost 2)
echo "$out" | grep -Eq '^lock add, one shared variable +[0-9.]+ ns +[0-9.]+ ns$' \
	|| fail "atomcost: shared row"

# spin: every algorithm must make progress and keep the data consistent
for m in tas ttas ticket; do
	out=$($B/spin $m 2 200)
	echo "$out" | grep -Eq "^$m +threads=2 acquisitions=[1-9][0-9]* " || fail "spin $m: $out"
done

# sb: with a full barrier both loads can never return 0
for m in mfence lockadd; do
	out=$($B/sb $m 1000000)
	echo "$out" | grep -q 'r0=0,r1=0: 0 ' || fail "sb $m: $out"
done
out=$($B/sb none 100000)
echo "$out" | grep -q '^none   rounds=100000 ' || fail "sb none: $out"

# rcutoy: RCU and rwlock never show a freed (poisoned) config
for m in rcu rwlock; do
	out=$($B/rcutoy $m 2 300)
	echo "$out" | grep -q ' bad_reads=0$' || fail "rcutoy $m: $out"
done

echo "chapter 12 examples: OK"

#!/bin/sh
# Checks the claims of chapter 21 that can be verified without root.
# Modules are only built (make all), never loaded. All traffic is loopback.
set -e
B=build

# sockfd: a socket is an S_IFSOCK inode of sockfs, /proc/net/tcp knows it by
# that inode, and SO_RCVBUF is doubled by the kernel.
$B/sockfd > $B/sockfd.txt
grep -q 'S_ISSOCK=1' $B/sockfd.txt
grep -q 'SO_PROTOCOL=6 (IPPROTO_TCP=6)' $B/sockfd.txt
grep -q 'setsockopt(SO_RCVBUF, 10000) -> getsockopt = 20000' $B/sockfd.txt
grep -q '^/proc/net/tcp: local=0100007F:.* st=0A ' $B/sockfd.txt

# truesize: a one-byte datagram costs 960 bytes of receive buffer, and the
# queue stops growing at sk_rcvbuf.
$B/truesize > $B/truesize.txt
grep -Eq '^ +1 +960 ' $B/truesize.txt
grep -q 'dropped [1-9]' $B/truesize.txt

# backlog: the accept queue holds backlog + 1 connections, the rest wait
# in SYN_SENT because their SYNs are dropped.
$B/backlog 3 8 > $B/backlog.txt
grep -q 'accept queue 4 of max 3' $B/backlog.txt
[ "$(grep -c ESTABLISHED $B/backlog.txt)" -eq 4 ]
[ "$(grep -c SYN_SENT $B/backlog.txt)" -eq 4 ]

# tcpwin: with a receiver that does not read, both windows drop to zero and
# the data sits in both queues; after draining the window reopens.
$B/tcpwin > $B/tcpwin.txt
grep -A2 'receiver does not read' $B/tcpwin.txt | grep -q 'snd_wnd=0 '
grep -A2 'receiver does not read' $B/tcpwin.txt | grep -q 'rcv_wnd=0 '
grep -A1 'after draining' $B/tcpwin.txt | grep -q 'SIOCOUTQ=0 '

# tcpbulk: loopback MSS is 65483 (MTU 65536), no retransmissions, and the
# receive buffer grows through autotuning.
$B/tcpbulk 64 > $B/tcpbulk.txt
grep -q 'snd_mss=65483 ' $B/tcpbulk.txt
grep -q 'retrans=0' $B/tcpbulk.txt
awk '/^receiver:/ { exit !($NF > $(NF-2)) }' $B/tcpbulk.txt

cat $B/sockfd.txt $B/truesize.txt $B/backlog.txt $B/tcpwin.txt $B/tcpbulk.txt
echo "test: OK"

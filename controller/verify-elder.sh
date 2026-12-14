#!/bin/sh
# Read-only acceptance check. The serial path must be free.
set -eu
ssh elder 'set -eu
cd "$HOME/rtlpg-m1"
export RTLSIM_OVS="$HOME/mco/ovs" MCO_BOARD="$HOME/mco/ovs/boards/keeplink_kp_9000_9xhpml_v1_2.json" PYTHONPATH="$HOME/mco/rtlpg-tests/net/hardware"
systemctl is-active rtlpgd
systemctl is-enabled rtlpgd
id=$(sudo -n sed -n "s/^SWITCH_MAC=//p" /etc/rtlpgd.conf | tr -d :)
status=$(sudo -n cat "/run/rtlpgd/$id")
printf "%s\n" "$status"
echo "$status" | grep -qx state=online
test "$(echo "$status" | sed -n "s/^checkins=//p")" -ge 2
test "$(sudo -n stat -c "%a:%s" "/var/lib/rtlpgd/switches/$id/passkey")" = 600:32
python3 verify.py
out=$(python3 "$HOME/ser.py" -w .8 "get state.controller" "get state.sched.task.ctrl")
echo "$out"
echo "$out" | grep -q "status online"
echo "$out" | grep -q "peer $(cat /sys/class/net/enp3s0/address)"
test "$(grep -c "MII Status: up" /proc/net/bonding/bond0)" -eq 3'

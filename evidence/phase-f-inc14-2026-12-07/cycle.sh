#!/bin/bash
# One cycle: flash the C6 app, record its console from right after the flash,
# save-wear 1 KiB x 600 over HTTP, uptime and reset reason every 10 s.
source "$HOME/esp-idf/export.sh" >/dev/null 2>&1
cd <repo> || exit 1
D=<scratch>
n=$1
(cd build-esp32c6 && python -m esptool --chip esp32c6 -p <uart> -b 460800 write_flash @flash_args) > $D/flash_$n.log 2>&1
echo "$(date +%H:%M:%S) cycle $n flash exit $? $(grep -c verified $D/flash_$n.log) verified"
PYTHONPATH=. python3 $D/record.py <uart> 420 $D/console_cycle$n.log &
rec=$!
state() { curl -s -m 5 http://<board>/api/runtime | python3 -c "import json,sys; d=json.load(sys.stdin); print('uptime_s', d['uptime_ms']//1000, 'reset', d.get('reset_reason'), 'heap_min', d.get('heap_min'))" 2>/dev/null || echo "no answer"; }
for i in $(seq 1 30); do s=$(state); [ "$s" != "no answer" ] && break; sleep 2; done
echo "$(date +%H:%M:%S) cycle $n up: $s"
( for i in $(seq 1 36); do echo "$(date +%H:%M:%S) $(state)"; sleep 10; done ) > $D/poll_cycle$n.log &
poll=$!
python3 -m prg32 esp32c6 save-wear --url http://<board> --timeout 20 --size 1024 --writes 600 --out $D/wear_cycle$n.json > $D/wear_cycle$n.log 2>&1
echo "$(date +%H:%M:%S) cycle $n save-wear exit $?: $(grep -E 'OK\]|ERROR|board ' $D/wear_cycle$n.log | tr '\n' ' ' | cut -c1-300)"
wait $poll
wait $rec
echo "$(date +%H:%M:%S) cycle $n console: $(grep -a -c . $D/console_cycle$n.log) lines; boots $(grep -a -c 'ESP-ROM' $D/console_cycle$n.log); resets: $(grep -a -o 'rst:0x[0-9a-f]* ([A-Z_]*)\|last reset: [A-Z_]*' $D/console_cycle$n.log | tr '\n' ' ')"

#!/bin/bash
# save-wear 1 KiB x 600 on the C6, repeated; uptime and heap before and after each run.
source "$HOME/esp-idf/export.sh" >/dev/null 2>&1
cd <repo> || exit 1
D=<scratch>
up() { curl -s -m 8 http://<board>/api/runtime | python3 -c "import json,sys; d=json.load(sys.stdin); print('uptime_s', d['uptime_ms']//1000, 'heap_free', d.get('heap_free'), 'heap_min', d.get('heap_min'))" 2>/dev/null || echo "runtime unreachable"; }
for i in $(seq 1 ${1:-8}); do
  echo "$(date +%H:%M:%S) run $i start: $(up)"
  python3 -m prg32 esp32c6 save-wear --url http://<board> --timeout 20 --size 1024 --writes 600 --out $D/wear_$i.json > $D/wear_$i.log 2>&1
  echo "$(date +%H:%M:%S) run $i exit $?: $(tail -1 $D/wear_$i.log | cut -c1-150)"
  echo "$(date +%H:%M:%S) run $i end: $(up)"
done

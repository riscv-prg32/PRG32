U=$1; k(){ curl -s -m5 -X POST -d "{\"action\":\"press\",\"keys\":[$1],\"hold_ms\":${2:-200}}" $U/api/key >/dev/null; sleep ${3:-1}; }
sleep 12; k '"START"' 200 3; for i in 1 2 3 4 5 6 7 8; do k '"A"' 200 1.5; done; k '"UP"' 8000 9; k '"LEFT"' 5000 6; k '"UP"' 8000 9

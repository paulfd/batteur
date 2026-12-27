#!/bin/bash
# Check that the standalone application opens its window and handles its events,
# which is when it saves the session.

set -e

app="$1"
if [ ! -x "$app" ]; then
  echo "Usage: $0 <executable>" >&2
  exit 1
fi

case "$(uname -s)" in
  Darwin) session="$HOME/Library/Application Support/paulfd/batteur/standalone.session" ;;
  Linux) session="${XDG_CONFIG_HOME:-$HOME/.config}/paulfd/batteur/standalone.session" ;;
  *) session="$(cygpath "$APPDATA")/paulfd/batteur/standalone.session" ;;
esac
if [ -e "$session" ]; then
  echo "There is a session already, which this would replace: $session" >&2
  exit 1
fi

tmp_dir="$(mktemp -d)"
tmp_beat="$tmp_dir/check-standalone.json"
echo '{"name":"Smoke","bpm":120,"signature":[4,4],"parts":[{"name":"Main","sequence":{"bars":1,"notes":[[0,0.25,36,0.8]]}}]}' > "$tmp_beat"
"$app" "$tmp_beat" &
pid=$!
trap 'kill $pid 2> /dev/null || true; rm -rf "$tmp_dir" "$session"' EXIT

for _ in $(seq 30); do
  sleep 1
  if ! kill -0 $pid 2> /dev/null; then
    echo "The application quit" >&2
    exit 1
  fi
  if grep -q "$(basename "$tmp_beat")" "$session" 2> /dev/null; then
    sleep 3 # drawing the window
    kill -0 $pid
    echo "The application works"
    exit 0
  fi
done
echo "The application did not save its session" >&2
exit 1

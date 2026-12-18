#!/usr/bin/env bash

STATS="$HOME/.config/sketchybar/helpers/sys_stats"
MODE_FILE="/tmp/.sketchybar_ram_mode"

if [ "$SENDER" = "mouse.clicked" ]; then
  CURRENT_MODE="$(cat "$MODE_FILE" 2>/dev/null)"
  if [ "$CURRENT_MODE" = "pct" ]; then
    echo "full" > "$MODE_FILE"
  elif [ "$CURRENT_MODE" = "full" ]; then
    echo "gb" > "$MODE_FILE"
  else
    echo "pct" > "$MODE_FILE"
  fi
fi

[ -x "$STATS" ] && exec "$STATS" bar

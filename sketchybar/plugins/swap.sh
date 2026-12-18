#!/usr/bin/env bash

STATS="$HOME/.config/sketchybar/helpers/sys_stats"
MODE_FILE="/tmp/.sketchybar_swap_mode"

if [ "$SENDER" = "mouse.clicked" ]; then
  CURRENT_MODE="$(cat "$MODE_FILE" 2>/dev/null)"
  if [ "$CURRENT_MODE" = "full" ]; then
    echo "used" > "$MODE_FILE"
  else
    echo "full" > "$MODE_FILE"
  fi
fi

[ -x "$STATS" ] && exec "$STATS" bar

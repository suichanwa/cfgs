#!/usr/bin/env bash
sketchybar --bar hidden=toggle
STATUS=$(sketchybar --query bar | /usr/bin/jq -r .hidden 2>/dev/null)
if [ "$STATUS" = "on" ]; then
    yabai -m config top_padding 0
else
    yabai -m config top_padding 34
fi

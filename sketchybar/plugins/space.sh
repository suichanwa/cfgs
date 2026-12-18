#!/usr/bin/env bash

# Query all spaces once and batch-update space.1..10 in a single sketchybar call
SPACES_JSON="$(yabai -m query --spaces 2>/dev/null)"
[ -z "$SPACES_JSON" ] && exit 0

args=()
while IFS= read -r line; do
  args+=("$line")
done < <(printf '%s\n' "$SPACES_JSON" | jq -r '
  (reduce .[] as $s ({}; .[$s.index | tostring] = $s)) as $map |
  [range(1; 11) | . as $i | ($map[$i | tostring] // {}) as $s |
    "--set", "space.\($i)",
    "background.drawing=\(if ($s."is-visible" // false) then "on" else "off" end)",
    "icon.highlight=\(if (($s.windows // []) | length) > 0 then "on" else "off" end)",
    "label.highlight=\(if (($s.windows // []) | length) > 0 then "on" else "off" end)"
  ] | .[]' 2>/dev/null)

[ "${#args[@]}" -gt 0 ] && sketchybar "${args[@]}"

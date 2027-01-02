#!/usr/bin/env bash
# The start script's message boxes, with stand-ins for zenity and kdialog (runs in Git Bash too):
#   tools/linux/say-test.sh
# zenity reads its text as markup, so the script must escape it; kdialog and the terminal get it as it is.
set -u
script="$(cd "$(dirname "$0")/../.." && pwd)/packaging/linux/OutRun Online Arcade.sh"
bash -n "$script" || exit 1
work="$(mktemp -d)"; trap 'rm -rf "$work"' EXIT
mkdir "$work/zenity" "$work/kdialog"
for tool in zenity kdialog; do
  printf '#!/usr/bin/env bash\nprintf "%%s\\n" "$@" > "%s/got"\n' "$work" > "$work/$tool/$tool"
  chmod +x "$work/$tool/$tool"
done
eval "$(sed -n '/^have_desktop() /p; /^say() /,/^}/p' "$script")"
TITLE="OutRun Online Arcade" LAUNCHER="" LAST_ERROR="" DISPLAY=:0 base="$PATH" failed=0
check() {  # what, wanted, got
  if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "WRONG $1"; printf '  wanted: %s\n  got:    %s\n' "$2" "$3"; failed=1; fi
}
text='No default.xex in this folder:\n/home/j/Games & <old> "é" 100%/a b'
plain="$(printf '%b' "$text")"
marked=$'No default.xex in this folder:\n/home/j/Games &amp; &lt;old&gt; "é" 100%/a b'

PATH="$work/zenity:$base"; say error "$text"
check "zenity: escaped" "--text=$marked" "$(sed -n '/^--text=/,$p' "$work/got")"
check "zenity: kind" "--error" "$(sed -n 2p "$work/got")"
say msgbox "Plain text."
check "zenity: plain text unchanged, msgbox is info" "--info --text=Plain text." "$(grep -e '^--info' -e '^--text' "$work/got" | paste -sd' ')"
check "RecompLauncher's reason isn't escaped" "$(printf '%s' "$plain" | tr '\n' ' ')" "$(say error "$text"; printf '%s' "$LAST_ERROR")"
PATH="$work/kdialog:$base"; say error "$text"
check "kdialog: as it is" "$plain" "$(sed -n '4,$p' "$work/got")"
DISPLAY="" WAYLAND_DISPLAY=""
check "terminal: as it is" "$TITLE: $plain" "$(say error "$text" 2>&1)"
exit "$failed"

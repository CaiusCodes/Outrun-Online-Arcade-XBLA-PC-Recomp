#!/usr/bin/env bash
# OutRun Online Arcade PC - Linux launcher.
#
# First run (or --setup): imports the game files from your own Xbox 360
# OutRun Online Arcade package (title ID 58410968) into resources/assets, then
# starts the game. Later runs start the game at once.
#
#   "./OutRun Online Arcade.sh"                     start (import first if needed)
#   "./OutRun Online Arcade.sh" --setup [package]   import again (from <package>, or pick one)
#   "./OutRun Online Arcade.sh" --package <package> import from <package> if needed, then start
#   "./OutRun Online Arcade.sh" --assets <folder>   import from files already extracted
#                                                   (a folder holding default.xex)
#   "./OutRun Online Arcade.sh" --update            install the latest release from GitHub (the
#                                                   game's Check for Updates > Update), then start
#   "./OutRun Online Arcade.sh" --add-courses [copy]
#                                                   add the extra courses from your own copy: the
#                                                   folder of OutRun 2006: Coast 2 Coast for PC, or an
#                                                   original Xbox disc image of it or of OutRun 2 (from
#                                                   <copy>, or pick one). In the game: Help & Options >
#                                                   Extra Courses
#   "./OutRun Online Arcade.sh" --remove-courses outrun2|scud-daytona|all
#   "./OutRun Online Arcade.sh" --list-courses
#   "./OutRun Online Arcade.sh" --prepare --game=<package or folder>
#                                                   RecompLauncher (recomplauncher.json): import with
#                                                   no window, "progress <0..1> <text>" lines, a wrong
#                                                   pick as "wrong-input game <reason>" and exit 1;
#                                                   exit 0 at once when already imported
#   "./OutRun Online Arcade.sh" --play              RecompLauncher: start; exit 75 when the game files
#                                                   are not imported, 76 when resources/outrun is missing
# Other arguments go to the game (for example --fullscreen=true).
#
# Steam Deck / Steam: add this file as a non-Steam game. No Proton is needed.

set -u
HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
RES="$HERE/resources"
ASSETS="$RES/assets"
GAME="$RES/outrun"
TITLE="OutRun Online Arcade"
# The supported build's default.xex (title update 0.0.1.5, as the Windows setup checks).
XEX_SHA256="1e97c08af72dd19f674a03da1b7dc15c8825ec2283f985d71dcc92b97b6775f0"
MARKER=".outrun-import-ok"

have_desktop() { [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]; }

LAUNCHER=""   # prepare / play: RecompLauncher, no windows (recomplauncher.json)
LAST_ERROR=""
say() {  # message box when a desktop is there, else the terminal
  local kind="$1"; shift
  LAST_ERROR="$(printf '%b' "$*" | tr '\n' ' ' | sed 's/  */ /g; s/ $//')"
  if [ -n "$LAUNCHER" ]; then printf '%s: %b\n' "$TITLE" "$*" >&2; return; fi
  if have_desktop && command -v kdialog >/dev/null 2>&1; then
    kdialog --title "$TITLE" "--$kind" "$(printf '%b' "$*")" 2>/dev/null && return
  elif have_desktop && command -v zenity >/dev/null 2>&1; then
    [ "$kind" = msgbox ] && kind=info  # (kdialog's name for it)
    # (zenity reads the text as markup: a <, > or & in it, as in a folder's name, would leave the box empty)
    zenity --title="$TITLE" "--$kind" --no-wrap \
      --text="$(printf '%b' "$*" | sed 's/&/\&amp;/g; s/</\&lt;/g; s/>/\&gt;/g')" 2>/dev/null && return
  fi
  printf '%s: %b\n' "$TITLE" "$*" >&2
}

pick_package() {  # file chooser; prints the chosen path
  if have_desktop && command -v kdialog >/dev/null 2>&1; then
    kdialog --title "Select your OutRun Online Arcade Xbox 360 package" --getopenfilename "$HOME" 2>/dev/null
  elif have_desktop && command -v zenity >/dev/null 2>&1; then
    zenity --title="Select your OutRun Online Arcade Xbox 360 package" --file-selection 2>/dev/null
  fi
}

# An STFS package (LIVE / PIRS / CON) whose title ID is 58410968.
is_outrun_package() {
  [ -f "$1" ] || return 1
  local magic tid
  magic="$(head -c 4 "$1" 2>/dev/null)"
  case "$magic" in LIVE|PIRS|"CON ") ;; *) return 1 ;; esac
  tid="$(od -An -tx1 -j 0x360 -N 4 "$1" 2>/dev/null | tr -d ' \n')"
  [ "$tid" = "58410968" ]
}

find_package() {  # an OutRun package in the usual places (files over 100 MB, two levels deep)
  local dir f
  for dir in "$HERE" "$HERE/.." "$HOME/Downloads" "$HOME/Desktop" "$HOME"; do
    [ -d "$dir" ] || continue
    while IFS= read -r -d '' f; do
      if is_outrun_package "$f"; then echo "$f"; return 0; fi
    done < <(find "$dir" -maxdepth 2 -type f -size +100M -print0 2>/dev/null)
  done
  return 1
}

# Moves a checked staging folder into place as resources/assets (the old one kept until then).
install_assets() {
  local staging="$1" got
  got="$(sha256sum "$staging/default.xex" 2>/dev/null | cut -d' ' -f1)"
  if [ "$got" != "$XEX_SHA256" ]; then
    rm -rf "$staging"
    say error "This package holds a different build of OutRun Online Arcade (default.xex does not match).\nThis version supports title update 0.0.1.5."
    return 1
  fi
  : > "$staging/$MARKER"
  rm -rf "$ASSETS.previous"
  [ -d "$ASSETS" ] && mv "$ASSETS" "$ASSETS.previous"
  mv "$staging" "$ASSETS" && rm -rf "$ASSETS.previous"
  echo "$TITLE: game files imported." >&2
}

import_package() {
  local pkg="$1" staging="$RES/.assets-import"
  if ! is_outrun_package "$pkg"; then
    say error "This is not the OutRun Online Arcade package (title ID 58410968):\n$pkg"
    return 1
  fi
  if ! command -v python3 >/dev/null 2>&1; then
    say error "Importing needs Python 3 (python3), which was not found."
    return 1
  fi
  rm -rf "$staging"; mkdir -p "$staging"
  echo "$TITLE: importing from $pkg ..." >&2
  if ! python3 "$RES/extract_stfs.py" "$pkg" "$staging" >&2; then
    rm -rf "$staging"
    say error "The package could not be read. Check that it is complete and try again."
    return 1
  fi
  install_assets "$staging"
}

import_folder() {  # files already extracted (for example from the Windows version's resources/assets)
  local src="$1" staging="$RES/.assets-import"
  if [ ! -f "$src/default.xex" ]; then
    say error "No default.xex in this folder:\n$src"
    return 1
  fi
  rm -rf "$staging"; mkdir -p "$staging"
  echo "$TITLE: copying game files from $src ..." >&2
  if ! cp -a "$src"/. "$staging"/; then
    rm -rf "$staging"
    say error "The files could not be copied from:\n$src"
    return 1
  fi
  rm -f "$staging/$MARKER"
  install_assets "$staging"
}

# --update: download, check and install the latest release (resources/outrun_update.py, which
# replaces only the program files: never resources/assets, resources/userdata or the player's
# settings), with a progress window when zenity is there, then start the game, updated or not.
# The game's Check for Updates > Update starts this and closes itself.
run_update() {
  if [ "${RECOMPLAUNCHER:-0}" != 0 ] && [ -n "${RECOMPLAUNCHER:-}" ]; then
    say error "RecompLauncher keeps OutRun Online Arcade up to date. Check for updates there."
    return 1
  fi
  if ! command -v python3 >/dev/null 2>&1; then
    say error "Updating needs Python 3 (python3), which was not found."
    return 1
  fi
  if [ ! -f "$RES/outrun_update.py" ]; then
    say error "resources/outrun_update.py is missing. Download the new release and extract it over this folder."
    return 1
  fi
  exec 9>"$RES/.update.lock"
  if command -v flock >/dev/null 2>&1 && ! flock -n 9; then
    say error "An update is already running."
    exec 9>&-
    return 1
  fi
  local result log
  result="$(mktemp)" || { exec 9>&-; return 1; }
  mkdir -p "$RES/logs"; log="$RES/logs/update.log"
  echo "== $(date) update from v$(cat "$RES/version.txt" 2>/dev/null)" >> "$log"
  python3 "$RES/outrun_update.py" install "$HERE" > "$result" 2>> "$log" &
  local pid=$!
  if command -v zenity >/dev/null 2>&1 && have_desktop; then
    # Only this feeder ends if the window is closed; the install itself carries on.
    while kill -0 "$pid" 2>/dev/null; do
      grep '^progress ' "$result" | tail -n 1 | sed -E 's/^progress ([0-9]+) (.*)$/\1\n# \2/'
      sleep 0.3
    done | zenity --progress --title="$TITLE" --text="Updating OutRun Online Arcade..." --percentage=0 \
             --auto-close --no-cancel --width=420 2>/dev/null
  else
    echo "$TITLE: updating..." >&2
  fi
  wait "$pid"
  grep -v '^progress ' "$result" >> "$log"
  local outcome
  outcome="$(grep -E '^(done|current|error) ' "$result" | tail -n 1)"
  rm -f "$result"
  exec 9>&-
  case "$outcome" in
    done*) echo "$TITLE: updated to v${outcome#done }." >&2 ;;
    current*) say msgbox "OutRun Online Arcade is up to date (v${outcome#current })." ;;
    error*) say error "The update did not work: ${outcome#error }.\nThe game starts as it was." ;;
    *) say error "The update did not work (details: resources/logs/update.log).\nThe game starts as it was." ;;
  esac
  return 0
}

# --add-courses without a copy: asks for the kind and for the folder or file; prints the chosen path.
pick_courses() {
  local ask="Optional. Add courses from your own copy of either game. PlayStation 2 and PSP versions aren't supported." kind=""
  local pc="Coast 2 Coast, PC folder: 15 OutRun 2 courses, reverse courses and 21 songs"
  local xbox="Coast 2 Coast, Xbox .iso: 15 OutRun 2 courses and reverse courses (its songs play on Windows only)"
  local or2="OutRun 2, Xbox .iso: 4 Scud Race and 3 Daytona courses, 2 songs"
  if have_desktop && command -v kdialog >/dev/null 2>&1; then
    kind="$(kdialog --title "$TITLE" --geometry 850x260 --menu "$ask" folder "$pc" c2c-image "$xbox" or2-image "$or2" 2>/dev/null)"
    case "$kind" in
      folder) kdialog --title "Select the folder that has Stage and Scripts in it" --getexistingdirectory "$HOME" 2>/dev/null ;;
      *-image) kdialog --title "Select your disc image" --getopenfilename "$HOME" "Disc images (*.iso *.ISO *.xiso)" 2>/dev/null ;;
    esac
  elif have_desktop && command -v zenity >/dev/null 2>&1; then
    kind="$(zenity --list --title="$TITLE" --text="$ask" --column=kind --column=copy --hide-column=1 --print-column=1 \
              --hide-header --width=760 --height=280 folder "$pc" c2c-image "$xbox" or2-image "$or2" 2>/dev/null)"
    case "$kind" in
      folder) zenity --title="Select the folder that has Stage and Scripts in it" --file-selection --directory 2>/dev/null ;;
      *-image) zenity --title="Select your disc image" --file-selection 2>/dev/null ;;
    esac
  fi
}

# The course commands: the game program does the work itself (docs/LINUX-COURSES.md), with no game
# window. In a terminal it writes there; started from the desktop there is a progress window (zenity),
# and closing or cancelling that stops the work, which then changes nothing.
run_courses() {
  # (the list is for reading or for another program: never in a message box)
  if [ -t 1 ] || ! have_desktop || [ "$1" = --list-courses ]; then "$GAME" "$@"; return; fi
  local result pid code outcome
  result="$(mktemp)" || return 1
  "$GAME" "$@" --courses-progress > "$result" &
  pid=$!
  if command -v zenity >/dev/null 2>&1; then
    while kill -0 "$pid" 2>/dev/null; do
      grep '^progress ' "$result" | tail -n 1 | sed -E 's/^progress ([0-9]+) (.*)$/\1\n# \2/' || break  # (window closed)
      sleep 0.3
    done 2>/dev/null | zenity --progress --title="$TITLE" --text="..." --percentage=0 --auto-close --width=480 2>/dev/null ||
      kill -TERM "$pid" 2>/dev/null
  fi
  wait "$pid"; code=$?
  outcome="$(grep -E '^(done|error) ' "$result" | tail -n 1)"
  rm -f "$result"
  case "$outcome" in
    done*) say msgbox "${outcome#done }" ;;
    error*) say error "${outcome#error }" ;;
    *) say error "This did not work (exit code $code)." ;;
  esac
  return "$code"
}

setup=0 package="" folder="" update=0 courses=() pick=0
args=()
while [ $# -gt 0 ]; do
  case "$1" in
    --setup) setup=1; if [ $# -gt 1 ] && [ "${2#--}" = "$2" ]; then package="$2"; shift; fi ;;
    --package) package="${2:-}"; shift ;;
    --assets) folder="${2:-}"; shift ;;
    --update) update=1 ;;
    --add-courses)
      if [ $# -gt 1 ] && [ "${2#--}" = "$2" ]; then courses=(--add-courses "$2"); shift; else pick=1; fi ;;
    --remove-courses) courses=(--remove-courses "${2:-}"); shift ;;
    --add-courses=*|--remove-courses=*|--list-courses) courses=("$1") ;;
    --prepare) LAUNCHER=prepare ;;
    --play) LAUNCHER=play ;;
    --game=*) package="${1#--game=}" ;;
    --game) package="${2:-}"; shift ;;
    *) args+=("$1") ;;
  esac
  shift
done

# An update cut off half-way (power loss, killed): put the old program files back.
if [ "$update" = 0 ] && [ -d "$RES/.update" ] && command -v python3 >/dev/null 2>&1 &&
   [ -f "$RES/outrun_update.py" ]; then
  if ! command -v flock >/dev/null 2>&1 || flock -n "$RES/.update.lock" true 2>/dev/null; then
    python3 "$RES/outrun_update.py" recover "$HERE" >&2
  fi
fi

if [ ! -x "$GAME" ]; then
  say error "resources/outrun is missing. Extract the whole download again."
  [ -n "$LAUNCHER" ] && exit 76
  exit 1
fi

progress() { printf 'progress %s %s\n' "$1" "$2"; }
wrong_input() { printf 'wrong-input game %s\n' "$1"; exit 1; }
# resources/pc-settings.toml when missing: the game's own first line and defaults
# (src/pc_settings_store.cpp), so RecompLauncher's settings rows edit a file the game reads as its own.
write_display_settings() {
  [ -f "$RES/pc-settings.toml" ] && return
  printf '%s\n' "# OutRun PC display settings (gpu only once picked in Settings)." "fullscreen = false" \
    "resolution_scale = 1" "show_fps = false" "outrun_window_resolution = 0" "outrun_present_filter = 0" \
    "outrun_aspect = 0" "gpu_native_texture_filtering = 0" "gpu_native_msaa = 4" "color_saturation = 1.0" \
    "color_contrast = 1.0" "color_black_level = 0.0" "outrun_hud = 0" "outrun_frame_rate = 60" \
    "outrun_hud_position = 0" "outrun_reflections = 0" > "$RES/pc-settings.toml"
}
# resources/import-manifest.json: the file RecompLauncher waits for (prepare.done in recomplauncher.json,
# the same file the Windows setup leaves).
write_import_manifest() {
  printf '{\n  "title_id": "58410968",\n  "assets": "assets",\n  "default_xex_sha256": "%s"\n}\n' "$XEX_SHA256" \
    > "$RES/import-manifest.json"
}

# --prepare: RecompLauncher's setup step (no window, no questions).
if [ "$LAUNCHER" = prepare ]; then
  progress 0 "Checking your copy"
  [ -f "$RES/outrun.toml" ] || cp "$RES/defaults.toml" "$RES/outrun.toml"
  mkdir -p "$RES/userdata"
  if [ -f "$ASSETS/$MARKER" ] && { [ -z "$package" ] || [ -d "$package" ] || is_outrun_package "$package"; }; then
    write_display_settings; write_import_manifest; progress 1 "Already set up"; exit 0
  fi
  [ -n "$package" ] || wrong_input "Pick your OutRun Online Arcade package file, the folder that holds it, or its extracted folder with default.xex."
  [ -e "$package" ] || wrong_input "This file or folder can't be found: $package"
  if [ -d "$package" ]; then
    if [ -f "$package/default.xex" ]; then
      progress 0.1 "Copying game files"
      import_folder "$package" || wrong_input "${LAST_ERROR:-The game files could not be copied.}"
    else
      progress 0.02 "Looking for the package"
      found=""
      while IFS= read -r -d '' f; do
        if is_outrun_package "$f"; then found="$f"; break; fi
      done < <(find "$package" -maxdepth 3 -type f -size +100M -print0 2>/dev/null)
      [ -n "$found" ] || wrong_input "No OutRun Online Arcade package (title 58410968, version 0.0.1.5) was found in this folder."
      progress 0.1 "Unpacking your package"
      import_package "$found" || wrong_input "${LAST_ERROR:-The package could not be read.}"
    fi
  else
    progress 0.1 "Unpacking your package"
    import_package "$package" || wrong_input "${LAST_ERROR:-The package could not be read.}"
  fi
  write_display_settings; write_import_manifest
  progress 1 "Ready to play"
  exit 0
fi
# --play: start without asking anything; 75 when the game files are not imported.
if [ "$LAUNCHER" = play ] && [ ! -f "$ASSETS/$MARKER" ]; then
  echo "$TITLE: the game files are not imported yet." >&2
  exit 75
fi

# The game is built for x86-64-v2: it needs SSE4.2 and POPCNT (Intel Core i3/i5/i7
# from 2008 on, AMD FX / Ryzen and newer). On an older processor it would stop with
# an illegal instruction, so say so first. OUTRUN_SKIP_CPU_CHECK=1 skips this.
if [ "${OUTRUN_SKIP_CPU_CHECK:-0}" != 1 ] && [ -r /proc/cpuinfo ] && grep -q '^flags' /proc/cpuinfo; then
  flags=" $(grep -m1 '^flags' /proc/cpuinfo | cut -d: -f2) "
  missing=""
  case "$flags" in *" sse4_2 "*) ;; *) missing="SSE4.2" ;; esac
  case "$flags" in *" popcnt "*) ;; *) missing="${missing:+$missing and }POPCNT" ;; esac
  if [ -n "$missing" ]; then
    cpu="$(grep -m1 '^model name' /proc/cpuinfo | cut -d: -f2 | sed 's/^ *//')"
    say error "This processor is too old for OutRun Online Arcade.\n\nProcessor: ${cpu:-unknown}\nMissing: $missing instructions.\n\nThe game needs an x86-64 processor with SSE4.2 and POPCNT (x86-64-v2): Intel Core i3/i5/i7 (2008 or later) or AMD FX, Ryzen or newer."
    exit 1
  fi
fi

if [ "$pick" = 1 ]; then
  copy="$(pick_courses)"
  if [ -z "$copy" ]; then
    echo "$TITLE: no copy chosen. Name it: \"$HERE/OutRun Online Arcade.sh\" --add-courses <folder or disc image>" >&2
    exit 3
  fi
  courses=(--add-courses "$copy")
fi
if [ "${#courses[@]}" -gt 0 ]; then
  run_courses "${courses[@]}"
  exit
fi

if [ "$update" = 1 ]; then
  run_update
  # Start the game through the (possibly new) launcher script, without --update.
  exec "$HERE/OutRun Online Arcade.sh" ${args[@]+"${args[@]}"}
fi

if [ -n "$folder" ]; then
  import_folder "$folder" || exit 1
elif [ "$setup" = 1 ] || [ ! -f "$ASSETS/$MARKER" ]; then
  [ -n "$package" ] || package="$(find_package)" || package=""
  if [ -z "$package" ]; then
    say msgbox "First start: select your Xbox 360 OutRun Online Arcade package\n(title ID 58410968, title update 0.0.1.5). The package is never changed."
    package="$(pick_package)"
  fi
  if [ -z "$package" ]; then
    say error "No package selected. Start again with:\n\"$HERE/OutRun Online Arcade.sh\" --package <your package>"
    exit 3
  fi
  import_package "$package" || exit 1
fi

# On a Wayland desktop (KDE Plasma on the Steam Deck, GNOME...) draw through Wayland
# directly instead of Xwayland (GoldenEye's port: the picture froze every few seconds
# there in Deck desktop mode). Steam's Game Mode (gamescope) keeps X11. A
# SDL_VIDEO_DRIVER set by the player wins. NEEDS the SDK's Wayland surface
# (patches/sdk-deck-freeze.patch): without it the presenter finds no surface.
# UNVERIFIED for OutRun until measured (docs/DECK-FREEZE.md).
if [ -z "${SDL_VIDEO_DRIVER:-}" ] && [ -n "${WAYLAND_DISPLAY:-}" ] &&
   [ -z "${GAMESCOPE_WAYLAND_DISPLAY:-}" ] && [ "${XDG_CURRENT_DESKTOP:-}" != gamescope ]; then
  export SDL_VIDEO_DRIVER=wayland,x11
fi

# Settings start from the shipped defaults; saves and logs stay in resources/.
[ -f "$RES/outrun.toml" ] || cp "$RES/defaults.toml" "$RES/outrun.toml"
mkdir -p "$RES/userdata"

cd "$RES" || exit 1
exec "$GAME" ${args[@]+"${args[@]}"}

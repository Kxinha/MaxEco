#!/bin/sh
# The updater (data/update.sh) end to end, away from the desktop: a fake curl serves a fake
# release, fake pacman and pkexec only write down what they were asked, the Qt window runs
# offscreen and answers by itself, notifications go to a fake notify-send, and HOME, the cache
# and D-Bus are throwaway ones. Nothing is installed and nothing reaches the running session.
#   tests/t_update.sh [build/update-dialog]     (MAXECO_TEST_SHOTS=DIR keeps the window pictures)
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
DIALOG=$(realpath "${1:-$HERE/build/update-dialog}" 2>/dev/null || echo /nonexistent)
SCRIPT=$HERE/data/update.sh
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
fails=0
ok() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; fails=$((fails + 1)); fi; }

# only the tools the updater uses, so a kdialog or zenity on this machine is never picked
mkdir -p "$T/bin" "$T/fix" "$T/run" "$T/shots"
chmod 700 "$T/run"
for t in sh sed awk grep sort tail head find mktemp sha256sum readlink dirname cut tr mkfifo \
         kill chmod mkdir rm uname cat cp mv sleep printf echo env; do
    p=$(command -v "$t") && [ -x "$p" ] && ln -sf "$p" "$T/bin/$t"
done
cat >"$T/bin/curl" <<'EOF'
#!/bin/sh
out= w= url=
while [ $# -gt 0 ]; do
    case $1 in -o) out=$2; shift ;; -w) w=$2; shift ;; --max-time) shift ;; http*) url=$1 ;; esac
    shift
done
echo "$url" >>"$FAKE_LOG"
case $url in
    https://raw.githubusercontent.com/Kxinha/MaxEco/main/packages/VERSION) echo "$FAKE_NEW" ;;
    https://gitlab.com/kxinha/MaxEco/-/raw/main/packages/VERSION) echo "$FAKE_GL" ;;
    https://raw.githubusercontent.com/Kxinha/MaxEco/main/packages/*|https://gitlab.com/kxinha/MaxEco/-/raw/main/packages/*) [ -f "$FAKE_FIX/${url##*/}" ] && cp "$FAKE_FIX/${url##*/}" "$out" || exit 22 ;;
    *) exit 22 ;;
esac
EOF
cat >"$T/bin/notify-send" <<'EOF'
#!/bin/sh
for a; do last=$a; done
echo "$last" >>"$FAKE_NOTES"
case " $* " in *" -A "*) echo go ;; esac
EOF
# pacman owns /usr/bin/maxeco, -U only leaves a mark; pkexec runs it as is
printf '#!/bin/sh\ncase $1 in -Qqo) exit 0 ;; -U) echo "$3" >"$FAKE_MARK" ;; esac\n' >"$T/bin/pacman"
printf '#!/bin/sh\nexec "$@"\n' >"$T/bin/pkexec"
chmod 755 "$T/bin/curl" "$T/bin/notify-send" "$T/bin/pacman" "$T/bin/pkexec"

PKG=maxeco-9.9.9-1-x86_64.pkg.tar.zst
echo "not a real package" >"$T/fix/$PKG"
(cd "$T/fix" && sha256sum "$PKG" >SHA256SUMS)

# run NAME NEWEST ANSWER DIALOG [STATE]: one updater run as the tray menu starts it
run() {
    rm -f "$T/mark"
    : >"$T/curl.log"; : >"$T/notes"
    rm -f "$T/cache/maxeco/update-check"
    env -i PATH="$T/bin" HOME="$T/home" XDG_CACHE_HOME="$T/cache" XDG_RUNTIME_DIR="$T/run" LANG="${8:-C.UTF-8}" REAL_DIALOG="$DIALOG" TEXT_LOG="$T/text.log" \
        DBUS_SESSION_BUS_ADDRESS="unix:path=$T/no-bus" QT_QPA_PLATFORM=offscreen \
        UPDATE_DIALOG_ANSWER="$3" UPDATE_DIALOG_SHOT="$T/shots/$1" MAXECO_DIALOG="$4" \
        FAKE_LOG="$T/curl.log" FAKE_NOTES="$T/notes" FAKE_FIX="$T/fix" FAKE_NEW="$2" FAKE_GL="${6:-$2}" FAKE_MARK="$T/mark" \
        sh "$SCRIPT" ${7:-} 1.4.0 /usr/bin/maxeco >/dev/null 2>&1
    rc=$?
    # the progress window lives on for a moment after the script ends
    i=0
    while [ $i -lt 50 ] && [ -n "${5:-}" ] && [ ! -f "$T/shots/$1-$5.png" ]; do sleep 0.2; i=$((i + 1)); done
    sleep 0.6
}

if [ -x "$DIALOG" ] && "$DIALOG" >/dev/null 2>&1; [ $? = 2 ]; then
    run new 9.9.9 yes "$DIALOG" done
    ok "$([ $rc = 10 ] && echo 0)" "new version: installed, ends with 10 (got $rc)"
    ok "$(grep -q "$PKG" "$T/mark" 2>/dev/null && echo 0)" "new version: pacman -U got the checked download"
    for s in ask busy done; do ok "$([ -s "$T/shots/new-$s.png" ] && echo 0)" "new version: $s window shown"; done
    ok "$([ -s "$T/notes" ] && echo 1 || echo 0)" "new version: no notification while the window shows it"

    # Capture the actual window text and progress stream under a Portuguese locale.
    cat >"$T/bin/record-dialog" <<'EOF'
#!/bin/sh
echo "$*" >> "$TEXT_LOG"
if [ "$1" = progress ]; then
    tee -a "$TEXT_LOG" | "$REAL_DIALOG" "$@"
else
    exec "$REAL_DIALOG" "$@"
fi
EOF
    chmod +x "$T/bin/record-dialog"
    ln -s "$(command -v tee)" "$T/bin/tee"
    run open 1.4.0 yes "$T/bin/record-dialog" done 9.9.9 --open pt_BR.UTF-8
    for text in 'Update available' '--yes Update now --no Later' 'Updating MaxEco' 'Downloading 9.9.9' 'Installing…' 'MaxEco 9.9.9 is installed'; do
        ok "$(grep -Fq -- "$text" "$T/text.log" && echo 0)" "English under pt_BR: $text"
    done
    ok "$([ $rc = 10 ] && [ -f "$T/shots/open-ask.png" ] && echo 0)" "Qt on open offers newer GitLab build"
    ok "$(grep -q 'raw.githubusercontent.com/.*/VERSION' "$T/curl.log" && grep -q 'gitlab.com/.*/SHA256SUMS' "$T/curl.log" && echo 0)" "both sources checked, GitLab selected"
    run gh 9.9.9 yes "$DIALOG" done bad --auto
    ok "$([ $rc = 10 ] && [ -f "$T/shots/gh-ask.png" ] && echo 0)" "daily Qt update works when GitLab returns invalid data"
    run quiet 1.4.0 yes "$DIALOG" "" 1.3.0 --open
    ok "$([ $rc = 0 ] && [ ! -e "$T/shots/quiet-info.png" ] && [ ! -f "$T/mark" ] && echo 0)" "no nag on launch if current"
    run wrong 9.9.8 yes "$DIALOG" fail 9.9.8 --open
    ok "$([ $rc = 1 ] && [ ! -f "$T/mark" ] && echo 0)" "version mismatch rejected"
    run later 9.9.9 no "$DIALOG"
    ok "$([ $rc = 0 ] && [ ! -f "$T/mark" ] && echo 0)" "Later: nothing installed (got $rc)"
    ok "$(grep -q SHA256SUMS "$T/curl.log" && echo 1 || echo 0)" "Later: nothing downloaded"

    run same 1.4.0 yes "$DIALOG"
    ok "$([ $rc = 0 ] && [ -s "$T/shots/same-info.png" ] && echo 0)" "up to date: info window (got $rc)"

    printf '%064d  %s\n' 0 "$PKG" >"$T/fix/SHA256SUMS"
    run bad 9.9.9 yes "$DIALOG" fail
    ok "$([ $rc = 1 ] && [ ! -f "$T/mark" ] && echo 0)" "wrong SHA256: nothing installed, ends with 1 (got $rc)"
    ok "$([ -s "$T/shots/bad-fail.png" ] && echo 0)" "wrong SHA256: the progress window turns into the error"
    (cd "$T/fix" && sha256sum "$PKG" >SHA256SUMS)
else
    echo "Qt window tests skipped: no update-dialog (build it with Qt 6 Widgets installed)"
fi

# without the Qt window (and no kdialog or zenity): notifications only, still installs
run plain 9.9.9 yes /nonexistent
ok "$([ $rc = 10 ] && [ -f "$T/mark" ] && echo 0)" "no Qt window: installed through the notification (got $rc)"
ok "$(grep -q 'Downloading 9.9.9' "$T/notes" && grep -q 'Version 9.9.9 is installed' "$T/notes" && echo 0)" \
    "no Qt window: download and installed notifications"

[ -z "${MAXECO_TEST_SHOTS:-}" ] || { mkdir -p "$MAXECO_TEST_SHOTS" && cp "$T"/shots/*.png "$MAXECO_TEST_SHOTS"/ 2>/dev/null; }
if [ $fails = 0 ]; then echo "updater: all passed"; else echo "updater: $fails failed"; exit 1; fi

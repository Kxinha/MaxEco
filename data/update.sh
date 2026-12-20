#!/bin/sh
# Looks for a new package of MaxEco, offers it and installs it. The tray icon
# runs this: from its menu, and once a day with --auto (quiet unless there is
# something new).
#
#   update.sh [--auto|--open] VERSION PROGRAM
#
#   VERSION  the version that is running      PROGRAM  path of the running tray icon
#
# The download must match the SHA256SUMS of the selected mirror, otherwise nothing is
# touched. Ends with 10 when a new version was installed and the tray icon has to
# start again.
set -u

APP="MaxEco" PKG="maxeco" ICON="maxeco"
GITHUB="Kxinha/MaxEco" GITLAB="kxinha/MaxEco"

auto=no
case "${1:-}" in
    --auto) auto=yes; shift ;;  # daily in the tray
    --open) auto=open; shift ;; # every explicit opening of the window
esac
pt=no
case "${LC_ALL:-${LC_MESSAGES:-${LANG:-}}}" in pt*) pt=yes ;; esac
github="https://raw.githubusercontent.com/$GITHUB/updates"
gitlab="https://gitlab.com/$GITLAB/-/raw/updates"
have="${1:?version}" program="${2:?program}"

cache="${XDG_CACHE_HOME:-$HOME/.cache}/$PKG"
tmp=
trap '[ -z "$tmp" ] || rm -rf "$tmp"' EXIT
trap 'exit 1' INT TERM HUP
trap '' PIPE    # a progress window closed early must not stop the update

has() { command -v "$1" >/dev/null 2>&1; }

# The windows are update-dialog, a small Qt program installed next to this script
# (lib/maxeco/update-dialog). Without it (no Qt 6) kdialog, zenity or a notification.
here=$(dirname "$(readlink -f "$0" 2>/dev/null || echo "$0")")
dialog=${MAXECO_DIALOG:-$here/update-dialog}
[ -x "$dialog" ] || dialog=
prog=   # the progress window, while it is open

# qt MODE HEADING TEXT [--option value]...: 0 = yes or OK, 1 = no, anything else = not shown
qt() {
    [ -n "$dialog" ] || return 9
    m=$1 h=$2 t=$3
    shift 3
    "$dialog" "$m" --app "$APP" --icon "$ICON" --desktop "$PKG" --heading "$h" --text "$t" "$@" </dev/null >/dev/null 2>&1
}
showing() { [ -n "$prog" ] && kill -0 "$prog" 2>/dev/null; }
# one line for the progress window: no tabs, line breaks as \n
flat() { printf '%s' "$1" | tr '\t' ' ' | awk 'NR > 1 { printf "\\n" } { printf "%s", $0 }'; }

note() { has notify-send && notify-send -a "$APP" -i "$ICON" "$APP" "$1" >/dev/null 2>&1; }

say() { # say HEADING TEXT: a message that needs no answer
    if showing; then
        printf 'done %s\t%s\n' "$1" "$(flat "$2")" >&3
        return
    fi
    if [ "$auto" = no ]; then
        qt info "$1" "$2"
        case $? in 0|1) return ;; esac
        if has kdialog; then kdialog --title "$APP" --icon "$ICON" --msgbox "$1. $2" >/dev/null 2>&1; return; fi
        if has zenity; then zenity --info --title="$APP" --no-markup --text="$1. $2" >/dev/null 2>&1; return; fi
    fi
    note "$1. $2"
}

die() { # die TEXT [HEADING]
    h=${2:-The update did not finish}
    if showing; then
        printf 'fail %s\t%s\n' "$h" "$(flat "$1")" >&3
        exit 1
    fi
    qt error "$h" "$1"
    case $? in
        0|1) ;;
        *)  if has kdialog; then kdialog --title "$APP" --icon "$ICON" --error "$1"
            elif has zenity; then zenity --error --title="$APP" --no-markup --text="$1" 2>/dev/null
            else note "$1"; fi >/dev/null 2>&1 ;;
    esac
    exit 1
}

ask() { # Update now or Later
    if [ "$pt" = yes ]; then
        qt ask "Atualização disponível" "O $APP $new está disponível. Você usa a versão $have." \
            --from "$have" --to "$new" --yes "Atualizar agora" --no "Mais tarde"
    else
        qt ask "Update available" "$APP $new is out. You have $have." --from "$have" --to "$new" \
            --yes "Update now" --no Later
    fi
    case $? in 0) return 0 ;; 1) return 1 ;; esac
    if has kdialog; then
        kdialog --title "$APP" --icon "$ICON" --yes-label "Update now" --no-label Later --yesno "$1" >/dev/null 2>&1
    elif has zenity; then
        zenity --question --title="$APP" --no-markup --ok-label="Update now" --cancel-label=Later --text="$1" >/dev/null 2>&1
    elif ! has notify-send; then
        return 1
    else
        [ "$(notify-send -a "$APP" -i "$ICON" -t 20000 -A "go=Update now" "$APP" "$1" 2>/dev/null)" = go ]
    fi
}

# The window that stays open while the new version downloads and installs; step TEXT
# changes its line. Without it, one notification says the download started.
progress() {
    heading="Updating $APP" downloading="Downloading $new…"
    if [ "$pt" = yes ]; then heading="Atualizando o $APP"; downloading="Baixando $new…"; fi
    if [ -n "$dialog" ] && mkfifo "$tmp/progress" 2>/dev/null; then
        "$dialog" progress --app "$APP" --icon "$ICON" --desktop "$PKG" --heading "$heading" \
            --text "$downloading" --from "$have" --to "$new" <"$tmp/progress" >/dev/null 2>&1 &
        prog=$!
        exec 3>"$tmp/progress"
    else
        note "Downloading $new."
    fi
}
step() { if showing; then printf 'text %s\n' "$1" >&3; fi; }

# Read both update branches concurrently. A missing or stale mirror cannot
# hide a newer version. No executable code is taken from the version file.
fetch_version() {
    curl -fsSL --proto '=https' --max-time 12 --max-filesize 128 "$1/VERSION" >"$2" 2>/dev/null || : >"$2"
}

latest() {
    fetch_version "$github" "$tmp/github" &
    gh_pid=$!
    fetch_version "$gitlab" "$tmp/gitlab" &
    gl_pid=$!
    wait "$gh_pid"
    wait "$gl_pid"
    grep -hEx '[0-9]{1,6}\.[0-9]{1,6}\.[0-9]{1,6}' "$tmp/github" "$tmp/gitlab" | sort -V | tail -1
}

# arch, deb, rpm, appimage or home: how this copy got here
kind() {
    if [ -n "${APPIMAGE:-}" ] && [ -f "$APPIMAGE" ] && [ -n "${APPDIR:-}" ]; then
        case "$program" in "$APPDIR"/*) echo appimage; return ;; esac
    fi
    case "$program" in
        /usr/*)
            if has pacman && pacman -Qqo "$program" >/dev/null 2>&1; then echo arch
            elif has dpkg && dpkg -S "$program" >/dev/null 2>&1; then echo deb
            elif has rpm && rpm -qf "$program" >/dev/null 2>&1; then echo rpm
            else echo none; fi ;;
        *) echo home ;;
    esac
}

pattern() {
    case "$1" in
        arch) echo 'maxeco-[0-9.]+-[0-9]+-x86_64\.pkg\.tar\.zst' ;;
        deb) echo 'maxeco_[0-9.]+-[0-9]+_amd64\.deb' ;;
        rpm) echo 'maxeco-[0-9.]+-[0-9]+\.x86_64\.rpm' ;;
        *) echo '$^' ;;
    esac
}

as_root() {
    has pkexec || die "pkexec (polkit) is not installed, so the update cannot ask for the password."
    pkexec "$@" >"$tmp/log" 2>&1 </dev/null
    case $? in
        0) ;;
        126|127) die "The password was not given, nothing was changed." ;;
        *) die "The package manager gave an error:
$(tail -n 5 "$tmp/log")" ;;
    esac
}

put() { # put KIND FILE
    case "$1" in
        arch) as_root pacman -U --noconfirm "$2" ;;
        deb) as_root apt-get install -y "$2" ;;
        rpm)
            if has rpm-ostree && [ -e /run/ostree-booted ]; then
                as_root rpm-ostree install -y "$2"
                say "$APP $new is ready" "Restart the computer to use it."
                exit 0
            elif has dnf; then as_root dnf install -y "$2"
            elif has zypper; then as_root zypper --non-interactive install --allow-unsigned-rpm "$2"
            else as_root yum install -y "$2"; fi ;;
        *) die "This copy was not installed by a package. Use the package installer from https://github.com/$GITHUB" ;;
    esac
}

main() {
    if [ "$auto" = yes ]; then
        # once a day, also when the tray icon is started many times
        [ -z "$(find "$cache/update-check" -mmin -1200 2>/dev/null)" ] || exit 0
    fi
    if ! has curl; then
        [ "$auto" != no ] || die "curl is not installed, so the update cannot be downloaded." "Could not check for updates"
        exit 1
    fi
    tmp=$(mktemp -d) || exit 1
    new=$(latest)
    if [ -z "$new" ]; then
        [ "$auto" != no ] || die "Is the internet working? GitHub and GitLab did not answer." "Could not check for updates"
        exit 1
    fi
    mkdir -p "$cache" && : >"$cache/update-check"
    if [ "$(printf '%s\n%s\n' "$have" "$new" | sort -V | tail -n 1)" = "$have" ]; then
        [ "$auto" != no ] || say "You have the latest version" "$APP $have is the newest release."
        exit 0
    fi
    ask "$APP $new is out. You have $have." || exit 0

    kind=$(kind)
    [ "$kind" != none ] || die "This copy was not installed by a package, so it cannot update itself.
Use the package installer from https://github.com/$GITHUB"
    chmod 755 "$tmp" || die "No room for the download."
    progress
    file=
    for base in "$github" "$gitlab"; do
        if [ "$base" = "$github" ]; then source=github; else source=gitlab; fi
        grep -Fxq "$new" "$tmp/$source" || continue
        curl -fsSL --proto '=https' --max-time 30 -o "$tmp/SHA256SUMS" "$base/SHA256SUMS" || continue
        file=$(sed -n 's|^[0-9a-f]\{64\}  *[*]\{0,1\}\(\./\)\{0,1\}\([^/ ]*\)$|\2|p' "$tmp/SHA256SUMS" \
               | grep -E "^$(pattern "$kind")\$" | head -n 1)
        [ -n "$file" ] || continue
        case "$file" in
            maxeco-"$new"-*|maxeco_"$new"-*) ;;
            *) file=; continue ;;
        esac
        curl -fsSL --proto '=https' --max-time 120 -o "$tmp/$file" "$base/$file" && break
        file=
    done
    [ -n "$file" ] || die "Could not download the new version."
    want=$(awk -v f="$file" '{ n = $2; sub(/^[*]/, "", n); sub(/^\.\//, "", n); if (n == f) print $1 }' "$tmp/SHA256SUMS")
    got=$(sha256sum "$tmp/$file" | cut -d' ' -f1)
    [ -n "$want" ] && [ "$want" = "$got" ] || die "The downloaded file does not match its SHA256, nothing was installed."
    chmod 644 "$tmp/$file"
    if [ "$pt" = yes ]; then step "Instalando… Confirme a instalação no sistema."
    else step "Installing… Confirm the installation in the system dialog."; fi
    put "$kind" "$tmp/$file"
    if showing; then
        if [ "$pt" = yes ]; then say "$APP $new instalado" "O MaxEco reinicia automaticamente assim que o painel estiver fechado."
        else say "$APP $new is installed" "MaxEco restarts automatically once the panel is closed."; fi
    else note "Version $new is installed."; fi
    exit 10
}

main

#!/bin/sh
# Looks for a new release of MaxEco, offers it and installs it. The tray icon
# runs this: from its menu, and once a day with --auto (quiet unless there is
# something new).
#
#   update.sh [--auto] VERSION PROGRAM
#
#   VERSION  the version that is running      PROGRAM  path of the running tray icon
#
# The download must match the SHA256SUMS of the release, otherwise nothing is
# touched. Ends with 10 when a new version was installed and the tray icon has to
# start again.
set -u

APP="MaxEco" PKG="maxeco" ICON="maxeco"
GITHUB="Kxinha/MaxEco" GITLAB="kxinha/MaxEco"

auto=no
[ "${1:-}" = --auto ] && { auto=yes; shift; }
have="${1:?version}" program="${2:?program}"

cache="${XDG_CACHE_HOME:-$HOME/.cache}/$PKG"
tmp=
trap '[ -z "$tmp" ] || rm -rf "$tmp"' EXIT
trap 'exit 1' INT TERM HUP

has() { command -v "$1" >/dev/null 2>&1; }

say() { # a message that needs no answer
    if [ "$auto" = no ] && has kdialog; then kdialog --title "$APP" --icon "$ICON" --msgbox "$1"
    elif [ "$auto" = no ] && has zenity; then zenity --info --title="$APP" --no-markup --text="$1" 2>/dev/null
    else notify-send -a "$APP" -i "$ICON" "$APP" "$1"; fi >/dev/null 2>&1
}

note() { has notify-send && notify-send -a "$APP" -i "$ICON" "$APP" "$1" >/dev/null 2>&1; }

die() {
    if has kdialog; then kdialog --title "$APP" --icon "$ICON" --error "$1"
    elif has zenity; then zenity --error --title="$APP" --no-markup --text="$1" 2>/dev/null
    else note "$1"; fi >/dev/null 2>&1
    exit 1
}

ask() { # Update now or Later
    if [ "$auto" = no ] && has kdialog; then
        kdialog --title "$APP" --icon "$ICON" --yes-label "Update now" --no-label Later --yesno "$1" >/dev/null 2>&1
    elif [ "$auto" = no ] && has zenity; then
        zenity --question --title="$APP" --no-markup --ok-label="Update now" --cancel-label=Later --text="$1" >/dev/null 2>&1
    elif [ "$auto" = no ] && ! has notify-send; then
        return 0    # it was asked for in the menu
    else
        [ "$(notify-send -a "$APP" -i "$ICON" -t 20000 -A "go=Update now" "$APP" "$1" 2>/dev/null)" = go ]
    fi
}

latest() {
    v=$(curl -fsSIL --max-time 30 -o /dev/null -w '%{url_effective}' "https://github.com/$GITHUB/releases/latest" 2>/dev/null \
        | sed -n 's|.*/tag/v\([0-9.]*\)$|\1|p')
    [ -n "$v" ] || v=$(curl -fsSL --max-time 30 "https://gitlab.com/api/v4/projects/$(echo "$GITLAB" | sed 's|/|%2F|')/releases/permalink/latest" 2>/dev/null \
        | sed -n 's|.*"tag_name":"v\([0-9.]*\)".*|\1|p')
    echo "$v"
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
                say "The new version is ready. Restart the computer to use it."
                exit 0
            elif has dnf; then as_root dnf install -y "$2"
            elif has zypper; then as_root zypper --non-interactive install --allow-unsigned-rpm "$2"
            else as_root yum install -y "$2"; fi ;;
        *) die "This copy was not installed by a package. Get the new version at https://github.com/$GITHUB/releases/latest" ;;
    esac
}

main() {
    if [ "$auto" = yes ]; then
        # once a day, also when the tray icon is started many times
        [ -z "$(find "$cache/update-check" -mmin -1200 2>/dev/null)" ] || exit 0
    fi
    if ! has curl; then
        [ "$auto" = yes ] || die "curl is not installed, so the update cannot be downloaded."
        exit 1
    fi
    new=$(latest)
    if [ -z "$new" ]; then
        [ "$auto" = yes ] || die "Could not check for updates. Is the internet working?"
        exit 1
    fi
    mkdir -p "$cache" && : >"$cache/update-check"
    if [ "$(printf '%s\n%s\n' "$have" "$new" | sort -V | tail -n 1)" = "$have" ]; then
        [ "$auto" = yes ] || say "You have the latest version, $have."
        exit 0
    fi
    ask "$APP $new is out. You have $have." || exit 0

    kind=$(kind)
    [ "$kind" != none ] || die "This copy was not installed by a package, so it cannot update itself.
Get the new version at https://github.com/$GITHUB/releases/latest"
    tmp=$(mktemp -d) && chmod 755 "$tmp" || die "No room for the download."
    note "Downloading $new."
    file=
    for base in "https://github.com/$GITHUB/releases/download/v$new" \
                "https://gitlab.com/$GITLAB/-/releases/v$new/downloads"; do
        curl -fsSL --max-time 60 -o "$tmp/SHA256SUMS" "$base/SHA256SUMS" || continue
        file=$(sed -n 's|^[0-9a-f]\{64\}  *[*]\{0,1\}\(\./\)\{0,1\}\([^/ ]*\)$|\2|p' "$tmp/SHA256SUMS" \
               | grep -E "^$(pattern "$kind")\$" | head -n 1)
        [ -n "$file" ] || continue
        curl -fsSL -o "$tmp/$file" "$base/$file" && break
        file=
    done
    [ -n "$file" ] || die "Could not download the new version."
    want=$(awk -v f="$file" '{ n = $2; sub(/^[*]/, "", n); sub(/^\.\//, "", n); if (n == f) print $1 }' "$tmp/SHA256SUMS")
    got=$(sha256sum "$tmp/$file" | cut -d' ' -f1)
    [ -n "$want" ] && [ "$want" = "$got" ] || die "The downloaded file does not match its SHA256, nothing was installed."
    chmod 644 "$tmp/$file"
    put "$kind" "$tmp/$file"
    note "Version $new is installed."
    exit 10
}

main

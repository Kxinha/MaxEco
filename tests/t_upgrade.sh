#!/bin/bash
# Exercise the actual previous updater with dist/ packages. All package
# managers and network requests are fakes on an isolated PATH.
set -eu
old=${1:?path to 1.4.0 update.sh}
export DIST=$(realpath "${2:-dist}")
export VERSION=$(cat "$DIST/VERSION")
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
(cd "$DIST" && sha256sum -c SHA256SUMS)
export HOME=$T XDG_CACHE_HOME=$T/cache MARK=$T/mark
mkdir "$T/bin"
for tool in sh sed grep cut head tail find mkdir rm chmod sha256sum sort cp mktemp awk; do
    ln -s "$(command -v "$tool")" "$T/bin/$tool"
done
cat >"$T/bin/curl" <<'SH'
#!/bin/sh
while [ $# -gt 0 ]; do
    case $1 in -o) out=$2; shift ;; https:*) url=$1 ;; esac
    shift
done
case $url in
    */releases/latest) echo https://github.com/Kxinha/MaxEco/releases/tag/v${VERSION} ;;
    */releases/download/v${VERSION}/*) cp "$DIST/${url##*/}" "$out" ;;
    *) exit 22 ;;
esac
SH
cat >"$T/bin/pkexec" <<'SH'
#!/bin/sh
for file in "$@"; do :; done
[ -s "$file" ] || exit 1
echo "$1 ${file##*/}" > "$MARK"
SH
printf '#!/bin/sh\necho go\n' > "$T/bin/notify-send"
printf '#!/bin/sh\n[ "${0##*/}" = "$OWNER" ]\n' > "$T/bin/pacman"
chmod +x "$T/bin/"{curl,pkexec,notify-send,pacman}
for tool in dpkg rpm dnf; do ln -s pacman "$T/bin/$tool"; done
for entry in "pacman pacman maxeco-${VERSION}-1-x86_64.pkg.tar.zst" "dpkg apt-get maxeco_${VERSION}-1_amd64.deb" "rpm dnf maxeco-${VERSION}-1.x86_64.rpm"; do
    read -r owner manager pkg <<< "$entry"
    for mode in '' '--auto'; do
        rm -f "$MARK" "$XDG_CACHE_HOME/maxeco/update-check"
        rc=0
        OWNER=$owner PATH=$T/bin sh "$old" $mode 1.4.0 /usr/bin/maxeco || rc=$?
        [ "$rc" = 10 ] && [ "$(cat "$MARK")" = "$manager $pkg" ] || exit 1
        echo "ok 1.4.0 $mode -> $manager $pkg, restart requested"
    done
done

#!/bin/sh
# Installer for Elden Ring Save Manager.
#
#   curl -fsSL https://raw.githubusercontent.com/emmanuel-bonin/LinuxEldenRingSaveManager/main/install.sh | sh
#
# Checks for a compiler and GTK 4, installs whatever is missing through the
# system package manager, builds from source and installs the binary.
set -eu

REPO=emmanuel-bonin/LinuxEldenRingSaveManager
REF=main
BIN=ersm
GTK_MIN=4.12
PREFIX=${PREFIX:-/usr/local}
ASSUME_YES=0

# ------------------------------------------------------------------- output

if [ -t 1 ]; then
    B=$(printf '\033[1m'); R=$(printf '\033[31m'); Y=$(printf '\033[33m')
    G=$(printf '\033[32m'); N=$(printf '\033[0m')
else
    B=; R=; Y=; G=; N=
fi

info() { printf '%s==>%s %s\n' "$B" "$N" "$*"; }
warn() { printf '%swarning:%s %s\n' "$Y" "$N" "$*" >&2; }
ok()   { printf '%s==>%s %s\n' "$G" "$N" "$*"; }
die()  { printf '%serror:%s %s\n' "$R" "$N" "$*" >&2; exit 1; }

usage() {
    cat <<EOF
Usage: install.sh [options]

  -y, --yes          install packages without asking
      --prefix=DIR   install into DIR/bin (default: /usr/local)
      --ref=NAME     build this branch or tag (default: main)
  -h, --help         show this message
EOF
}

while [ $# -gt 0 ]; do
    case $1 in
    -y | --yes)  ASSUME_YES=1 ;;
    --prefix=*)  PREFIX=${1#*=} ;;
    --ref=*)     REF=${1#*=} ;;
    -h | --help) usage; exit 0 ;;
    *)           usage >&2; die "unknown option: $1" ;;
    esac
    shift
done

have() { command -v "$1" >/dev/null 2>&1; }

# Asks a yes/no question. Reads from the terminal rather than stdin, which is
# the script itself when piped from curl.
confirm() {
    [ "$ASSUME_YES" -eq 1 ] && return 0

    if [ ! -r /dev/tty ]; then
        die "no terminal to ask on; re-run with -y to install packages unattended"
    fi

    printf '%s [Y/n] ' "$1" >/dev/tty
    read -r answer </dev/tty || answer=
    case $answer in
    '' | y | Y | yes | YES | Yes) return 0 ;;
    *) return 1 ;;
    esac
}

# --------------------------------------------------------------- privileges

if [ "$(id -u)" -eq 0 ]; then
    SUDO=
elif have sudo; then
    SUDO=sudo
    info "Some steps need root; sudo will ask for your password."
else
    die "this script needs root privileges (install sudo, or run it as root)"
fi

# ---------------------------------------------------------- package manager

PM=
for candidate in pacman apt-get dnf zypper apk xbps-install; do
    if have "$candidate"; then
        PM=$candidate
        break
    fi
done

# Package providing each requirement, per distribution.
pkg_name() {
    case $PM in
    pacman)
        case $1 in
        gcc) echo gcc ;; make) echo make ;;
        pkgconfig) echo pkgconf ;; gtk4) echo gtk4 ;;
        esac ;;
    apt-get)
        case $1 in
        gcc) echo gcc ;; make) echo make ;;
        pkgconfig) echo pkg-config ;; gtk4) echo libgtk-4-dev ;;
        esac ;;
    dnf)
        case $1 in
        gcc) echo gcc ;; make) echo make ;;
        pkgconfig) echo pkgconf-pkg-config ;; gtk4) echo gtk4-devel ;;
        esac ;;
    zypper)
        case $1 in
        gcc) echo gcc ;; make) echo make ;;
        pkgconfig) echo pkg-config ;; gtk4) echo gtk4-devel ;;
        esac ;;
    apk)
        case $1 in
        gcc) echo build-base ;; make) echo make ;;
        pkgconfig) echo pkgconf ;; gtk4) echo gtk4.0-dev ;;
        esac ;;
    xbps-install)
        case $1 in
        gcc) echo gcc ;; make) echo make ;;
        pkgconfig) echo pkg-config ;; gtk4) echo gtk4-devel ;;
        esac ;;
    esac
}

pm_install() {
    case $PM in
    pacman)       $SUDO pacman -S --needed --noconfirm "$@" ;;
    apt-get)      $SUDO apt-get update -qq
                  $SUDO env DEBIAN_FRONTEND=noninteractive \
                      apt-get install -y --no-install-recommends "$@" ;;
    dnf)          $SUDO dnf install -y "$@" ;;
    zypper)       $SUDO zypper --non-interactive install "$@" ;;
    apk)          $SUDO apk add "$@" ;;
    xbps-install) $SUDO xbps-install -Sy "$@" ;;
    esac
}

# ------------------------------------------------------------ prerequisites

info "Checking prerequisites"

needed=
have gcc       || needed="$needed gcc"
have make      || needed="$needed make"
have pkg-config || needed="$needed pkgconfig"

# GTK can only be probed once pkg-config is there. Without it, request GTK too;
# the package manager skips it if it turns out to be installed already.
if have pkg-config; then
    pkg-config --exists gtk4 2>/dev/null || needed="$needed gtk4"
else
    needed="$needed gtk4"
fi

if [ -n "$needed" ]; then
    [ -n "$PM" ] || die "missing:$needed — no supported package manager found,
       install them by hand (GTK 4 development headers, gcc, make, pkg-config)"

    packages=
    for item in $needed; do
        name=$(pkg_name "$item")
        [ -n "$name" ] || die "no known package for $item on this system"
        packages="$packages $name"
    done

    printf 'The following packages are missing:%s\n' "$packages"
    confirm "Install them now?" || die "cannot build without them; nothing was changed"

    info "Installing$packages"
    # shellcheck disable=SC2086 # deliberate word splitting into arguments
    pm_install $packages
fi

for tool in gcc make pkg-config; do
    have "$tool" || die "$tool is still missing after the install step"
done
pkg-config --exists gtk4 ||
    die "GTK 4 development files are still missing after the install step"

gtk_version=$(pkg-config --modversion gtk4)
pkg-config --atleast-version="$GTK_MIN" gtk4 ||
    die "GTK $gtk_version found, but $GTK_MIN or newer is required;
       this program cannot be built on this distribution release"

ok "gcc, make, pkg-config and GTK $gtk_version are present"

# ------------------------------------------------------------------- source

if [ -f Makefile ] && [ -f src/main.c ] && [ -f src/config.c ] && [ -f src/saves.c ]; then
    srcdir=$PWD
    info "Building from the sources in $srcdir"
else
    have tar || die "tar is required to unpack the sources"

    tmp=$(mktemp -d) || die "could not create a temporary directory"
    trap 'rm -rf "$tmp"' EXIT HUP INT TERM

    url="https://codeload.github.com/$REPO/tar.gz/refs/heads/$REF"
    info "Downloading $REPO ($REF)"
    if have curl; then
        curl -fsSL "$url" -o "$tmp/src.tar.gz" || die "download failed: $url"
    elif have wget; then
        wget -qO "$tmp/src.tar.gz" "$url" || die "download failed: $url"
    else
        die "either curl or wget is required to download the sources"
    fi

    srcdir=$tmp/src
    mkdir -p "$srcdir"
    tar -xzf "$tmp/src.tar.gz" -C "$srcdir" --strip-components=1 ||
        die "could not unpack the downloaded archive"
fi

# -------------------------------------------------------------------- build

info "Compiling"
make -C "$srcdir" || die "the build failed; see the compiler output above"
[ -x "$srcdir/$BIN" ] || die "the build produced no $BIN binary"

# ------------------------------------------------------------------ install

target=$PREFIX/bin/$BIN
info "Installing $target"
$SUDO install -d "$PREFIX/bin" || die "could not create $PREFIX/bin"
$SUDO install -m 755 "$srcdir/$BIN" "$target" || die "could not install $target"

case ":$PATH:" in
*":$PREFIX/bin:"*) ;;
*) warn "$PREFIX/bin is not in your PATH; run it as $target" ;;
esac

ok "Installed. Run '$BIN' to start the Elden Ring Save Manager."
printf "    Uninstall with: %s rm %s\n" "${SUDO:-}" "$target"

#!/usr/bin/env bash
# Packs a built Towel into a .deb for the distribution it was built on:
#   ci/deb.sh <build dir> <version> <output .deb>
# The build must be configured with -DCMAKE_INSTALL_PREFIX=/usr and
# -DCMAKE_SKIP_INSTALL_RPATH=ON (Qt's CMake would give the binary a search path
# of its own; a packaged one finds its libraries where the system keeps them),
# against the distribution's own Qt, KF6 and libgit2: the package depends on
# those, at the versions dpkg-shlibdeps reads off the libraries the binary links.
set -euo pipefail
umask 022 # files root owns: nobody else writes them
BUILD=$(realpath "$1")
VERSION=$2
OUT=$(realpath -m "$3")
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
ROOT=$WORK/root
MAINTAINER="BEX Robotics <254324686+pavel-bex@users.noreply.github.com>"

DESTDIR=$ROOT cmake --install "$BUILD"
SRC=$(realpath "$(dirname "$0")/..")
ARCH=$(dpkg --print-architecture)
SUITE=$(. /etc/os-release && echo "$VERSION_CODENAME")
# Towel's apt repository: the package carries its key, and its install script
# adds the repository for this distribution (packaging/apt)
install -Dm644 "$SRC/packaging/apt/towel.asc" "$ROOT/usr/share/keyrings/towel.asc"
strip --strip-unneeded "$ROOT/usr/bin/towel"
DOC=$ROOT/usr/share/doc/towel
mkdir -p "$DOC"
cat > "$DOC/copyright" <<EOF
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: Towel
Source: https://github.com/BEX-Robotics/towel

Files: *
Copyright: 2026 BEX Robotics and the Towel contributors
License: GPL-3.0-or-later
 On Debian systems, the full text of the GNU General Public License version 3
 is in /usr/share/common-licenses/GPL-3.
EOF
# What changed is on the releases page; the changelog only says where
cat > "$WORK/changelog" <<EOF
towel ($VERSION) unstable; urgency=medium

  * Release notes: https://github.com/BEX-Robotics/towel/releases

 -- $MAINTAINER  $(date -R)
EOF
gzip -9n < "$WORK/changelog" > "$DOC/changelog.gz"

# dpkg-shlibdeps wants to run in a source tree: a debian/control is all it reads
mkdir -p "$WORK/debian" "$ROOT/DEBIAN"
sed "s/@SUITE@/$SUITE/; s/@ARCH@/$ARCH/" "$SRC/packaging/apt/postinst" > "$ROOT/DEBIAN/postinst"
install -m755 "$SRC/packaging/apt/postrm" "$ROOT/DEBIAN/postrm"
chmod 755 "$ROOT/DEBIAN/postinst"
printf 'Source: towel\n\nPackage: towel\nArchitecture: any\n' > "$WORK/debian/control"
LIBS=$(cd "$WORK" && dpkg-shlibdeps -O "$ROOT/usr/bin/towel" | sed -n 's/^shlibs:Depends=//p')

cat > "$ROOT/DEBIAN/control" <<EOF
Package: towel
Version: $VERSION
Architecture: $ARCH
Maintainer: $MAINTAINER
Installed-Size: $(du -sk --exclude=DEBIAN "$ROOT" | cut -f1)
Depends: $LIBS, git
Recommends: qt6-wayland
Section: vcs
Priority: optional
Homepage: https://github.com/BEX-Robotics/towel
Description: lean git client with a commit graph
 Towel shows a repository's history as a graph and stages, commits, blames,
 compares, rebases and resolves conflicts, in a small Qt window that opens
 large repositories fast and uses little memory.
EOF
(cd "$ROOT" && find usr -type f -exec md5sum {} +) > "$ROOT/DEBIAN/md5sums" # for dpkg --verify
dpkg-deb --root-owner-group -Zxz --build "$ROOT" "$OUT"

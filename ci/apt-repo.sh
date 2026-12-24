#!/usr/bin/env bash
# Builds Towel's signed apt repository from .deb files, for one distribution:
#   ci/apt-repo.sh <dir of .debs> <suite> <output dir>
# <suite> is the codename of the distribution the .debs were built on, "resolute"
# for Ubuntu 26.04. No .debs makes an empty repository, which apt reads fine.
# gpg must hold the signing key: CI imports it from the APT_SIGNING_KEY secret,
# whose public half is packaging/apt/towel.asc.
set -euo pipefail
shopt -s nullglob
SRC=$(realpath "$(dirname "$0")/..")
DEBS=$(realpath "$1")
SUITE=$2
OUT=$(realpath -m "$3")
DIST=dists/$SUITE

mkdir -p "$OUT/pool/main" "$OUT/$DIST/main/binary-amd64"
cd "$OUT"
for deb in "$DEBS"/*.deb; do cp "$deb" pool/main/; done
apt-ftparchive packages pool > "$DIST/main/binary-amd64/Packages"
gzip -9nkf "$DIST/main/binary-amd64/Packages"
apt-ftparchive \
    -o APT::FTPArchive::Release::Origin=Towel \
    -o APT::FTPArchive::Release::Label=Towel \
    -o APT::FTPArchive::Release::Suite="$SUITE" \
    -o APT::FTPArchive::Release::Codename="$SUITE" \
    -o APT::FTPArchive::Release::Architectures=amd64 \
    -o APT::FTPArchive::Release::Components=main \
    release "$DIST" > Release
mv Release "$DIST/Release"
gpg --batch --yes --clearsign -o "$DIST/InRelease" "$DIST/Release"
gpg --batch --yes --armor --detach-sign -o "$DIST/Release.gpg" "$DIST/Release"
# apt trusts only the key the package installs: check the signature against that
# one, so a signing key that is not its secret half fails here and not on every
# user's apt update
KEYRING=$(mktemp)
trap 'rm -f "$KEYRING"' EXIT
gpg --dearmor < "$SRC/packaging/apt/towel.asc" > "$KEYRING"
gpgv --keyring "$KEYRING" "$DIST/InRelease"
cp "$SRC/packaging/apt/towel.asc" towel.asc # for adding the repository by hand

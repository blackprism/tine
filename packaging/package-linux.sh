#!/usr/bin/env bash
set -euo pipefail

# Builds Debian (.deb), Arch Linux (.pkg.tar.zst), and RPM (.rpm) packages
# from a tine Linux release tarball using nFPM, along with matching .sha256
# checksum files.
#
# Usage:
#   packaging/package-linux.sh <version> <tar.xz-archive> [out-dir]

if [ "$#" -lt 2 ] || [ "$#" -gt 3 ]; then
  echo "Usage: $0 <version> <tar.xz-archive> [out-dir]" >&2
  exit 1
fi

version="$1"
archive="$2"
out_dir="${3:-$(dirname "$archive")}"

if [ ! -f "$archive" ]; then
  echo "Archive not found: $archive" >&2
  exit 1
fi

if ! command -v nfpm >/dev/null 2>&1; then
  echo "nfpm not found in PATH" >&2
  exit 1
fi

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
nfpm_config="$repo_root/packaging/nfpm.yaml"

tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

tar -xJf "$archive" -C "$tmp"
stage_dir="$tmp/tine-${version}-x86_64-linux"
if [ ! -d "$stage_dir" ]; then
  echo "Expected archive root directory not found: $stage_dir" >&2
  exit 1
fi

mkdir -p "$out_dir"
out_dir="$(cd "$out_dir" && pwd)"

deb_name="tine_${version}_amd64.deb"
arch_name="tine-${version}-1-x86_64.pkg.tar.zst"
rpm_name="tine-${version}-1.x86_64.rpm"

export TINE_VERSION="$version"

(
  cd "$stage_dir"
  nfpm package --config "$nfpm_config" --packager deb --target "$out_dir/$deb_name"
  nfpm package --config "$nfpm_config" --packager archlinux --target "$out_dir/$arch_name"
  nfpm package --config "$nfpm_config" --packager rpm --target "$out_dir/$rpm_name"
)

(
  cd "$out_dir"
  sha256sum "$deb_name" > "$deb_name.sha256"
  sha256sum "$arch_name" > "$arch_name.sha256"
  sha256sum "$rpm_name" > "$rpm_name.sha256"
)

echo "Built packages:"
echo "  $out_dir/$deb_name"
echo "  $out_dir/$arch_name"
echo "  $out_dir/$rpm_name"

#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Unpack the packages of the TI library into deps/, for the compiler only.
# Usage: ./fetch-deps.sh <build directory>/tmp/deploy/ipk
set -e
[ $# -eq 1 ] || { sed -n '3,4s/^# //p' "$0"; exit 1; }
packages=$(cd "$1" && pwd)
cd "$(dirname "$0")"
rm -rf deps
mkdir deps
for package in "$packages"/*/ti-vision-apps_*.ipk \
               "$packages"/*/ti-vision-apps-dev_*.ipk \
               "$packages"/*/libti-rpmsg-char0_*.ipk; do
    [ -f "$package" ] || { echo "Not found: $package" >&2; exit 1; }
    member=$(ar t "$package" | grep '^data\.tar')
    ar p "$package" "$member" > deps/data
    tar -xf deps/data -C deps
    rm deps/data
done

#!/bin/sh
set -eu

git=${GIT:-git}
if [ -e ../.git ]; then
    exec "$git" submodule update --init -- "$@"
fi

# GitHub source archives include .gitmodules but omit the gitlinks.
for dir do
    key="submodule.rerack-plugin/$dir"
    url=$("$git" config -f ../.gitmodules --get "$key.url")
    rev=$("$git" config -f ../.gitmodules --get "$key.archive-rev")
    mkdir -p "$dir"
    "$git" init -q "$dir"
    "$git" -C "$dir" fetch --no-tags --depth=1 "$url" "$rev"
    "$git" -C "$dir" checkout -q --detach "$rev"
done

#!/usr/bin/env bash
# Fetch LSPrivilege's prebuilt native engine and exact-kernel GhostLock profiles.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT/engines/gl"
mkdir -p profiles
if command -v gh >/dev/null 2>&1; then
  gh release download pre-release -R LSPosed/LSPrivilege \
      -p lsprivilege -p LSPrivilege-kernel-profiles.zip -D . --clobber
else
  base=https://github.com/LSPosed/LSPrivilege/releases/download/pre-release
  curl -fL -o lsprivilege "$base/lsprivilege"
  curl -fL -o LSPrivilege-kernel-profiles.zip "$base/LSPrivilege-kernel-profiles.zip"
fi
unzip -oq LSPrivilege-kernel-profiles.zip -d profiles
ls -l lsprivilege profiles | head

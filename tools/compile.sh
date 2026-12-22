#!/bin/sh
# Compiler launcher shared by CMake and the standalone builds. Keep the default
# cache in the ignored build tree even when invoked from a test subdirectory.
set -eu
if command -v ccache >/dev/null 2>&1; then
  if [ -z "${CCACHE_DIR:-}" ]; then
    CCACHE_DIR=$(cd "$(dirname "$0")/.." && pwd)/build/ccache
    export CCACHE_DIR
  fi
  exec ccache "$@"
fi
exec "$@"

# Shared helpers for Nocturne scripts. Source, do not execute.
set -euo pipefail
NOCTURNE_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
die()  { printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }
info() { printf '\033[33m==>\033[0m %s\n' "$*"; }
need() { command -v "$1" >/dev/null 2>&1 || die "'$1' not found. $2"; }

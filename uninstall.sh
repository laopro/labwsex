#!/bin/sh
set -eu
cd "$(dirname "$0")"
exec python3 -I system/deploy.py uninstall

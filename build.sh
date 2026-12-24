#!/bin/sh
cd "$(dirname "$0")/compiler" || exit 1
exec make

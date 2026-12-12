#!/usr/bin/env bash
# Entrypoint for the Podman image. Sources ESP-IDF, then builds or runs
# the command that follows the image name.
#
#   podman run --rm -v "$PWD":/work IMAGE
#   podman run --rm -v "$PWD":/work IMAGE esp32
#   podman run --rm -v "$PWD":/work IMAGE idf.py -p /dev/ttyACM0 flash
set -e
. /opt/esp/idf/export.sh
set -e
cd /work
git config --global --add safe.directory /work

case "${1:-s3}" in
s3)
	if [ ! -f build/CMakeCache.txt ]; then
		idf.py set-target esp32s3
	fi
	idf.py build
	;;
esp32)
	if [ ! -f build-e32r35t/CMakeCache.txt ]; then
		idf.py -B build-e32r35t -DSDKCONFIG=build-e32r35t/sdkconfig set-target esp32
	fi
	idf.py -B build-e32r35t -DSDKCONFIG=build-e32r35t/sdkconfig build
	;;
*)
	exec "$@"
	;;
esac

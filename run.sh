#!/bin/sh
set -eu
cd "$(dirname "$0")"
case "${1:-}" in
  build)
    mkdir -p build
    (cd endpoint && sha256sum -c SHA256SUMS)
    for device in front rear desk; do
      install -m 755 "endpoint/$device" "build/$device"
      cp "endpoint/$device.debug" build/
    done
    ;;
  run)
    case "$2" in normal|boundary) ;; *) exit 2;; esac
    case "$3" in front|rear|desk) ;; *) exit 2;; esac
    BENCH_REPORT_TOTAL=1 exec "build/$3" "samples/$2/$3.tsv" "samples/$2/$3.stock"
    ;;
  *) exit 2 ;;
esac

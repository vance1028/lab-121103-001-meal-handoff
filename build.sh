#!/bin/sh
# Build the offline meal-forensics tool (C++17) and the provided receipt_fields helper.
# Also verifies and stages the frozen bench ELFs via run.sh build.
set -eu
cd "$(dirname "$0")"

mkdir -p build out

# Verify checksummed bench binaries and stage them under build/ (non-fatal if the
# endpoint tree is absent in a stripped evaluation copy).
if [ -d endpoint ] && [ -f run.sh ]; then
  sh run.sh build
fi

CXX="${CXX:-c++}"
"$CXX" -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter \
  src/meal_forensics.cpp -o build/meal-forensics

if [ -f fixture/receipt_fields.cpp ]; then
  "$CXX" -std=c++17 -O2 -Wall -Wextra \
    fixture/receipt_fields.cpp -o build/receipt_fields
fi

echo "built: build/meal-forensics"

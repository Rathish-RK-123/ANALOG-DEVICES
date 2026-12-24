#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."
export PYTHONDONTWRITEBYTECODE=1
export DOSATMP="$(mktemp -d)"
echo "Intermediate models in $DOSATMP"
mkdir -p STEP STL Exploded checks
python3 source/housing.py plates
for gap in 2.2 3 3.5 4 4.5 5 5.5; do python3 source/housing.py "$gap"; done
python3 source/pilots.py
python3 source/rotor.py
python3 source/drive.py
for teeth in 14 15 42 45; do python3 source/gears.py "$teeth"; done
python3 source/pack.py
python3 source/explode.py
python3 source/check.py >checks/clearances.txt
python3 source/sweep.py >checks/sweep.txt
python3 source/verify.py >checks/verification.txt
python3 source/xcheck.py >checks/exploded.txt
python3 source/render.py
python3 source/views.py
python3 source/manual.py

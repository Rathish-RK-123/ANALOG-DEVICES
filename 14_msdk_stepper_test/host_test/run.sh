#!/bin/sh
# Build and run the host tests (no hardware involved).
cd "$(dirname "$0")" && mkdir -p out && gcc -O1 -w -Istubs test_main.c -o out/test_main -lm && ./out/test_main

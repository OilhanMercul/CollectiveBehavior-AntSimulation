#!/bin/bash
# config name contacts evap variant
jobs=()
for s in $(seq 1 12); do jobs+=("A $s 0 0 0" "B $s 1 0 0"); done
for s in $(seq 1 6); do jobs+=("C $s 0 1 0" "D $s 0 0 1"); done
printf '%s\n' "${jobs[@]}" | xargs -P 2 -L 1 bash -c './headless_arena $1 $2 $3 $4 60 runs/$0_s$1 && echo done $0 $1 >> runs/progress.txt'

#!/bin/bash
# check.sh <direct_tool> <recordings> <references> <output>: runs every check on every recording, about a minute.
# Expects <recordings>/<name>/*.xtr and <references>/<name>.{bin,shaders,textures,png}. Writes <output>/report.txt.
tool=$1 recordings=$2 references=$3 out=$4
mkdir -p "$out"
rm -f "$out"/*.log
for folder in "$recordings"/*/; do
  name=$(basename "$folder") trace=$(ls "$folder"*.xtr | head -1)
  "$tool" draws "$trace" "$references/$name.bin" > "$out/$name.draws.log" 2>&1 &
  "$tool" results "$trace" "$references/$name.shaders" > "$out/$name.results.log" 2>&1 &
  "$tool" textures "$out/$name" "$trace" "$references/$name.textures" > "$out/$name.textures.log" 2>&1 &
  (
    "$tool" render "$trace" "$out/$name.png" 3 "$out/spv" > "$out/$name.render.log" 2>&1
    python "$(dirname "$0")/compare.py" "$references/$name.png" "$out/$name.png" "$out/$name.difference.png" 0.1 > "$out/$name.picture.log" 2>&1
  ) &
done
wait
"$tool" shaders "$out/glsl" "$recordings"/*/*.xtr > "$out/all.shaders.log" 2>&1
failed=0
: > "$out/report.txt"
for log in "$out"/*.log; do
  line=$(tail -n 1 "$log")
  [[ $line == PASS* ]] || failed=1
  echo "$(basename "$log" .log): $line" >> "$out/report.txt"
done
cat "$out/report.txt"
exit $failed

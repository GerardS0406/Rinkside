"""Keep the SDK registration order while emitting a small loop over a table."""

from pathlib import Path
import re
import sys

source, output = map(Path, sys.argv[1:])
prefix, sep, body = source.read_text().partition(
    "void nhllegacy_RegisterFunctions(rex::kernel::IFunctionRegistrar* registrar) {\n"
)
if not sep or not body.rstrip().endswith("}"):
    raise ValueError("Unrecognized ReXGlue registration function")
rows = []
for line in body.rstrip()[:-1].splitlines():
    if not line.strip():
        continue
    match = re.fullmatch(r"  registrar->SetFunction\((.+), (\w+)\);", line)
    if not match:
        raise ValueError(f"Unexpected registration: {line}")
    rows.append(f"    {{{match[1]}, {match[2]}}},\n")
if not rows:
    raise ValueError("No guest functions registered")
output.write_text(prefix + sep + """  struct Entry { uint32_t address; PPCFunc* function; };
  static constexpr Entry entries[] = {
""" + "".join(rows) + """  };
  for (const auto& entry : entries)
    registrar->SetFunction(entry.address, entry.function);
}
""")

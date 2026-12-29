"""Bundle the dashboard with the sketch. OTA then leaves LittleFS history intact."""
import gzip
import hashlib
import re
from pathlib import Path

Import("env")

assets = Path(env.subst("$PROJECT_DATA_DIR"))
generated = Path(env.subst("$PROJECT_BUILD_DIR")) / "web" / env.subst("$PIOENV")
generated.mkdir(parents=True, exist_ok=True)
env.Append(CPPPATH=[str(generated)])


def binary(name, data):
    rows = (data[i:i + 32] for i in range(0, len(data), 32))
    encoded = "\n".join(",".join(str(byte) for byte in row) + "," for row in rows)
    return f"const uint8_t {name}[] PROGMEM = {{\n{encoded}\n}};\n"


page = (assets / "index.html").read_bytes()
header = "#pragma once\n#include <Arduino.h>\nnamespace dashboard {\n"
for name, path in (("css", "app.css"), ("js", "app.js"), ("html", "index.html")):
    data = page if name == "html" else (assets / path).read_bytes()
    tag = hashlib.sha256(data).hexdigest()[:16]
    if name != "html":
        url = b"/" + path.encode() + b"?v="
        page = re.sub(re.escape(url) + rb"[a-z0-9]+", url + tag.encode(), page)
    header += f'constexpr char {name}Tag[] = "{tag}";\n'
    header += binary(name, data)
    header += binary(name + "Gzip", gzip.compress(data, compresslevel=9, mtime=0))
header += "}  // namespace dashboard\n"
output = generated / "DashboardAssets.h"
if not output.exists() or output.read_bytes() != header.encode():
    output.write_bytes(header.encode())

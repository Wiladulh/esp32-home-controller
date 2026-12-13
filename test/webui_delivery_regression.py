import gzip
from pathlib import Path

web = Path("src/web.cpp").read_text(encoding="utf-8")
workflow = Path(".github/workflows/build.yml").read_text(encoding="utf-8")
html = Path("data/index.html").read_bytes()

compressed = gzip.compress(html, compresslevel=9, mtime=0)
assert gzip.decompress(compressed) == html
assert len(compressed) < len(html)

root_handler = web.index('server.on("/", HTTP_GET')
static_handler = web.index('server.serveStatic("/", LittleFS, "/")')
assert root_handler < static_handler
assert 'req->header("Accept-Encoding")' in web
assert 'File compressedFile = LittleFS.open("/index.html.gz", "r")' in web
assert 'req->beginResponse(compressedFile, String("/index.html"), "text/html")' in web
assert 'response->addHeader("Vary", "Accept-Encoding")' in web
assert 'response->addHeader("Content-Encoding", "gzip")' in web
assert "gzip.compress(source.read_bytes(), compresslevel=9, mtime=0)" in workflow
assert "pio run -e esp32dev -t buildfs" in workflow

config_json_start = web.index("String configJson()")
config_json_end = web.index("void registerRoutes", config_json_start)
config_json = web[config_json_start:config_json_end]
assert "deserializeJson" not in config_json
assert "Config::toJson(false, CONFIG_METADATA_RESERVE)" in config_json
assert 'out.concat("]}}")' in config_json
assert "not enough contiguous memory to load configuration" in web

print(f"WebUI gzip round-trip passed: {len(html)} -> {len(compressed)} bytes.")

import gzip
from pathlib import Path

web = Path("src/web.cpp").read_text(encoding="utf-8")
config = Path("src/config.cpp").read_text(encoding="utf-8")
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

config_json_start = web.index("bool configJson(char* out, size_t capacity, size_t& length)")
config_json_end = web.index("void registerRoutes", config_json_start)
config_json = web[config_json_start:config_json_end]
assert "Config::writeJson(false, out, capacity" in config_json
assert "beginChunkedResponse(" in web
# The config response borrows a request body slot instead of a static 6 KB buffer.
assert "configResponseBuffer" not in web
assert "configJson(slot->data, sizeof(slot->data), length)" in web
assert "bool save(const AppConfig& cfg, char* buffer, size_t bufferCapacity)" in config or \
       "bool save(const AppConfig& cfg, char* buffer, size_t bufferCapacity) {" in config
assert "JsonDocument doc;" in config
assert "written = serializeJson(doc, output, capacity)" in config
assert 'return sendError(req, 503, "configuration could not be serialized")' in web

print(f"WebUI gzip round-trip passed: {len(html)} -> {len(compressed)} bytes.")

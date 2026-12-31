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
assert 'response->addHeader("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0")' in web
assert 'response->addHeader("Content-Encoding", "gzip")' in web
assert "gzip.compress(source.read_bytes(), compresslevel=9, mtime=0)" in workflow
assert "pio run -e esp32dev -t buildfs" in workflow

config_json_start = web.index("bool configJson(size_t& length)")
config_json_end = web.index("void registerRoutes", config_json_start)
config_json = web[config_json_start:config_json_end]
assert "Config::writeJson(false, configResponseBuffer" in config_json
assert "beginChunkedResponse(" in web
assert "CONFIG_RESPONSE_CAPACITY = 6144" in web
assert "JsonDocument doc;" in config
assert "written = serializeJson(doc, output, capacity)" in config
assert 'return sendError(req, 503, "configuration could not be serialized")' in web

print(f"WebUI gzip round-trip passed: {len(html)} -> {len(compressed)} bytes.")

html_text = Path("data/index.html").read_text(encoding="utf-8")
assert 'xhr.open("POST", "/api/update", true)' in html_text
assert 'xhr.setRequestHeader("Authorization", "Bearer " + token)' in html_text
assert 'full-flash-4MB.bin' in html_text
assert 'id="otaResult" role="dialog" aria-modal="true"' in html_text
assert 'showOtaResult("success", "Upload berhasil"' in html_text
assert 'showOtaResult("failure", "Upload gagal"' in html_text
assert 'showOtaResult("unknown", "Hasil upload tidak diketahui"' in html_text
assert 'xhr.status === 200 && result.ok === true && result.restarting === true' in html_text
assert 'xhr.timeout = 180000' in html_text
assert 'fileInput.disabled = true' in html_text

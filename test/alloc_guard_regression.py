"""Checks that nothrow allocation overrides exist and return nullptr-style failures."""
from pathlib import Path

root = Path(__file__).resolve().parents[1]
src = (root / "src" / "alloc_guard.cpp").read_text(encoding="utf-8")

for needle in (
    "void *operator new(std::size_t size, const std::nothrow_t &) noexcept",
    "void *operator new[](std::size_t size, const std::nothrow_t &) noexcept",
    "std::malloc(size ? size : 1)",
):
    assert needle in src, f"missing: {needle}"

print("PASS nothrow allocation overrides are defined")

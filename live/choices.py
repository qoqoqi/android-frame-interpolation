"""The list of choices (engine.txt) as it goes out: without the NPU where that was not built (build.py)."""
import re
from pathlib import Path


def text(live):
    said = (Path(__file__).resolve().parent / 'engine.txt').read_text('utf-8')
    if (Path(live) / 'libfgnpu.so').exists() and (Path(live) / 'libfgnpu_skel.so').exists():
        return said
    return ''.join(l for l in said.splitlines(True) if l.startswith('#') or not re.match(r'(switch npu\||ask npu\||(only|needs|never|mutes) (.* )?npu\b)', l))

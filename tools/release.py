#!/usr/bin/env python3
"""Stamp a release: python3 tools/release.py path/to/firmware.bin
Updates docs/firmware and the offline build ID so installed apps see an update."""
import hashlib, json, pathlib, re, shutil, sys
root = pathlib.Path(__file__).resolve().parent.parent
docs = root / 'docs'
if len(sys.argv) > 1:
    src = pathlib.Path(sys.argv[1])
    shutil.copyfile(src, docs / 'firmware/firmware.bin'); shutil.copyfile(src.with_suffix('.uf2'), docs / 'firmware/firmware.uf2')
fw = (docs / 'firmware/firmware.bin').read_bytes()
m = re.search(r'#define SC2_FW_VERSION\s+"([\d.]+)"', (root / 'firmware/src/apps/usb2usb/sc2_cfg.h').read_text())
assert m and m[1].encode() + b'\0' in fw, 'firmware.bin does not match the version in sc2_cfg.h'
(docs / 'firmware/version.json').write_text(json.dumps({'version': m[1], 'file': 'firmware.bin', 'size': len(fw), 'sha256': hashlib.sha256(fw).hexdigest()}) + '\n')
sw = docs / 'sw.js'
h = hashlib.sha256()
for f in sorted(p for p in docs.rglob('*') if p.is_file() and p != sw): h.update(f.name.encode()); h.update(f.read_bytes())
sw.write_text(re.sub(r"const BUILD = '[^']*'", f"const BUILD = '{h.hexdigest()[:12]}'", sw.read_text()))
print('firmware', m[1], len(fw), 'bytes; build', h.hexdigest()[:12])

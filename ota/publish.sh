#!/bin/bash
# Run after idf.py build with ESP-IDF active. Only the signed application is uploaded.
set -euo pipefail
cd "$(dirname "$0")/.."
host=${OTA_HOST:-$(git config --local --get mobilerf.otaHost 2>/dev/null || true)}
: "${host:?Set OTA_HOST to your SSH destination (user@host)}"
work=$(mktemp -d)
trap 'rm -f "$work"/{latest.json,MobileRF-*.bin,MobileRF-*.bin.gz,SHA256SUMS}; rmdir "$work"' EXIT
cp build/mobilerf.bin "$work/MobileRF-release.bin"
espsecure verify-signature --version 2 --keyfile secure_boot_signing_key.pem "$work/MobileRF-release.bin"
python3 - "$work" <<'PY'
from pathlib import Path
import gzip, hashlib, json, re, sys
out=Path(sys.argv[1])
source=out/'MobileRF-release.bin'
b=source.read_bytes()
v=Path('version.txt').read_text().strip()
if not (re.fullmatch(r'[0-9]{1,2}(\.[0-9]{1,2}){2}',v)
        and 8192<=len(b)<=0x1f0000 and len(b)%4096==0 and b[0]==0xe9 and b[12:14]==bytes([5,0])
        and b[48:80].split(bytes(1))[0]==v.encode() and b[80:112].split(bytes(1))[0]==b'mobilerf'
        and b[-4096]==0xe7):
    sys.exit('Invalid MobileRF ESP32-C3 build or version mismatch')
name='MobileRF-'+v+'.bin'
source.rename(out/name)
z=gzip.compress(b,compresslevel=9,mtime=0)
(out/(name+'.gz')).write_bytes(z)
meta=dict(model='mobilerf-esp32c3',version=v,size=len(b),gzipSize=len(z),sha256=hashlib.sha256(b).hexdigest())
(out/'latest.json').write_text(json.dumps(meta)+'\n')
(out/'SHA256SUMS').write_text(''.join(hashlib.sha256((out/n).read_bytes()).hexdigest()+'  '+n+'\n' for n in [name,name+'.gz','latest.json']))
print(meta)
PY
# Stage on the same filesystem. Publish the manifest only after both payloads.
COPYFILE_DISABLE=1 tar -C "$work" -cf - latest.json SHA256SUMS "MobileRF-$(cat version.txt).bin" "MobileRF-$(cat version.txt).bin.gz" |
ssh "$host" 'sudo -n bash -euc '\''
  cd /var/www/mobilerf/ota
  exec 9>/run/lock/mobilerf-ota.lock
  flock 9
  tmp=$(mktemp -d .stage.XXXXXXXX)
  trap "rm -rf -- $tmp" EXIT
  tar --no-same-owner -xf - -C "$tmp"
  (cd "$tmp"; sha256sum -c SHA256SUMS)
  for f in "$tmp"/*.bin; do
    name=$(basename "$f")
    gzip -dc "$f.gz" | cmp - "$f"
    if test -e "$name"; then cmp "$f" "$name" || { echo "Version already published"; exit 1; }; fi
    if test -e latest.json; then
      python3 -c "import json,sys; ver=lambda f:tuple(map(int,json.load(open(f))[\"version\"].split(\".\"))); sys.exit(int(ver(sys.argv[1])<ver(sys.argv[2])))" "$tmp/latest.json" latest.json
    fi
    chmod 644 "$f" "$f.gz" "$tmp/latest.json"
    mv "$f.gz" "$name.gz"
    mv "$f" "$name"
    mv "$tmp/latest.json" latest.json
  done
'\'''

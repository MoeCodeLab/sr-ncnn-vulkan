import sys, base64, zipfile, pathlib, io, hashlib, csv
from pathlib import Path
def digest(data):
    return 'sha256='+base64.urlsafe_b64encode(hashlib.sha256(data).digest()).rstrip(b'=').decode('ascii')
arch=sys.argv[1]
p,=Path('out/main').glob('*manylinux*'+arch+'.whl')
with zipfile.ZipFile(p) as z:
    names=z.namelist()
    assert any('libgomp-' in n for n in names)
    record,=[n for n in names if n.endswith('.dist-info/RECORD')]
    files={n:z.read(n) for n in names if not n.endswith('/') and n!=record}
for f,origin in [('libgomp-copyright','/usr/share/doc/libgomp1/copyright'),('GPL-3','/usr/share/common-licenses/GPL-3')]:
    files[record[:-6]+'licenses/'+f]=Path(origin).read_bytes()
manifest=io.StringIO()
writer=csv.writer(manifest)
with zipfile.ZipFile(p.with_suffix('.tmp'),'w',zipfile.ZIP_DEFLATED,compresslevel=6) as z:
    for n,data in files.items():
        z.writestr(n,data)
        writer.writerow([n,digest(data),len(data)])
    writer.writerow([record,'',''])
    z.writestr(record,manifest.getvalue())
p.with_suffix('.tmp').replace(p)
print('Added GCC runtime and GPL license text to',p)

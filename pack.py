"""Include the buildable sources in the only distributed file, not in a runtime folder."""
from pathlib import Path
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED
import sys
root=Path(__file__).resolve().parent
files=[root/i for i in ('CMakeLists.txt','pack.py','library.rc.in','LICENSE','NOTICE.txt')]
for directory in ('src','sdk','data','minhook','imgui'):
    files.extend(p for p in (root/directory).rglob('*') if p.is_file())
with ZipFile(sys.argv[1],'w') as archive:
    for path in sorted(files):
        fn=path.relative_to(root).as_posix()
        assert path.suffix.lower() not in ('.dll','.exe','.asi','.obj','.pdb','.lib','.rpf')
        info=ZipInfo(fn,(2026,12,17,0,0,0))
        archive.writestr(info,path.read_bytes(),compress_type=ZIP_DEFLATED,compresslevel=9)


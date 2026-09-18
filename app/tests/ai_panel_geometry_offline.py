import os,shlex,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as folder:
 binary=str(Path(folder)/'geometry')
 subprocess.run([*shlex.split(os.environ.get('CXX','g++')),'-std=c++17','-Wall','-Wextra','-Werror',str(root/'tests/ai_panel_geometry_offline.cc'),'-o',binary],check=True)
 subprocess.run([binary],check=True)

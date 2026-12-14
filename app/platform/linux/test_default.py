"""A usable SDK must not let a normal Linux configure silently create a pilot."""
import subprocess
import sys
from tempfile import TemporaryDirectory

cmake, app, generator, sdk = sys.argv[1:]
with TemporaryDirectory(prefix="rooted-default-") as build:
    result = subprocess.run(
        [cmake, "-S", app, "-B", build, "-G", generator,
         "-DCMAKE_BUILD_TYPE=Release", "-DCEF_ROOT=" + sdk],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
    if result.returncode == 0 or "-DROOTED_LINUX_PILOT=ON" not in result.stdout:
        raise SystemExit("Expected an explicit opt-in diagnostic:\n" + result.stdout)

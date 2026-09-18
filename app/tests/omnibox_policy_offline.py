#!/usr/bin/env python3
import pathlib, subprocess, tempfile
root=pathlib.Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as folder:
 exe=pathlib.Path(folder)/'omnibox-policy'
 subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-I'+str(root/'src'),str(root/'tests/omnibox_policy_offline.cc'),'-o',str(exe)],check=True)
 subprocess.run([str(exe)],check=True)

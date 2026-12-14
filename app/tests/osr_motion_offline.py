#!/usr/bin/env python3
# 8.9.10.13: builds and runs the offline contract of the native OSR motion engine.
import pathlib, subprocess, tempfile
root=pathlib.Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as folder:
 exe=pathlib.Path(folder)/'osr-motion'
 subprocess.run(['g++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-I'+str(root/'src'),str(root/'tests/osr_motion_offline.cc'),str(root/'src/osr_motion.cc'),str(root/'src/osr_shader.cc'),'-o',str(exe)],check=True)
 subprocess.run([str(exe)],check=True)

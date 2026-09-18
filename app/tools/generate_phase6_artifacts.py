#!/usr/bin/env python3
"""Compatibility entry point. All API artifacts use the checked contract now."""
from pathlib import Path
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[1]
subprocess.run([sys.executable, str(ROOT / "ui-source/build.py"), str(ROOT)], check=True)

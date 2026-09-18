#!/usr/bin/env python3
"""Legacy nested entry point; never maintain another handwritten API list."""
from pathlib import Path
import runpy

ROOT = Path(__file__).resolve().parents[2]
runpy.run_path(str(ROOT / "tools" / "generate_phase6_artifacts.py"), run_name="__main__")

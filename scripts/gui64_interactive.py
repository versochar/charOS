#!/usr/bin/env python3
"""Eski wlcomp64 etkilesimli testi kaldirildi; i3 QMP testine yonlendirir."""
import os
import subprocess
import sys

here = os.path.dirname(os.path.abspath(__file__))
script = os.path.join(here, "i3_qmp_test.py")
sys.exit(subprocess.call([sys.executable, script]))

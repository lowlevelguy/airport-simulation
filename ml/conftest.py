"""Makes the repository root importable, so the tests import the package as ml.*."""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

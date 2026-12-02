"""Adapts GNU warning flags to the clang-cl command-line frontend.

tgfx and libpag append -Werror/-Weffc++/-Wconversion/-pedantic unconditionally. The clang-cl
autotest lane drops those flags, including per-warning -Werror= forms, instead of editing
third-party CMake. Bare -Wall is forwarded to the Clang frontend so it does not enable
-Weverything through clang-cl's /Wall option.
"""

import subprocess
import sys

DROP_FLAGS = {"-pedantic", "-Weffc++", "-Wconversion", "-Werror"}

arguments = [
    "/clang:-Wall" if argument == "-Wall" else argument
    for argument in sys.argv[1:]
    if argument not in DROP_FLAGS and not argument.startswith("-Werror=")
]
sys.exit(subprocess.call(arguments))

#!/usr/bin/env python3
"""vkm - the project tool for vkmEngine. `vkm -h` lists the commands, and the work is in vkmcli/.

vkm reads, writes and prints everything as UTF-8, as the engine does, whatever the system's code page is.
"""

import sys

from vkmcli.cli import main

if __name__ == "__main__":
    sys.exit(main())

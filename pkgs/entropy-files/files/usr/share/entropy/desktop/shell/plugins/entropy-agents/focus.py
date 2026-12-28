#!/usr/bin/entropy-files
# Entropy's own program does this (docs/files.md). The lines below are for those who start this file with Python.
import os, sys
os.execv("/usr/bin/entropy-files", ["entropy-files", os.path.abspath(__file__), *sys.argv[1:]])

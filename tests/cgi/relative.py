#!/usr/bin/python3
# Test CGI: opens dado.txt by a RELATIVE path (needs cwd = script directory).
import sys

with open("dado.txt") as f:
    data = f.read()
sys.stdout.write("Content-Type: text/plain\r\n\r\n")
sys.stdout.write(data)

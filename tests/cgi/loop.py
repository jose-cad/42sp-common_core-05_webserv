#!/usr/bin/python3
# Test CGI: sends the headers and then loops forever.
import sys

sys.stdout.write("Content-Type: text/plain\r\n\r\n")
sys.stdout.flush()
while True:
    pass

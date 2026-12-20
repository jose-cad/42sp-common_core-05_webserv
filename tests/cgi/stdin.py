#!/usr/bin/python3
# Test CGI: reads stdin until EOF, ignoring CONTENT_LENGTH on purpose.
import sys

data = sys.stdin.read()
sys.stdout.write("Content-Type: text/plain\r\n\r\n")
sys.stdout.write("STDIN=" + data + "\n")

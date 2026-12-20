#!/usr/bin/python3
# Test CGI: echoes the working directory, the environment and the request body.
import os
import sys

# RFC 3875: read at most CONTENT_LENGTH bytes from stdin.
length = int(os.environ.get("CONTENT_LENGTH") or 0)
body = sys.stdin.read(length) if length > 0 else ""
sys.stdout.write("Content-Type: text/plain\r\n\r\n")
sys.stdout.write("cwd=" + os.getcwd() + "\n")
for name in sorted(os.environ):
    sys.stdout.write(name + "=" + os.environ[name] + "\n")
sys.stdout.write("BODY=" + body + "\n")

#!/usr/bin/python3
# Test CGI: returns a Set-Cookie header and a simple body.
import sys

sys.stdout.write("Set-Cookie: t=1\r\n")
sys.stdout.write("Content-Type: text/plain\r\n\r\n")
sys.stdout.write("cookie set\n")

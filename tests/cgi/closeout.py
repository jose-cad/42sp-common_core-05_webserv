#!/usr/bin/python3
# Test CGI: sends a complete response, closes stdout and keeps running for 20 s.
import os
import time

os.write(1, b"Content-Type: text/plain\r\n\r\nbye\n")
os.close(1)
time.sleep(20)

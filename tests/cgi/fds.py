#!/usr/bin/python3
# Test CGI: lists the open file descriptors, one "fd=N target=T" per line.
# The fd opened by listdir itself shows up as "<gone>" (it is closed by the
# time readlink runs) or as /proc/<pid>/fd.
import os
import sys

fds = sorted(int(name) for name in os.listdir("/proc/self/fd"))
out = ["Content-Type: text/plain\r\n\r\n"]
for fd in fds:
    try:
        target = os.readlink("/proc/self/fd/%d" % fd)
    except OSError:
        target = "<gone>"
    out.append("fd=%d target=%s\n" % (fd, target))
sys.stdout.write("".join(out))

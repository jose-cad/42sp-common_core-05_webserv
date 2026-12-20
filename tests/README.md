# Tests

Integration tests for webserv. They use only the Python 3 standard library and
talk to the server through raw sockets.

From the repository root:

```
make && python3 tests/run_tests.py [IDs] [--skip-slow]
```

- No arguments runs every case (T01 to T61); `python3 tests/run_tests.py T07 T08` runs only those.
- `--skip-slow` skips the cases that take more than 10 s (T15, T53).
- The main server is started with `./webserv tests/test.conf` (ports 8180 and 8181).
  Cases that need a special configuration start their own instances on ports 8190+
  from configs generated in a temporary directory.
- Each case prints `PASS` or `FAIL` with the expected and the obtained value. The exit
  status is non-zero if any case fails.

Cleanup: everything created in `tests/www/upload/` is removed (except `.gitkeep`), and
the run fails if it leaves new `/tmp/webserv_*` files or orphan CGI processes behind.
Cases T22 to T24 create and remove `tests/www/locked/` themselves (they are skipped
when running as root, where permission bits are not enforced).

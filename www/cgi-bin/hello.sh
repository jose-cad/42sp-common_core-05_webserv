#!/bin/sh
# Shell CGI (second CGI type): echoes the method, the query string and the body.
printf 'Content-Type: text/plain\r\n\r\n'
echo "REQUEST_METHOD=$REQUEST_METHOD"
echo "QUERY_STRING=$QUERY_STRING"
if [ -n "$CONTENT_LENGTH" ] && [ "$CONTENT_LENGTH" -gt 0 ]; then
    printf 'BODY='
    head -c "$CONTENT_LENGTH"
    echo
fi

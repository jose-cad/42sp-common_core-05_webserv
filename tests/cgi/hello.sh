#!/bin/sh
# Test CGI (sh): headers, REQUEST_METHOD, QUERY_STRING and the request body.
printf 'Content-Type: text/plain\r\n\r\n'
echo "REQUEST_METHOD=$REQUEST_METHOD"
echo "QUERY_STRING=$QUERY_STRING"
printf 'BODY='
if [ "${CONTENT_LENGTH:-0}" -gt 0 ]; then
    head -c "$CONTENT_LENGTH"
fi
echo

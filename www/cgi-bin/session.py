#!/usr/bin/env python3
# Cookie demo through CGI: the visit counter lives in the cookie itself (client side).
# The server-side session bonus is the /session_login -> /session_profile flow in C++;
# this script uses its own cookie name so it never overwrites that session_id.
import os
import time

visits = 0
for cookie in os.environ.get('HTTP_COOKIE', '').split(';'):
    name, _, value = cookie.strip().partition('=')
    if name == 'cgi_visits' and value.isdigit():
        visits = int(value)
visits += 1

html_content = """<!DOCTYPE html>
<html>
<head>
    <title>Cookie Demo (CGI)</title>
    <style>
        body { font-family: Arial, sans-serif; margin: 40px; background-color: #f4f4f9; }
        .container { background: white; padding: 30px; border-radius: 10px; box-shadow: 0 0 10px rgba(0,0,0,0.1); }
        h1 { color: #333; }
        .info { margin-top: 20px; padding: 15px; background-color: #e8f4f8; border-left: 4px solid #2196F3; }
        .success { background-color: #d4edda; border-left-color: #28a745; }
        .visit-badge { display: inline-block; background: #2196F3; color: white; padding: 5px 10px; border-radius: 20px; font-weight: bold; }
    </style>
</head>
<body>
    <div class="container">
        <h1>🍪 Cookie Demo (CGI)</h1>
        <p>This Python CGI reads the <code>HTTP_COOKIE</code> variable and answers with <code>Set-Cookie</code>.</p>

        <div class="info success">
            <p><strong>Visits counted by the cookie:</strong> <span class="visit-badge">""" + str(visits) + """</span></p>
            <p><strong>Generated at:</strong> """ + time.strftime("%Y-%m-%d %H:%M:%S") + """</p>
        </div>

        <div class="info">
            <h3>Try this</h3>
            <ul>
                <li><a href="/cgi-bin/session.py">Refresh this page</a>: the counter goes up by one</li>
                <li>Open it in a private window: the counter starts again at 1</li>
                <li>DevTools (F12) → Application → Cookies shows <code>cgi_visits</code></li>
                <li><code>curl -i -H "Cookie: cgi_visits=41" http://localhost:8080/cgi-bin/session.py</code> answers 42</li>
            </ul>
        </div>

        <div class="info" style="background-color: #fff3cd; border-left-color: #ffc107;">
            <p>Here the data is stored in the browser. For a session stored on the server
            (random <code>session_id</code> cookie, data kept by the C++ server), use
            <a href="/session_login">/session_login</a>.</p>
        </div>
    </div>
</body>
</html>
"""

print("Content-Type: text/html\r")
print("Set-Cookie: cgi_visits=" + str(visits) + "; Path=/; Max-Age=3600\r")
print("\r")
print(html_content)

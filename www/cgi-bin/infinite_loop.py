#!/usr/bin/env python3
# Script de teste: Loop infinito para validar timeout do servidor (30s)
# O servidor deve interromper este script após 30 segundos e retornar 504 Gateway Timeout

import sys

print("Content-Type: text/plain\r")
print("\r")
print("Starting infinite loop... Server should timeout after 30 seconds")
sys.stdout.flush()

# Loop infinito - servidor vai matar após 30s
while True:
    pass

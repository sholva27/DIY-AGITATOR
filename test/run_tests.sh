#!/bin/sh
# Tests de la logique sur PC : sh test/run_tests.sh  (g++ requis, aucune carte necessaire)
set -e
cd "$(dirname "$0")"
cmp ../stirrer_project/protocol.h ../bioreactor_client_example/protocol.h
g++ -std=c++17 -O2 -Wall -Wextra -I../stirrer_project test_core.cpp -o test_core
./test_core

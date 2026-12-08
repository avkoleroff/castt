#!/bin/bash

g++ -std=c++17 -Wall -Wextra main.cpp parser/parser.cpp \
    parser/semancer/semancer.cpp -o compiler && ./compiler

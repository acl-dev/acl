#!/bin/sh

valgrind --tool=memcheck --leak-check=yes -v ./master_web alone master_web.cf

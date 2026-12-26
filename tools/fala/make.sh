#!/bin/sh
# Rebuild app/fala/fala_font.h (needs python3 with fontTools and brotli).
# Only the letters of the fixed titles come from Asimovian: Flash is tight.
cd "$(dirname "$0")" && python3 gen_font.py ../../app/fala/fala_font.h --icons icons.json --loose 3 --fit 0.009 --fit-icons 0.006 \
  --asimovian "ADEGHLMPRSTWabcdefghijklmnoprstuvwxy" \
  --hanken "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.-+/?',#%"

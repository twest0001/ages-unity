#!/usr/bin/env python3
"""Writes a Unity .meta next to each given file or folder that lacks one (random guid)."""
import os, sys, uuid
for p in sys.argv[1:]:
    p = p.rstrip('/')
    m = p + '.meta'
    if os.path.exists(m):
        continue
    with open(m, 'w') as f:
        if os.path.isdir(p):
            f.write('fileFormatVersion: 2\nguid: %s\nfolderAsset: yes\nDefaultImporter:\n  externalObjects: {}\n  userData: \n  assetBundleName: \n  assetBundleVariant: \n' % uuid.uuid4().hex)
        else:
            f.write('fileFormatVersion: 2\nguid: %s\n' % uuid.uuid4().hex)

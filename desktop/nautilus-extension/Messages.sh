#!/usr/bin/env bash

$XGETTEXT -L Python `find . -name '*.py'` -o $podir/conduit-nautilus-extension.pot

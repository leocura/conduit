#!/usr/bin/env bash

$XGETTEXT `find . -name '*.cpp' -o -name '*.qml'` -o $podir/conduit-app.pot

#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Marknote fork contributors
# SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
#
# Makes mathjax_bundle.js from mathjax_entry.js and MathJax (needs Node.js and npm).

set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
version="${1:-3.2.2}"
tmp="$(mktemp -d)"
trap 'rm -rf "${tmp}"' EXIT

cd "${tmp}"
npm init -y > /dev/null
npm install --no-audit --no-fund "mathjax-full@${version}" esbuild@0.28.2
cp "${here}/mathjax_entry.js" entry.js
{
    echo "// SPDX-FileCopyrightText: The MathJax Consortium (MathJax ${version}, https://www.mathjax.org)"
    echo "// SPDX-License-Identifier: Apache-2.0"
    echo "// Made by update-mathjax.sh from mathjax_entry.js: do not edit."
    npx esbuild entry.js --bundle --minify --target=es2016 --format=iife --legal-comments=none
} > "${here}/mathjax_bundle.js"
echo "Made ${here}/mathjax_bundle.js from MathJax ${version}."

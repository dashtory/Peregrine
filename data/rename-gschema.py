#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Writes a GSettings schema or override file with the application's schema
# id, path and gettext domain, so the sources can keep upstream's names.
#
# Usage: rename-gschema.py INPUT OUTPUT SCHEMA_ID GETTEXT_DOMAIN

import re
import sys

UPSTREAM_ID = 'org.gnome.nautilus'
UPSTREAM_DOMAIN = 'nautilus'


def rename(text, schema_id, gettext_domain, require_id=True):
    upstream_path = '/' + UPSTREAM_ID.replace('.', '/') + '/'
    schema_path = '/' + schema_id.replace('.', '/') + '/'

    # Ids appear quoted in schemas ("org.gnome.nautilus.preferences") and as
    # group names in overrides ([org.gnome.nautilus.preferences]).
    text, ids = re.subn(r'(?<=["\[])' + re.escape(UPSTREAM_ID) + r'(?=[."\]])',
                        schema_id, text)
    if ids == 0 and require_id:
        raise ValueError(f'no {UPSTREAM_ID!r} id found; has the upstream schema changed?')

    text = text.replace(f'"{upstream_path}', f'"{schema_path}')
    text = text.replace(f'gettext-domain="{UPSTREAM_DOMAIN}', f'gettext-domain="{gettext_domain}')
    return text


def main(input_path, output_path, schema_id, gettext_domain):
    with open(input_path, encoding='utf-8') as f:
        text = f.read()

    try:
        # An override may be empty; a schema always names its id.
        text = rename(text, schema_id, gettext_domain,
                      require_id=input_path.endswith('.gschema.xml'))
    except ValueError as e:
        sys.exit(f'{input_path}: {e}')

    with open(output_path, 'w', encoding='utf-8') as f:
        f.write(text)


if __name__ == '__main__':
    if len(sys.argv) != 5:
        sys.exit('usage: rename-gschema.py INPUT OUTPUT SCHEMA_ID GETTEXT_DOMAIN')
    main(*sys.argv[1:])

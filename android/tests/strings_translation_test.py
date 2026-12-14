#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Every translatable string exists in every UI language, with the same placeholders and no empty text
(device-free; lint enforces the key set on APK builds, this also covers placeholders and Android escaping)."""
from collections import Counter
from pathlib import Path
import re
import unittest
import xml.etree.ElementTree as ET

RES = Path(__file__).resolve().parents[1] / 'app/src/main/res'
# Simplified Chinese plus the four languages iOS and the computer launcher also ship (es / fr / ja / zh-Hant).
TRANSLATIONS = ('values-zh', 'values-es', 'values-fr', 'values-ja', 'values-b+zh+Hant')
PLACEHOLDER = re.compile(r'%(?:\d+\$)?[sd]|%%|\{\d+\}')


def strings(directory, translatable_only=False):
    nodes = ET.parse(RES / directory / 'strings.xml').getroot().findall('string')
    return {n.attrib['name']: n.text or '' for n in nodes
            if not (translatable_only and n.attrib.get('translatable') == 'false')}


def placeholders(text):
    return Counter(PLACEHOLDER.findall(text))


def unescaped_quote(text):
    """aapt2 rejects a bare ' or " (and a leading @ / ? is read as a reference): each must carry a backslash."""
    if text[:1] in ('@', '?'):
        return True
    return re.search(r'(?<!\\)[\'"]', text) is not None


class StringsTranslationTest(unittest.TestCase):
    def test_every_language_covers_every_translatable_string(self):
        source = set(strings('values', translatable_only=True))
        for directory in TRANSLATIONS:
            with self.subTest(directory):
                self.assertEqual(source, set(strings(directory)))

    def test_untranslatable_strings_are_not_copied(self):
        fixed = set(strings('values')) - set(strings('values', translatable_only=True))
        self.assertTrue(fixed)
        for directory in TRANSLATIONS:
            with self.subTest(directory):
                self.assertEqual(set(), fixed & set(strings(directory)))

    def test_placeholders_match_the_source(self):
        source = strings('values', translatable_only=True)
        for directory in TRANSLATIONS:
            translated = strings(directory)
            for name, text in source.items():
                with self.subTest(directory=directory, name=name):
                    self.assertEqual(placeholders(text), placeholders(translated.get(name, '')))

    def test_no_empty_text_and_escaped_quotes(self):
        for directory in TRANSLATIONS:
            for name, text in strings(directory).items():
                with self.subTest(directory=directory, name=name):
                    self.assertTrue(text.strip())
                    self.assertFalse(unescaped_quote(text), text)

    def test_rules_catch_broken_entries(self):
        # Hand-written expectations: each rule turns red on the shape of mistake it exists for.
        self.assertEqual(Counter({'%1$s': 1, '%2$d': 1}), placeholders('%1$s · %2$d files'))
        self.assertNotEqual(placeholders('%1$s and %2$s'), placeholders('%1$s and %1$s'))
        self.assertNotEqual(placeholders('%1$d%%'), placeholders('%1$d'))
        self.assertEqual(Counter({'{0}': 1}), placeholders('Played {0} min'))
        self.assertTrue(unescaped_quote("l'app"))
        self.assertFalse(unescaped_quote("l\\'app"))
        self.assertTrue(unescaped_quote('@string/x'))
        self.assertFalse(unescaped_quote('« %1$s »'))


if __name__ == '__main__':
    unittest.main()

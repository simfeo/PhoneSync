"""Fill in missing translations for both apps through DeepL.

    python tools/translate.py --key <deepl key file> [--dry-run]

The key file holds the DeepL API key on its first line; DEEPL_KEY_FILE works instead of
--key. Run from the repository root.

- Android: android/app/src/main/res/values/strings.xml is the source; every
  values-<lang>/strings.xml receives the keys it lacks.
- Windows: every windows/translations/phonesync_<lang>.ts receives a translation for each
  message still marked unfinished. Refresh the .ts files from the sources first with
  `cmake --build windows/build --target update_translations`.

Only missing entries are sent, so re-running costs nothing and never overwrites a
translation corrected by hand. Placeholders (%1, %n, %1$s) are wrapped in a tag DeepL
leaves alone, because a reordered or mangled placeholder breaks the string at runtime.
"""
import argparse
import glob
import io
import os
import re
import sys
import time

# Language code used in file names -> DeepL target. Portuguese and Chinese need the
# regional form; DeepL rejects a bare "PT" and warns on a bare "ZH".
TARGETS = {
    'de': 'DE',
    'es': 'ES',
    'fr': 'FR',
    'it': 'IT',
    'ja': 'JA',
    'ko': 'KO',
    'pt': 'PT-PT',
    'uk': 'UK',
    'zh': 'ZH-HANS',
}

ANDROID_RES = os.path.join('android', 'app', 'src', 'main', 'res')
ANDROID_BASE = os.path.join(ANDROID_RES, 'values', 'strings.xml')
QT_TS_GLOB = os.path.join('windows', 'translations', 'phonesync_*.ts')

ANDROID_PLACEHOLDER = re.compile(r'%(?:\d+\$)?[sdfx]|%%')
QT_PLACEHOLDER = re.compile(r'%(?:\d+|n)')

# Short UI labels are ambiguous on their own ("Auto" came back as "car" in Japanese).
CONTEXT = ('These are short user interface strings (buttons, labels, status messages) of PhoneSync, '
           'an app that copies new photos and videos from an Android phone into a photo archive '
           'folder on a Windows PC, over USB or Wi-Fi. "Auto" means the folder date is chosen '
           'automatically. Keep translations short.')

# The house style keeps long dashes out of every file on disk.
DASHES = {'—': ' - ', '–': '-'}


def ascii_log(text):
    print(text.encode('ascii', 'replace').decode('ascii'), flush=True)


def no_dashes(s):
    for dash, plain in DASHES.items():
        s = s.replace(dash, plain)
    return re.sub(r'  +', ' ', s)


def xml_unescape(s):
    for entity, ch in (('&lt;', '<'), ('&gt;', '>'), ('&quot;', '"'), ('&apos;', "'"), ('&#39;', "'")):
        s = s.replace(entity, ch)
    return s.replace('&amp;', '&')


def protect(s, pattern):
    return pattern.sub(lambda m: '<ph>%s</ph>' % m.group(0), s)


def unprotect(s):
    # DeepL escapes its own output in XML tag mode; undo that after dropping the tags.
    return xml_unescape(re.sub(r'</?ph>', '', s))


def translate(client, texts, target):
    """One request per language, retried through DeepL's load shedding (HTTP 429).

    Informal address, like 7UI; without it DeepL decides per sentence and a screen ends up
    mixing "du" and "Sie". The prefer_ form is ignored for languages without the distinction.
    """
    import deepl
    delay = 5
    for _ in range(6):
        try:
            return client.translate_text(texts, target_lang=target, tag_handling='xml', ignore_tags=['ph'],
                                         formality='prefer_less', context=CONTEXT)
        except deepl.exceptions.TooManyRequestsException:
            ascii_log('  busy, retrying in %ds' % delay)
            time.sleep(delay)
            delay *= 2
    raise SystemExit('DeepL stayed busy for %s, try again later' % target)


def check_placeholders(src, out, pattern, where):
    if sorted(pattern.findall(src)) != sorted(pattern.findall(out)):
        ascii_log('  WARNING placeholders changed in %s' % where)


# ---------------------------------------------------------------- Android

def android_entries(path):
    text = io.open(path, encoding='utf-8').read()
    out = []
    for attrs, value in re.findall(r'<string ([^>]*)>(.*?)</string>', text, re.S):
        if 'translatable="false"' in attrs:
            continue
        name = re.search(r'name="([^"]+)"', attrs)
        if name:
            out.append((name.group(1), value))
    return out


def android_unescape(s):
    return xml_unescape(s.replace("\\'", "'").replace('\\"', '"'))


def android_escape(s):
    s = s.replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;')
    return s.replace("'", "\\'").replace('"', '\\"')


def android_work():
    base = android_entries(ANDROID_BASE)
    jobs = []
    for lang in TARGETS:
        path = os.path.join(ANDROID_RES, 'values-%s' % lang, 'strings.xml')
        have = {k for k, _ in android_entries(path)} if os.path.exists(path) else set()
        missing = [(k, v) for k, v in base if k not in have]
        ascii_log('android %-3s %d to translate' % (lang, len(missing)))
        if missing:
            jobs.append((lang, path, missing))
    return jobs


def android_apply(client, lang, path, missing):
    english = [android_unescape(v) for _, v in missing]
    results = translate(client, [protect(s, ANDROID_PLACEHOLDER) for s in english], TARGETS[lang])
    lines = []
    for (key, _), src, result in zip(missing, english, results):
        value = no_dashes(unprotect(result.text))
        check_placeholders(src, value, ANDROID_PLACEHOLDER, 'android/%s/%s' % (lang, key))
        lines.append('    <string name="%s">%s</string>\n' % (key, android_escape(value)))

    if os.path.exists(path):
        text = io.open(path, encoding='utf-8').read()
        text = text.replace('</resources>', ''.join(lines) + '</resources>')
    else:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        text = '<?xml version="1.0" encoding="utf-8"?>\n<resources>\n' + ''.join(lines) + '</resources>\n'
    with io.open(path, 'w', encoding='utf-8', newline='\n') as fh:
        fh.write(text)


# ---------------------------------------------------------------- Qt

MESSAGE = re.compile(r'(<message>\s*<source>)(.*?)(</source>.*?)<translation type="unfinished"\s*(?:/>|></translation>)', re.S)


def qt_lang(path):
    code = re.search(r'phonesync_(\w+)\.ts$', path).group(1)
    return code.split('_')[0]


def qt_work():
    jobs = []
    for path in sorted(glob.glob(QT_TS_GLOB)):
        lang = qt_lang(path)
        if lang not in TARGETS:
            continue
        text = io.open(path, encoding='utf-8').read()
        missing = [xml_unescape(m.group(2)) for m in MESSAGE.finditer(text)]
        ascii_log('windows %-3s %d to translate' % (lang, len(missing)))
        if missing:
            jobs.append((lang, path, missing))
    return jobs


def qt_apply(client, lang, path, missing):
    results = translate(client, [protect(s, QT_PLACEHOLDER) for s in missing], TARGETS[lang])
    translated = iter(results)
    text = io.open(path, encoding='utf-8').read()

    def fill(match):
        src = xml_unescape(match.group(2))
        value = no_dashes(unprotect(next(translated).text))
        check_placeholders(src, value, QT_PLACEHOLDER, 'windows/%s: %s' % (lang, src[:40]))
        escaped = value.replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;')
        return '%s%s%s<translation>%s</translation>' % (match.group(1), match.group(2), match.group(3), escaped)

    text = MESSAGE.sub(fill, text)
    with io.open(path, 'w', encoding='utf-8', newline='\n') as fh:
        fh.write(text)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dry-run', action='store_true', help='report what is missing and translate nothing')
    ap.add_argument('--key', default=os.environ.get('DEEPL_KEY_FILE'), help='file with the DeepL API key')
    args = ap.parse_args()

    android = android_work()
    qt = qt_work()
    if args.dry_run or not (android or qt):
        ascii_log('nothing written')
        return 0
    if not args.key:
        raise SystemExit('pass --key or set DEEPL_KEY_FILE')

    import deepl
    with io.open(args.key, encoding='utf-8') as fh:
        client = deepl.DeepLClient(fh.readline().strip())

    for lang, path, missing in android:
        ascii_log('android %s: translating %d' % (lang, len(missing)))
        android_apply(client, lang, path, missing)
    for lang, path, missing in qt:
        ascii_log('windows %s: translating %d' % (lang, len(missing)))
        qt_apply(client, lang, path, missing)
    ascii_log('done')
    return 0


if __name__ == '__main__':
    sys.exit(main())

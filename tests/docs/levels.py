"""The rules for the levels of the docs, one function each, which returns one line for each defect.

The place of a page gives its level. docs/README.md is level 0, docs/<part>.md level 1 and docs/<part>/<topic>.md level 2. The pages of BESIDE, the recipes and the reference stand beside the levels.
"""
import functools
import posixpath
import re
import textwrap
from collections import Counter
from pathlib import Path

# The size of a screen. A paragraph counts the rows that it wraps to, and a link counts as its text.
ROWS, COLUMNS = 60, 110
SCREENS = {'level 0': 1, 'level 1': 2, 'recipe': 1}
# The pages directly in docs/ that belong to no part.
BESIDE = ('getting-started.md', 'features.md', 'recipes.md')
# The folders of docs/ that belong to no part, and what a page in each of them is.
FOLDERS = {'recipes': 'recipe', 'reference': 'reference', 'api': 'other', 'pictures': 'other'}
# The sections that the page of every part has. The first has one bullet for each main idea.
IDEAS, TALKS, CODE = 'The ideas', 'What it talks to', 'Where the code is'
MOST_IDEAS, LEAST_IDEAS = 10, 5
# The most words that a sentence of an opening paragraph may have.
SENTENCE = 30
# Each folder directly in one of MAPPED is explained on the page of one part. '' is the root of the repository, and NOT_PARTS are the exceptions.
MAPPED = ('', 'src', 'src/engine', 'src/engine/system')
NOT_PARTS = ('docs',)


class Docs:
    """The pages of the tree at @p root, whose files are @p files. A page is named by its path from docs/."""

    def __init__(self, root, files):
        self.root = Path(root)
        self.files = sorted(files)
        self.pages = [f[len('docs/'):] for f in self.files if f.startswith('docs/') and f.endswith('.md')]

    @functools.lru_cache(maxsize=None)
    def text(self, page):
        return (self.root / 'docs' / page).read_text(encoding='utf-8')

    def level(self, page):
        folder, _, _ = page.rpartition('/')
        if page == 'README.md':
            return 'level 0'
        if not folder:
            return 'beside' if page in BESIDE else 'level 1'
        return FOLDERS.get(page.split('/')[0], 'level 2')

    def of(self, *levels):
        return [page for page in self.pages if self.level(page) in levels]

    def links(self, page):
        """The files that @p page links to, by their path from docs/."""
        here = posixpath.dirname(page)
        targets = re.findall(r'\]\(([^)\s#]+)(?:#[^)\s]*)?\)', self.text(page))
        return {posixpath.normpath(posixpath.join(here, target)) for target in targets if not re.match(r'[a-z]+:', target)}

    def section(self, page, title):
        """The text of @p page under the second-level heading @p title, or None if the page does not have it."""
        found = re.search(rf'^## {re.escape(title)}\n(.*?)(?=^## |\Z)', self.text(page), re.M | re.S)
        return found.group(1) if found else None


def rows(text):
    """How many rows of COLUMNS a reader sees of @p text. An HTML comment counts as none."""
    count, fenced = 0, False
    for line in text.rstrip('\n').split('\n'):
        if line.startswith('<!--'):
            continue
        if line.startswith('```'):
            fenced = not fenced
        if fenced or line.startswith(('|', '```')) or not line.strip():
            count += 1
        else:
            count += len(textwrap.wrap(re.sub(r'\[([^\]]*)\]\([^)]*\)', r'\1', line), COLUMNS))
    return count


def pages_past_their_size(docs):
    """The pages past the size of their level."""
    found = []
    for page in docs.pages:
        screens = SCREENS.get(docs.level(page))
        if screens and rows(docs.text(page)) > screens * ROWS:
            found.append(f'docs/{page}: {rows(docs.text(page))} rows, past the {screens * ROWS} of {docs.level(page)}')
    return found


def pages_not_linked_from_above(docs):
    """The pages that the page right above does not link."""
    def above(page):
        level = docs.level(page)
        if level == 'level 2':
            return [page.split('/')[0] + '.md']
        if level == 'recipe':
            return ['recipes.md']
        if level == 'reference':
            return ['README.md', *docs.of('level 1')]
        return ['README.md'] if level in ('level 1', 'beside') else []
    found = []
    for page in docs.pages:
        parents = above(page)
        if parents and not any(parent in docs.pages and page in docs.links(parent) for parent in parents):
            found.append(f'docs/{page}: not linked from docs/{parents[0]}')
    return found


def parts_missing_a_section(docs):
    """The pages of a part without one of its sections, or with too few or too many ideas."""
    found = []
    for page in docs.of('level 1'):
        found += [f'docs/{page}: no section "{title}"' for title in (IDEAS, TALKS, CODE) if docs.section(page, title) is None]
        ideas = len(re.findall(r'^- ', docs.section(page, IDEAS) or '', re.M))
        if docs.section(page, IDEAS) is not None and not LEAST_IDEAS <= ideas <= MOST_IDEAS:
            found.append(f'docs/{page}: {ideas} ideas, not {LEAST_IDEAS} to {MOST_IDEAS}')
    return found


def source_folders(files):
    """Every folder directly in one of MAPPED that holds one of @p files. The folders of MAPPED and NOT_PARTS, and the hidden ones, are left out."""
    found = set()
    for top in MAPPED:
        inside = top + '/' if top else ''
        found |= {inside + f[len(inside):].split('/')[0] for f in files if f.startswith(inside) and '/' in f[len(inside):]}
    return {folder for folder in found if folder not in MAPPED + NOT_PARTS and not folder.startswith('.')}


def folders_without_their_part(docs):
    """The source folders that are not on the page of exactly one part, and the parts that have the name of no folder on their page."""
    found, pages = [], {}
    for page in docs.of('level 1'):
        named = set(re.findall(r'`([\w./-]+)/`', docs.section(page, CODE) or ''))
        for folder in named:
            pages.setdefault(folder, []).append(page)
        if page[:-len('.md')] not in {folder.split('/')[-1] for folder in named}:
            found.append(f'docs/{page}: none of the folders under "{CODE}" is named {page[:-len(".md")]}')
    for folder in sorted(source_folders(docs.files)):
        on = pages.get(folder, [])
        if len(on) != 1:
            found.append(f'{folder}/: on {len(on)} parts\' pages{": " + ", ".join(sorted(on)) if on else ""}')
    return found


def opening(text):
    """The first block under the title of @p text, on one line. Empty if there is none."""
    blocks = [block for block in re.split(r'\n\s*\n', text.strip()) if block.strip()]
    return ' '.join(blocks[1].split()) if len(blocks) > 1 and blocks[0].startswith('# ') else ''


def openings_not_plain(docs):
    """The pages that do not open with a paragraph, or open with code or a long sentence."""
    found = []
    for page in docs.of('level 0', 'level 1', 'level 2', 'recipe', 'reference', 'beside'):
        said = opening(docs.text(page))
        if not re.match(r'[A-Z"\[]', said):
            found.append(f'docs/{page}: does not open with a paragraph')
            continue
        if '`' in said:
            found.append(f'docs/{page}: its opening paragraph names code')
        plain = re.sub(r'\[([^\]]*)\]\([^)]*\)', r'\1', said)
        for sentence in re.split(r'(?<=[.!?:])\s+', plain):
            if len(sentence.split()) > SENTENCE:
                found.append(f'docs/{page}: a sentence of {len(sentence.split())} words opens it: {sentence}')
    return found


def titles_shared(docs):
    """The pages that share their title. A search and the site list pages by their titles alone."""
    titles = {page: docs.text(page).split('\n', 1)[0] for page in docs.pages}
    many = {title for title, count in Counter(titles.values()).items() if count > 1}
    return [f'docs/{page}: another page is titled "{title}"' for page, title in titles.items() if title in many]

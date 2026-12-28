"""The docs and the tree agree where a machine can tell. Run by ctest, or with `python3 tests/docs/check_docs.py [engine root]`."""
import functools
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import levels
import reference

# Resolved, so a tree configured through a link compares as the folder it is.
ROOT = Path(sys.argv.pop(1) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]).resolve()
DOCS = ROOT / 'docs'
# What git holds or would add, so the answer is the same on every machine. Git lists a library under modules/ as one folder, so it is in MODULES and not in OURS.
LISTED = [f for f in subprocess.run(['git', '-C', str(ROOT), 'ls-files', '-z', '--cached', '--others',
                                     '--exclude-standard'], capture_output=True, check=True,
                                    encoding='utf-8').stdout.split('\0') if f]
OURS = sorted(f for f in LISTED if (ROOT / f).is_file())
MODULES = sorted({f.split('/')[1] for f in LISTED if f.startswith('modules/')
                  and (ROOT / 'modules' / f.split('/')[1]).is_dir()})
# The engine's own libraries, as folders from the root.
LIBRARIES = [f'modules/{name}' for name in MODULES if name.startswith('vkm')]
# Every file under modules/, the libraries' own among them.
MODULE_FILES = []
for folder, inside, files in os.walk(ROOT / 'modules'):
    inside[:] = [name for name in inside if name != '.git']
    within = Path(folder).relative_to(ROOT).as_posix()
    MODULE_FILES.extend(f'{within}/{name}' for name in files)
MODULE_FILES.sort()
# What the build reads of the libraries from others, by how its paths begin. The rest of a library is its tests, its tools and what those need.
BUILT_FROM_OTHERS = (
    'modules/bc7e/', 'modules/cgltf/cgltf.h', 'modules/glm/glm/', 'modules/imgui/backends/', 'modules/imgui/im',
    'modules/imgui/misc/cpp/', 'modules/json/include/', 'modules/meshoptimizer/src/', 'modules/mikktspace/',
    'modules/stb/stb_', 'modules/tracy/public/', 'modules/ufbx/ufbx.', 'modules/vkmAudio/modules/miniaudio/miniaudio.',
    'modules/vkmOpenGL/modules/glad/', 'modules/vkmPlatform/modules/glfw/include/',
    'modules/vkmPlatform/modules/glfw/src/', 'modules/xatlas/source/xatlas/',
)
# An example's README is its guide, which the site shows among the docs.
PAGES = ([ROOT / f for f in OURS if f.startswith('docs/') and f.endswith('.md')] + [ROOT / 'README.md', ROOT / 'CONTRIBUTING.md']
         + [ROOT / f for f in OURS if re.fullmatch(r'examples/[^/]+/README\.md', f)])
SOURCE_EXTENSIONS = ('.h', '.cpp')

# What names a graphics API. GLFW is the window library, and a library's name in the build info (vkmOpenGL) is no use of it.
GL_CALL = r'\bgl(?!TF\b)[A-Z]\w*\s*\('  # a call: glDrawArrays(
GRAPHICS_API = re.compile('|'.join([
    r'\bGL[A-Z][a-z]\w*',                  # a backend class: GLBackend, GLAssetMirror
    r'\b(?:GL|OpenGL)::',                  # a library's namespace
    GL_CALL,
    r'\bGL[a-z]\w*', r'\bGL_[A-Z]',        # a type or an enum: GLuint, GL_TEXTURE_2D
    r'glew|GLEW|glad', r'\b(?:OpenGL|opengl\w*|EGL)\b',
    r'\b[Vv]ulkan\b', r'\bVk[A-Z]\w*', r'\bvk[A-Z]\w*\s*\(', r'\bVK_[A-Z]',
    r'#\s*include\s*[<"](?:GL/|gl_[^">]*\.h|glew|glad/|vulkan/|vkm_opengl/|vkm_vulkan/)',
]))
# A path into a backend's place cites it. It does not use the API.
BACKEND_CITATION = re.compile(r'\b(?:shaders|src/backend|tests(?:/\w+)*)/(?:opengl|vulkan)/[\w./-]*')
APIS = ('opengl', 'vulkan')


# The draws of Math::Rng and Math::Random. The functions that wrap a draw or take a generator are found in the tree.
RNG_DRAWS = {'nextU32', 'nextFloat', 'nextInt', 'nextBool'}
RANDOM_DRAWS = r'Random::(?:value|range|boolean)'
NOT_A_CALL = {'if', 'while', 'for', 'switch', 'return', 'sizeof', 'alignof', 'decltype', 'catch',
              'static_assert'}


@functools.lru_cache(maxsize=None)
def code_only(source):
    """@p source with its comments, strings and character literals blanked, offsets kept."""
    blank = lambda m: re.sub(r'[^\n]', ' ', m.group(0))
    pattern = r'//[^\n]*|/\*.*?\*/|R"([^(]*)\(.*?\)\1"|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])+\''
    return re.sub(pattern, blank, source, flags=re.S)


# The folders whose functions are held to a length and to names without a metaphor.
IMPLEMENTATION_RULED = ('src', 'app')
FUNCTION_LINES = 60
# The words no function is named for. METAPHOR_FORMS adds their endings.
METAPHORS = {'hold', 'held', 'take', 'took', 'keep', 'kept', 'reach', 'land', 'ask', 'whole', 'ahead', 'owe'}
METAPHOR_FORMS = ({word + ending for word in METAPHORS for ending in ('', 's', 'es', 'd', 'ed', 'n', 'ing')}
                  | {word[:-1] + 'ing' for word in METAPHORS if word.endswith('e')})
# A key's state, pressed, held or released, is the word itself and not a metaphor, and so is keepNewest's keep, as against destroy.
METAPHOR_WORDS_MEANT = {(path, 'held') for path in ('src/engine/core/input_map.cpp', 'src/engine/system/script/game_handles.h', 'src/engine/system/script/behavior_base.cpp')}
METAPHOR_WORDS_MEANT |= {('src/engine/system/script/behavior_base.cpp', 'keepNewest')}
DEFINITION = re.compile(r'\b([A-Za-z_]\w*)\s*\(([^;{}()]*(?:\([^;{}()]*\)[^;{}()]*)*)\)\s*(?:const\s*)?(?:noexcept\s*)?(?:override\s*)?\{')


BRACES = re.compile(r'[{}]')
PARENTHESES = re.compile(r'[()]')


def closing_brace(code, opened, pair=BRACES):
    """The offset in @p code of the brace that closes the one at @p opened, or of the parenthesis when @p pair is those."""
    depth = 0
    for brace in pair.finditer(code, opened):
        depth += 1 if brace.group(0) in '{(' else -1
        if depth == 0:
            return brace.start()
    return len(code) - 1


@functools.lru_cache(maxsize=None)
def function_definitions(path):
    """Each function @p path defines: its name, the line its body opens on, and how many lines the body holds."""
    code, found = code_only(text(path)), []
    for match in DEFINITION.finditer(code):
        name = match.group(1)
        # A constructor or a destructor bears its class's name.
        before = code[:match.start()]
        if name in NOT_A_CALL or name.startswith('m_') or before.endswith(name + '::') or before.endswith('~'):
            continue
        end = closing_brace(code, match.end() - 1)
        opened = code.count('\n', 0, match.end())
        found.append((name, opened + 1, code.count('\n', match.end(), end) - 1))
    return found


def drawing_functions(sources):
    """Names that draw when called: one-line wrappers of a draw, and the other functions that take a Rng by reference. The draws of random.h itself are RNG_DRAWS and RANDOM_DRAWS."""
    wraps, given = set(), set()
    for path, source in sources.items():
        if path.name == 'random.h':
            continue
        if any(name in source for name in RNG_DRAWS):
            wraps |= set(re.findall(r'\b(\w+)\s*\([^()]*\)\s*(?:const\s*)?\{\s*return\s+[^;{}]*?\b(?:'
                                    + '|'.join(sorted(RNG_DRAWS)) + r')\s*\(', source))
        if 'Rng' in source:
            given |= set(re.findall(r'\b(\w+)\s*\([^()]*\bRng\s*&', source))
    # A wrapper draws whatever it is handed, and whatever that is called.
    return wraps - {'Rng'}, given - wraps - {'Rng'}


def calls_drawing_twice(code, wraps, given):
    """(line, draws) of each call in @p code whose arguments hold two or more draws. A call of one of @p wraps draws, and one of @p given draws only when it is handed a generator. The draws in a lambda's statements are not the call's, but a lambda that is called right there counts as one draw."""
    draw = re.compile(r'\b(' + '|'.join([RANDOM_DRAWS, *sorted(RNG_DRAWS | wraps | given)]) + r')\s*\(')
    if not draw.search(code):
        return []
    closes, calls, blocks = {}, [], []  # each open block: where it begins, whether it holds statements
    bodies = []                         # (begin, end) of each block of statements
    for mark in re.finditer(r'[(){};]', code):
        at, char = mark.start(), mark.group(0)
        if char == '(':
            calls.append(at)
        elif char == ')' and calls:
            closes[calls.pop()] = at
        elif char == '{':
            blocks.append([at, False])
        elif char == ';' and blocks:
            blocks[-1][1] = True
        elif char == '}' and blocks:
            begin, holds = blocks.pop()
            if holds:
                bodies.append((begin, at))
    drawn = []  # (where, where the innermost block of statements around it begins)
    for m in draw.finditer(code):
        opened = m.end() - 1
        handed = re.search(r'rng', code[opened:closes.get(opened, opened)], re.I)
        if opened in closes and (m.group(1) not in given or handed):
            drawn.append((opened, max((b for b, e in bodies if b < opened < e), default=-1)))
    for begin, end in bodies:  # the inner ones first
        called = re.match(r'\}\s*\(', code[end:])
        if called and any(body == begin for _, body in drawn):
            drawn.append((end, max((b for b, e in bodies if b < begin and end < e), default=-1)))
    found = {}  # line: the most draws of a call opened on it
    for start, end in closes.items():
        inside = sum(1 for at, body in drawn if body < start < at < end)
        if inside < 2:
            continue
        m = re.search(r'([\w:]+)\s*$', code[max(0, start - 80):start])
        if m and m.group(1) not in NOT_A_CALL:
            line = code.count('\n', 0, start) + 1
            found[line] = max(found.get(line, 0), inside)
    return sorted(found.items())


# What gives an entity's world matrix, which has no inverse while a scale in its chain of parents is 0.
WORLD_MATRIX = re.compile(r'\b(?:compute|resolved)WorldMatrix\s*\(')


def inverted_world_matrices(code):
    """The line of each inverse in @p code that is given an entity's world matrix, or a local made from one. The inverse of the rotation in one is no defect."""
    found = []
    for call in re.finditer(r'\bglm::\w*[iI]nverse\w*\s*\(', code):
        given = code[call.end():closing_brace(code, call.end() - 1, PARENTHESES)]
        for name in set(re.findall(r'\w+', given)):
            # The nearest declaration above says what the name is here. A parameter's says nothing.
            made = re.findall(rf'\b(?:glm::mat[34]|auto)&?\s+{name}\s*([=({{][^;]*|[,)])', code[:call.start()])
            given += made[-1] if made else ''
        if WORLD_MATRIX.search(given) and 'worldRotationOf' not in given:
            found.append(code.count('\n', 0, call.start()) + 1)
    return found


def in_a_backends_place(rel):
    """Where a graphics API may be named: src/backend/<api>/, tests/**/<api>/ and the hosts' one choice."""
    parts = rel.split('/')
    if parts[:2] == ['src', 'backend'] and len(parts) > 2 and parts[2] in APIS:
        return True
    if parts[0] == 'tests' and any(p in APIS for p in parts[1:-1]):
        return True
    return rel == 'app/backend_choice.h'

# The British forms, matched against each part of a name (ratePerMetre's Metre) and each word of prose: a word with its endings, or a stem with its -ise, -yse or -lled endings.
BRITISH = re.compile(r'''(?x) (?:un|re|de|kilo|centi|milli|non|pre|sub|over|under|epi)*(?:
    (?:colour|behaviour|neighbour|favour|honour|armour|labour|flavour|harbour|rumour|vapour)(?:s|ed|ing|hood|able)?
  | (?:centre|metre|litre|fibre|theatre)(?:s|d)? | centring
  | grey(?:s|ed|ing|ish|scale)?
  | (?:travel|cancel|model|label|level|signal|fuel|tunnel|bevel|channel|marshal|total|dial|quarrel)l(?:ed|ing|er|ers)
  | (?:organ|real|recogn|initial|normal|serial|optim|custom|minim|maxim|priorit|synchron|visual|summar|emphas|quant
      |raster|linear|memo|final|special|parameter|amort|parallel|orthogonal|relativ|categor|character|author
      |capital|general|standard|stabil|token|random|vector|local|penal|discret|equal|sanit|util|material|apolog)
      is(?:e|es|ed|ing|er|ers|ation|ations)
  | analys(?:e|es|ed|ing|er)
  | (?:licence|defence|offence|programme|artefact|aluminium|whilst|amongst|spelt|analogue|catalogue|judgement|tyre
      |kerb|pavement)s?
)''')
NAME_PART = re.compile(r'[A-Z]+(?=[A-Z][a-z])|[A-Z]?[a-z]+|[A-Z]+')
# Names as their authors published them, which a project's art keeps.
AUTHORS_NAMES = ('brick_pavement_02', 'old_tyre', 'Old Tyre', 'large_grey_tiles', 'Large Grey Tiles', 'Brick Pavement 02')
# A project's folder in the tree: an example's, a template's or one the tests read.
PROJECTS = re.compile(r'(?:examples|templates|tests/projects)/[^/]+/')
# Third-party code in the tree.
NOT_OURS = ('modules/bc7e/',)


@functools.lru_cache(maxsize=None)
def british_parts(name):
    """The parts of @p name that are British forms."""
    return [part for part in NAME_PART.findall(name) if BRITISH.fullmatch(part.lower())]


def british_words(line):
    """The British forms in @p line, each as it is written."""
    for name in AUTHORS_NAMES:
        line = line.replace(name, '')
    for name in re.findall(r'[A-Za-z]+', line):
        yield from british_parts(name)


def spelled_files():
    this = Path(__file__).resolve()
    for f in OURS:
        project = PROJECTS.match(f)
        models = project and f[project.end():].startswith('assets/models/')
        if f.startswith(NOT_OURS) or models or (ROOT / f).resolve() == this:
            continue
        try:
            yield Path(f), (ROOT / f).read_text(encoding='utf-8')
        except (UnicodeDecodeError, OSError):
            continue


@functools.lru_cache(maxsize=None)
def text(path):
    return path.read_text(encoding='utf-8')


def prose(page):
    """A page's text with its fenced code blocks blanked, line numbers kept."""
    lines = text(page).split('\n')
    fenced = False
    for i, line in enumerate(lines):
        if line.lstrip().startswith('```'):
            fenced = not fenced
            lines[i] = ''
        elif fenced:
            lines[i] = ''
    return lines


def code_blocks(page):
    """Every fenced code block of @p page: the line its fence opens on, and its text."""
    source = text(page)
    for block in re.finditer(r'^```\w*\n(.*?)^```', source, re.M | re.S):
        yield source.count('\n', 0, block.start()) + 1, block.group(1)


# The fenced block on the line after `<!-- snippet: <file> -->` is code of that file, named from the page's folder.
SNIPPET = re.compile(r'^<!-- snippet: (\S+) -->\n', re.M)
FENCED = re.compile(r'```\w*\n(.*?)^```', re.M | re.S)


def snippets(page):
    """Every snippet @p page marks: its marker's line, the file it names, and its code, None when no fenced block follows."""
    source = text(page)
    for marker in SNIPPET.finditer(source):
        block = FENCED.match(source, marker.end())
        yield source.count('\n', 0, marker.start()) + 1, marker.group(1), block.group(1) if block else None


def slug(heading):
    """The anchor a heading gets on the pages' host."""
    heading = re.sub(r'[`*_]|\[([^\]]*)\]\([^)]*\)', r'\1', heading.strip().lower())
    return re.sub(r'\s', '-', re.sub(r'[^\w\- ]', '', heading))


def anchors(page):
    found = set()
    for line in prose(page):
        if line.startswith('#'):
            found.add(slug(line.lstrip('#')))
    return found


def titles(page):
    """Every heading of @p page, as a reader sees it."""
    return {line.lstrip('#').strip().replace('`', '') for line in prose(page) if line.startswith('#')}


# The files whose lines name pages. A page's own links are links()'.
NAMES_PAGES = ('.h', '.cpp', '.glsl', '.shader', '.cmake', 'CMakeLists.txt', '.py', '.yml', '.dox', '.sh', '.ps1')
# A page that a line outside docs/ names, alone or with a heading: `docs/input.md`, `docs/input.md, "On the tick"` or `docs/input.md#on-the-tick`.
CITED_PAGE = re.compile(r"""(?<![\w.-])((?:modules/\w+/)?docs/[\w/-]+\.md)(?:#([\w-]+)|(?:,|'s)? "([^"]+)\")?""")


def pages_gone(said, root):
    """Every page that the line @p said names and that @p root does not have, and every heading that its page does not have."""
    gone = []
    for page, anchor, title in CITED_PAGE.findall(said):
        if not (root / page).is_file():
            gone.append(page)
        elif anchor and anchor not in anchors(root / page):
            gone.append(f'{page}#{anchor}')
        elif title and title not in titles(root / page):
            gone.append(f'{page}, "{title}"')
    return gone


def links(page):
    """Every relative link on @p page: (line number, target file or None, anchor or None)."""
    for number, line in enumerate(prose(page), 1):
        for target in re.findall(r'\]\(([^)\s]+)\)', re.sub(r'`[^`]*`', '', line)):
            if re.match(r'[a-z]+:', target):
                continue
            path, _, anchor = target.partition('#')
            yield number, (page.parent / path).resolve() if path else page, anchor or None


SENTENCE_END = re.compile(r'(?<!\.)[.!?][)"`]*(?= \S)')


def goes_on(said):
    """Whether @p said, a line of a doc comment, holds more than one sentence. A period in brackets, in code or in quotes ends none."""
    heads = (said[:end.end()] for end in SENTENCE_END.finditer(said))
    return any(head.count('(') == head.count(')') and head.count('`') % 2 == 0 and head.count('"') % 2 == 0 for head in heads)


def long_summaries(source):
    """The numbers of the lines in @p source whose summary, a /// or a @brief, holds more than one sentence."""
    lines = [line.strip() for line in source.split('\n')]
    return [number for number, (line, below) in enumerate(zip(lines, lines[1:] + ['']), 1)
            if (line.startswith('/// ') and (goes_on(line[4:]) or below.startswith('/// ')))
            or (line.startswith('* @brief ') and (goes_on(line[9:]) or not (below in ('*', '*/') or below.startswith('* @'))))]


def code_names(page):
    """Every name a backticked span outside code blocks stands for, with its line number."""
    for number, line in enumerate(prose(page), 1):
        for span in re.findall(r'`([^`]+)`', line):
            for name in expanded(span):
                yield number, name


def expanded(span):
    """Every name @p span stands for, with each brace of it written out: `terrain_system.{h,cpp}` is both files."""
    group = re.search(r'\{([^{}]*)\}', span)
    if not group:
        return [span]
    return [name for part in group.group(1).split(',')
            for name in expanded(span[:group.start()] + part.strip() + span[group.end():])]


# A word holding braces: `terrain_system.{h,cpp}`, `FrameWork::{PLAY,COVER}_SHARE`.
BRACED = re.compile(r'(?:[\w./:-]*\{[^{}\n]*\})+[\w./:-]*')


def finder(paths):
    """A function that tells whether one of @p paths is a given path or ends in it."""
    named = {}
    for path in paths:
        named.setdefault(path.rsplit('/', 1)[-1], []).append(path)
    return lambda end: any(path == end or path.endswith('/' + end) for path in named.get(end.rsplit('/', 1)[-1], ()))


def with_folders(files):
    """@p files and every folder above one."""
    paths = set(files)
    for f in files:
        parts = f.split('/')
        paths.update('/'.join(parts[:i]) for i in range(1, len(parts)))
    return paths


# A class, struct, union, enum or namespace and its head, up to the brace that opens its body. A head with a parenthesis past its alignment or an equals sign is a function's or an alias's, and one ending at a semicolon only declares.
SCOPE = re.compile(r'\b(enum\s+(?:class|struct)|class|struct|union|enum|namespace)\s+(?:alignas\([^()]*\)\s*|\[\[[^\]]*\]\]\s*)*')
HEAD_END = re.compile(r'[{;=()]')
SCOPE_HEAD = re.compile(r'((?:\w+::)*\w+)\s*(?:<[^{};]*>\s*)?(?:final\s*)?(?::(?!:)([^{};]*))?')
BASE = re.compile(r'^(?:\s*(?:public|protected|private|virtual)\b)*\s*((?:\w+::)*\w+)\s*(?:<.*)?$', re.S)
# A macro's definition with its continued lines. A scope whose body calls one holds what it writes.
MACRO = re.compile(r'^[ \t]*#[ \t]*define[ \t]+(\w+)((?:[^\n]*\\\n)*[^\n]*)', re.M)


class Declarations:
    """What the code of @p sources declares, read as text: each scope's members, with those of the macros it calls, and a class's bases. A name defined twice holds what both do."""

    def __init__(self, sources):
        self.members, self.bases, macros = {}, {}, {}
        for source in sources:
            code = code_only(source)
            closes, open_braces = {}, []
            for brace in re.finditer(r'[{}]', code):
                if brace.group(0) == '{':
                    open_braces.append(brace.start())
                elif open_braces:
                    closes[open_braces.pop()] = brace.start()
            for name, written in MACRO.findall(code):
                macros.setdefault(name, set()).update(re.findall(r'\w+', written))
            for scope in SCOPE.finditer(code):
                opened = HEAD_END.search(code, scope.end())
                head = opened and code[opened.start()] == '{' and SCOPE_HEAD.fullmatch(code, scope.end(), opened.start())
                if not head:
                    continue
                names = head.group(1).split('::')
                for outer, inner in zip(names, names[1:]):
                    self.members.setdefault(outer, set()).add(inner)
                end = closes.get(opened.start(), len(code))
                self.members.setdefault(names[-1], set()).update(re.findall(r'\w+', code[opened.start():end]))
                if head.group(2) and scope.group(1) in ('class', 'struct', 'union'):
                    self.bases.setdefault(names[-1], set()).update(depth_split(head.group(2)))
        written = {}  # a macro: every word it writes, through the macros it calls
        for name in macros:
            words, called = set(), [name]
            while called:
                new = macros[called.pop()] - words
                words |= new
                called.extend(new & macros.keys())
            written[name] = words
        for words in self.members.values():
            for name in words & macros.keys():
                words |= written[name]

    def known(self, scope):
        """Whether the tree defines @p scope."""
        return scope in self.members

    def holds(self, scope, name, seen=()):
        """Whether @p scope, one of the tree's, or a base of it declares @p name. A class with a base the tree does not define may hold anything."""
        if name in self.members[scope]:
            return True
        for base in self.bases.get(scope, ()):
            found = BASE.match(base)
            parts = found.group(1).split('::') if found else []
            if not parts or not all(self.known(part) for part in parts):
                return True
            if parts[-1] not in seen and self.holds(parts[-1], name, seen + (scope,)):
                return True
        return False

    def undeclared(self, qualified):
        """The first link of the chain @p qualified that its scope, one of the tree's, does not declare, or None."""
        parts = qualified.split('::')
        for scope, name in zip(parts, parts[1:]):
            if self.known(scope) and not self.holds(scope, name):
                return f'{scope}::{name}'
        return None


def depth_split(bases):
    """@p bases, a class's list after its colon, split at the commas outside a template's brackets."""
    parts, depth, start = [], 0, 0
    for i, c in enumerate(bases):
        depth += {'<': 1, '(': 1, '>': -1, ')': -1}.get(c, 0)
        if c == ',' and depth == 0:
            parts.append(bases[start:i])
            start = i + 1
    return parts + [bases[start:]]


# A qualified name whose first scope is in capitals, as the engine's and the libraries' are.
QUALIFIED = re.compile(r'(?<![\w:])([A-Z]\w*(?:::\w+)+)')


@functools.lru_cache(maxsize=None)
def declarations():
    """What the engine's code, its tests' and its libraries' declare."""
    return Declarations(text(p) for p in source_files('src', 'app', 'examples', 'templates', 'tests', *LIBRARIES))


# The files whose comments the checks read. Under modules/ that is the engine's own build file alone.
COMMENTED_FILES = [f for f in OURS if (not f.startswith('modules/') or f == 'modules/CMakeLists.txt')
                   and f.endswith(('.h', '.cpp', '.glsl', '.shader', '.cmake', 'CMakeLists.txt', '.py'))]


def cut_at_comments(path):
    """(line number, the code before its comment, the comment from its marker on) of each line of @p path. The comment is '' on a line with none."""
    scripted = path.name.endswith(('.cmake', 'CMakeLists.txt', '.py'))
    comment = re.compile(r'#' if scripted else r'//|/\*|^\s*\*')
    for number, line in enumerate(text(path).split('\n'), 1):
        m = comment.search(line)
        cut = m.start() if m else len(line)
        yield number, line[:cut], line[cut:]


@functools.lru_cache(maxsize=None)
def comments():
    """(file, line number, comment) of each line of COMMENTED_FILES that holds a comment, with each braced word written out (expanded())."""
    written_out = lambda word: ' '.join(expanded(word.group(0)))
    return [(f, number, BRACED.sub(written_out, comment) if '{' in comment else comment)
            for f in COMMENTED_FILES for number, _, comment in cut_at_comments(ROOT / f) if comment]


@functools.lru_cache(maxsize=None)
def code_words():
    """Every word COMMENTED_FILES and the libraries' sources hold outside their comments, strings among them."""
    paths = [ROOT / f for f in COMMENTED_FILES] + list(source_files(*LIBRARIES))
    return {word for path in paths
            for word in re.findall(r'\w+', '\n'.join(code for _, code, _ in cut_at_comments(path)))}


def source_files(*folders):
    for folder in folders:
        # A library under modules/ is a repository of its own, so OURS has no files of it.
        files = MODULE_FILES if folder.startswith('modules/') else OURS
        for f in files:
            if f.startswith(folder + '/') and f.endswith(SOURCE_EXTENSIONS):
                yield ROOT / f


def code_lines(path):
    """How many lines of @p path are code: not blank, not a comment."""
    count, block = 0, False
    for line in text(path).split('\n'):
        stripped = line.strip()
        if block:
            block = '*/' not in stripped
            continue
        if not stripped or stripped.startswith('//'):
            continue
        if stripped.startswith('/*'):
            block = '*/' not in stripped
            continue
        count += 1
    return count


def shipped_licenses():
    """The files that cmake/licenses.cmake puts in the folder of licenses, as paths from the root."""
    return re.findall(r'"[^"=]+=([^"=]+)', text(ROOT / 'cmake/licenses.cmake'))


def includes(path):
    return re.findall(r'^\s*#\s*include\s*"([^"]+)"', text(path), re.M)


def layer_order():
    """architecture.md's engine chain, core's two layers, and system/'s inner order."""
    page = text(DOCS / 'core' / 'architecture.md')
    section = page.index('### The layer order')
    fence = page.index('```\n', section) + 4
    chain = page[fence:page.index('\n', fence)]
    ranks = {}
    for rank, step in enumerate(s.strip() for s in chain.split('<')):
        name = step.split(' (')[0].strip()
        ranks.setdefault(step if name == 'core' else name, rank)
    services = re.search(r'its services\s+\(([^)]*)\)', page[section:]).group(1)
    system = re.search(r'Inside `system/` the order is `([^`]+)`', page[section:]).group(1)
    system_ranks = {}
    for rank, step in enumerate(system.split('<')):
        for name in step.split(','):
            system_ranks[name.strip()] = rank
    core_ranks = {}
    for step, rank in ranks.items():
        if step.startswith('core ('):
            core_ranks['services' if 'services' in step else 'contract'] = rank
    return ranks, core_ranks, re.findall(r'`([a-z_]+)', services), system_ranks


def editor_segments():
    """architecture.md's editor: the folders of its core, and its UI's folders by step."""
    page = text(DOCS / 'core' / 'architecture.md')
    core = re.search(r"The editor's core, `vkm_editor_core`, is its root and `([^`]+)`", page).group(1)
    ui = re.search(r"its UI, `vkm_editor`, is `([^`]+)`", page).group(1)
    ranks = {}
    for rank, step in enumerate(ui.split('<')):
        for name in step.split(','):
            ranks[name.strip()] = rank
    return {name.strip() for name in core.split(',')}, ranks


class TheDocsAndTheTreeAgree(unittest.TestCase):
    def test_every_link_and_anchor_resolves(self):
        broken = []
        for page in PAGES:
            for number, target, anchor in links(page):
                where = f'{page.relative_to(ROOT)}:{number}'
                if not target.exists():
                    broken.append(f'{where}: no file {target}')
                elif anchor and target.suffix == '.md' and slug(anchor) not in anchors(target):
                    broken.append(f'{where}: no heading #{anchor} in {target.relative_to(ROOT)}')
        self.assertEqual(broken, [])

    def test_every_link_of_the_manual_leads_to_what_an_install_carries(self):
        # An install holds the pages of docs/ without their pictures, the examples, CONTRIBUTING.md, CHANGELOG.md and LICENSE (cmake/install.cmake). Its README.md is another one.
        readme = ROOT / 'README.md'
        carried = {ROOT / 'LICENSE', ROOT / 'CHANGELOG.md', *(page.resolve() for page in PAGES if page != readme)}
        lost = [f'{page.relative_to(ROOT)}:{number}: {target}' for page in PAGES if page != readme
                for number, target, _ in links(page) if target not in carried]
        self.assertEqual(lost, [])

    def test_every_snippet_a_page_marks_is_in_its_file(self):
        # A snippet's lines are a run of its file's, leading whitespace aside.
        def lines(code):
            return [line.lstrip() for line in code.split('\n')]
        shown, drifted = 0, []
        for page in PAGES:
            for number, name, code in snippets(page):
                where, source = f'{page.relative_to(ROOT)}:{number}', page.parent / name
                if code is None or not source.is_file():
                    drifted.append(f'{where}: ' + ('no code block follows the marker' if code is None else f'no file {name}'))
                    continue
                shown += 1
                want, have = lines(code.rstrip('\n')), lines(text(source))
                if not any(have[i:i + len(want)] == want for i in range(len(have) - len(want) + 1)):
                    drifted.append(f'{where}: this snippet is not in {source.relative_to(ROOT)}:\n{code}')
        self.assertTrue(shown)
        self.maxDiff = None
        self.assertEqual(drifted, [])

    def test_every_page_is_reached_from_the_index(self):
        reached, todo = set(), [DOCS / 'README.md']
        while todo:
            page = todo.pop()
            if page in reached or not page.exists() or page.suffix != '.md':
                continue
            reached.add(page)
            todo.extend(target for _, target, _ in links(page))
        self.assertEqual([str(p.relative_to(ROOT)) for p in PAGES if DOCS in p.parents and p.resolve() not in reached], [])

    def test_every_path_a_page_names_is_in_the_tree(self):
        # A source file is named anyhow, and any other file or folder from a folder of the repository. A file a host writes, such as graphics.json, is none of the tree's.
        tree = OURS + MODULE_FILES
        known, names_a_file = with_folders(tree), finder(tree)
        # assets/ is a project's folder as well as the engine's, and a page names a project's.
        tops = tuple(sorted({f.split('/')[0] + '/' for f in OURS if '/' in f} - {'assets/'}))
        missing = []
        for page in PAGES:
            for number, named in code_names(page):
                span = re.sub(r'\.h/\.cpp$', '.h', named)
                if not re.fullmatch(r'[\w./-]+', span):
                    continue
                if re.fullmatch(r'[\w./-]+\.\w+', span):
                    if not (span.startswith(tops) or span.endswith(SOURCE_EXTENSIONS)):
                        continue
                    found = names_a_file(span)
                elif span.startswith(tops):
                    found = span.rstrip('/') in known
                else:
                    continue
                if not found:
                    missing.append(f'{page.relative_to(ROOT)}:{number}: {span}')
        self.maxDiff = None
        self.assertEqual(missing, [])

    def test_every_path_a_comment_names_is_in_the_tree(self):
        # Checked: a path from a top folder of the tree, and a source file by the end of its path. A placeholder (tests/<area>/<topic>.cpp), a bare file name and a project's own file (assets/models/) are not.
        files = [f for f in OURS if not f.startswith('modules/') or f == 'modules/CMakeLists.txt']
        in_the_tree = finder(with_folders(files) | set(MODULE_FILES))
        tops = '|'.join(sorted({f.split('/')[0] for f in OURS if '/' in f and not f.startswith('.')}
                               - {'modules', 'assets'}))
        from_top = re.compile(r'(?<![\w./<-])((?:' + tops + r')/[\w./-]*[\w/])(?![\w<])')
        source = re.compile(r'(?<![\w./<-])([\w-]+(?:/[\w.-]+)+\.(?:h|cpp|glsl|shader))\b(?![<])')
        missing = []
        for f, number, said in comments():
            for path in from_top.findall(said):
                path = path.rstrip('/')
                if not in_the_tree(path) and not CITED_PAGE.fullmatch(path):  # a page is the next rule's
                    missing.append(f'{f}:{number}: {path}')
            for path in source.findall(said):
                if not in_the_tree(path):
                    missing.append(f'{f}:{number}: {path}')
        self.maxDiff = None
        # A source file from a top folder is found by both patterns.
        self.assertEqual(list(dict.fromkeys(missing)), [])

    def test_every_page_the_tree_names_is_there_with_its_heading(self):
        # This suite's own files name pages that do not exist, to test the rules.
        gone = [f'{f}:{number}: {what}' for f in OURS if f.endswith(NAMES_PAGES) and not f.startswith('tests/docs/')
                for number, line in enumerate(text(ROOT / f).split('\n'), 1) for what in pages_gone(line, ROOT)]
        self.maxDiff = None
        self.assertEqual(gone, [])

    def test_every_qualified_name_a_comment_gives_is_declared(self):
        # Each link of the chain is a member of the scope before it. Of a scope the tree does not define only its own name is judged: some code holds it. A name in lower case first (std::size_t) is not judged.
        declared, words, judged, unknown = declarations(), code_words(), 0, []
        for f, number, said in comments():
            for name in QUALIFIED.findall(said):
                scope = name.split('::')[0]
                judged += declared.known(scope)
                if declared.undeclared(name) or not (declared.known(scope) or scope in words):
                    unknown.append(f'{f}:{number}: {name}')
        self.assertGreater(judged, 1000)
        self.maxDiff = None
        self.assertEqual(unknown, [])

    def test_every_qualified_name_a_page_gives_is_declared(self):
        # Each link of the chain is a member of the scope before it, and the last scope is one the code defines.
        declared, unknown = declarations(), []
        for page in PAGES:
            for number, span in code_names(page):
                name = re.sub(r'\(.*$|<.*$', '', span)
                if not QUALIFIED.fullmatch(name):
                    continue
                if not declared.known(name.split('::')[-2]) or declared.undeclared(name):
                    unknown.append(f'{page.relative_to(ROOT)}:{number}: {span}')
        self.maxDiff = None
        self.assertEqual(unknown, [])

    def test_every_bare_name_a_page_gives_is_in_the_code(self):
        # A word of the code, or of one of the page's code blocks. Judged: a call (`beginFrame()`), a name in camel case (`FrameWork`), and one capital and small letters (`Scene`).
        words, judged, unknown = code_words(), 0, []
        for page in PAGES:
            shown = {word for _, block in code_blocks(page) for word in re.findall(r'\w+', block)}
            for number, span in code_names(page):
                name = re.fullmatch(r'([A-Za-z_]\w*)(\(.*\))?', span)
                if not name:
                    continue
                word, call = name.groups()
                if not call and not re.search(r'[a-z][A-Z]|[A-Z]{2}[a-z]|^[A-Z][a-z0-9]+$', word):
                    continue
                judged += 1
                if word not in words and word not in shown:
                    unknown.append(f'{page.relative_to(ROOT)}:{number}: {span}')
        self.assertGreater(judged, 1000)
        self.maxDiff = None
        self.assertEqual(unknown, [])

    def test_the_tree_spells_the_american_way(self):
        # Strings and the names a scene saves too.
        found = []
        for rel, source in spelled_files():
            if not any(british_parts(name) for name in set(re.findall(r'[A-Za-z]+', source))):
                continue
            for number, line in enumerate(source.split('\n'), 1):
                found.extend(f'{rel.as_posix()}:{number}: {word}' for word in british_words(line))
        self.maxDiff = None
        self.assertEqual(found, [])

    def test_the_docs_name_two_platforms(self):
        found = []
        for page in PAGES:
            for number, line in enumerate(text(page).split('\n'), 1):
                if re.search(r'mac\s?os|os\s?x\b', line, re.I):
                    found.append(f'{page.relative_to(ROOT)}:{number}: names macOS')
        self.assertEqual(found, [])

    def test_every_module_has_its_row_on_their_page(self):
        page = text(DOCS / 'modules.md')
        listed = set(re.findall(r'^\| \*\*\w+\*\* \| `modules/(\w+)` \|', page, re.M))
        present = set(MODULES)
        self.assertEqual(sorted(present - listed), [], 'modules without a row in docs/modules.md')
        self.assertEqual(sorted(listed - present), [], 'rows of docs/modules.md that name no module')

    def test_every_library_of_the_engines_holds_its_license_byte_for_byte(self):
        # The build ships the engine's LICENSE alone, as licenses/vkmEngine.txt (cmake/licenses.cmake).
        engine = (ROOT / 'LICENSE').read_bytes()
        libraries = [ROOT / library for library in LIBRARIES]
        self.assertGreater(len(libraries), 5)
        self.assertEqual([p.name for p in libraries if (p / 'LICENSE').read_bytes() != engine], [])

    def test_the_build_ships_the_license_and_the_notice_of_every_library_from_others(self):
        terms = re.compile(r'modules/(?:[^/]+/modules/)?[^/]+/(?:licen[cs]e|copying|notice)[^/]*', re.I)
        theirs = [f for f in MODULE_FILES if terms.fullmatch(f) and f.rsplit('/', 1)[0] not in LIBRARIES]
        self.assertTrue(theirs)
        self.assertEqual([f for f in theirs if f not in shipped_licenses()], [])

    def test_the_build_ships_the_terms_of_every_library_inside_another(self):
        # Such a library is a few files of the other one, or a part of a file, with its terms in a comment there. MIT's and BSD's terms ask to go with every program, with the holder's name.
        library = re.compile(r'modules/(?:vkm\w+/modules/)?(?!vkm)[^/]+/')
        built = [f for f in MODULE_FILES if f.startswith(BUILT_FROM_OTHERS)]
        self.assertEqual({library.match(f).group() for f in built}, {m.group() for m in map(library.match, MODULE_FILES) if m},
                         'BUILT_FROM_OTHERS leaves out a module, or names one that is gone')
        terms = re.compile(r'\bMIT\b|Permission is hereby granted, free of charge|Redistribution and use in source and binary forms')
        holder = re.compile(r'copyright (?:\(c\) )?\d[\d, -]*(?:by )?([^<(,"\n]+)', re.I)
        holders = {name.rstrip(' .'): f for f in built if terms.search(text(ROOT / f)) for name in holder.findall(text(ROOT / f))}
        shipped = '\n'.join(text(ROOT / f) for f in shipped_licenses() if (ROOT / f).is_file())
        self.assertEqual({name: f for name, f in holders.items() if name not in shipped}, {})

    def test_every_recipe_takes_ten_lines_or_fewer(self):
        # A longer one is no recipe: the engine or a page owes the reader something shorter.
        long = []
        blocks = [(page, block) for page in sorted((DOCS / 'recipes').glob('*.md')) for _, block in code_blocks(page)]
        self.assertGreater(len(blocks), 30)
        for page, block in blocks:
            lines = [l for l in block.split('\n') if l.strip() and not l.strip().startswith('//')]
            if len(lines) > 10:
                long.append(f"{page.name}: {block.split(chr(10))[0]}")
        self.assertEqual(long, [])

    def test_no_file_outside_a_backend_names_a_graphics_api(self):
        # Comments and strings too. A backend's places are src/backend/<api>/, shaders/<api>/, tests/**/<api>/ and app/backend_choice.h.
        found = []
        for p in source_files('src', 'app', 'tests', 'examples', 'templates'):
            rel = p.relative_to(ROOT).as_posix()
            if in_a_backends_place(rel) or '/build/' in rel:
                continue
            for number, line in enumerate(text(p).split('\n'), 1):
                named = GRAPHICS_API.search(line) and GRAPHICS_API.search(BACKEND_CITATION.sub('', line))
                if named:
                    found.append(f'{rel}:{number}: {named.group(0)}')
        self.maxDiff = None
        self.assertEqual(found, [])

    def test_the_hosts_and_the_backend_make_no_opengl_call_themselves(self):
        # vkmOpenGL's functions skip a set that changes nothing, so a call made past them leaves what they remember wrong. A test may make one, to read what the backend left.
        found = []
        for p in source_files('src', 'app'):
            code = code_only(text(p))
            found.extend(f'{p.relative_to(ROOT)}:{code.count(chr(10), 0, m.start()) + 1}: {m.group(0)}'
                         for m in re.finditer(GL_CALL, code))
        self.assertEqual(found, [])

    def test_no_call_takes_two_random_draws_in_its_arguments(self):
        # The order of a call's arguments is the compiler's, so two draws in one call give one seed two worlds. Each draw is a statement of its own.
        files = [p for p in source_files('src', 'app', 'examples', 'templates', 'tests')
                 if '/build/' not in p.as_posix()]
        sources = {p: code_only(text(p)) for p in files}
        wraps, given = drawing_functions(sources)
        found = []
        for p in files:
            for line, count in calls_drawing_twice(sources[p], wraps, given):
                found.append(f'{p.relative_to(ROOT)}:{line}: {count} draws in one call')
        self.assertIn('frand', wraps)
        self.assertIn('boxPoint', given)
        self.maxDiff = None
        self.assertEqual(found, [])

    def test_no_world_matrix_is_inverted_but_by_space_of(self):
        # HierarchyOperations::spaceOf() has the way back into an entity's space also while the entity, or a parent, is scaled to 0. Any other inverse is NaN then, which no ordinary run shows.
        found = [f'{p.relative_to(ROOT)}:{line}' for p in source_files('src', 'app', 'examples', 'templates')
                 for line in inverted_world_matrices(code_only(text(p)))
                 if p != ROOT / 'src/engine/ecs/hierarchy_operations.cpp']
        self.assertEqual(found, [])

    def test_imgui_only_in_the_editor(self):
        imgui = re.compile(r'^\s*#\s*include\s*[<"]imgui', re.M)
        found = []
        for p in source_files('src', 'app'):
            in_editor = str(p).startswith((str(ROOT / "src" / "editor"), str(ROOT / "app" / "editor"))) \
                or re.match(r'src/backend/\w+/editor/', p.relative_to(ROOT).as_posix())
            if imgui.search(text(p)) and not in_editor:
                found.append(f'{p.relative_to(ROOT)}: ImGui')
        self.assertEqual(found, [])

    def test_every_reflected_field_is_named_by_its_card(self):
        # A card names each field of its component or the scene's settings by its address (`&AudioSource::loop`). Name is the header's, not a card's.
        cards = ''.join(text(ROOT / f) for f in OURS
                        if re.fullmatch(r'src/editor/panels/inspector/cards_\w+\.cpp', f))
        blocks = re.compile(r'VKM_REFLECT_BEGIN\(::Vkm::Engine::(\w+)\)(.*?)VKM_REFLECT_END', re.S)
        fields, unnamed = 0, []
        for p in source_files('src/engine/ecs/component', 'src/engine/ecs/settings'):
            for block in blocks.finditer(text(p)):
                kind = block.group(1)
                if kind == 'Name':
                    continue
                for field in re.findall(r'VKM_F(?:_COLOR)?\((\w+)', block.group(2)):
                    fields += 1
                    if f'&{kind}::{field}' not in cards:
                        unnamed.append(f'{kind}::{field}')
        self.assertGreater(fields, 200)
        self.maxDiff = None
        self.assertEqual(unnamed, [])

    def test_no_reflected_field_carries_a_note(self):
        # The Inspector shows the field's tip, so a ///< note beside the field says it a second time. A type reflected in another file has no tip there, and keeps its notes.
        blocks = re.compile(r'VKM_(?:REFLECT_BEGIN|REFLECT_TRAITS|REFLECT_TEMPLATE|BEHAVIOR)\(\s*(?:::)?(?:\w+::)*(\w+)(.*?)VKM_REFLECT_END', re.S)
        fields, noted = 0, []
        for p in source_files('src', 'app', 'examples', 'templates', 'tests'):
            source = text(p)
            code = code_only(source)
            for block in blocks.finditer(code):
                opened = re.search(r'\b(?:struct|class)\s+' + block.group(1) + r'\b[^;{()]*\{', code)
                if not opened:
                    continue
                body = source[opened.end():closing_brace(code, opened.end() - 1)]
                for field in re.findall(r'VKM_F(?:_COLOR)?\(\s*(\w+)', block.group(2)):
                    fields += 1
                    declared = rf'(?m)^[ \t]*[^/\n]*?\b{field}\b(?:\s*\[[^\]]*\])?(?:\s*=[^;]*|\s*\{{[^;]*\}})?;[ \t]*///<'
                    note = re.search(declared, body)
                    if note:
                        line = source.count('\n', 0, opened.end() + note.start()) + 1
                        noted.append(f'{p.relative_to(ROOT)}:{line}: {block.group(1)}::{field}')
        self.assertGreater(fields, 400)
        self.maxDiff = None
        self.assertEqual(noted, [])

    def test_no_source_file_carries_a_doc_comment(self):
        # A function or a type is described once, on the header's declaration. A member's or a constant's ///< note stays beside it.
        comment = re.compile(r'//[^\n]*|/\*.*?\*/|R"([^(]*)\(.*?\)\1"|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])+\'', re.S)
        doc = re.compile(r'///(?![/<])|/\*\*(?![*/<])')
        sources = [p for p in source_files('src', 'app', 'tests', 'examples', 'templates', 'tools') if p.suffix == '.cpp']
        found = []
        for p in sources:
            source = text(p)
            lines = [source.count('\n', 0, m.start()) + 1 for m in comment.finditer(source) if doc.match(m.group(0))]
            found.extend(f'{p.relative_to(ROOT)}:{line}' for line in lines)
        self.assertGreater(len(sources), 400)
        self.maxDiff = None
        self.assertEqual(found, [])

    def test_a_doc_comment_sums_up_in_one_sentence(self):
        headers = [p for p in source_files('src', 'app', 'tests', 'examples', 'templates') if p.suffix == '.h']
        self.assertGreater(len(headers), 400)
        self.maxDiff = None
        self.assertEqual([f'{p.relative_to(ROOT)}:{line}' for p in headers for line in long_summaries(text(p))], [])

    def test_every_engine_include_keeps_the_layer_order(self):
        ranks, core_ranks, services_files, system_ranks = layer_order()
        engine = ROOT / 'src' / 'engine'

        def layer(path):
            top = path.split('/')[0]
            if top != 'core':
                return ranks.get(top)
            if path.startswith('core/frame/'):
                return ranks.get('core/frame')
            stem = Path(path).stem
            return core_ranks['services' if stem in services_files else 'contract']

        def system_folder(path):
            parts = path.split('/')
            return parts[1] if parts[0] == 'system' and len(parts) > 2 else None

        offenders = []
        for p in source_files('src/engine'):
            source = p.relative_to(engine).as_posix()
            for target in includes(p):
                if not (engine / target).exists():
                    continue
                keeps = layer(source) is not None and layer(target) is not None and layer(target) <= layer(source)
                a, b = system_folder(source), system_folder(target)
                if a and b and a != b:
                    keeps = a in system_ranks and b in system_ranks and system_ranks[b] < system_ranks[a]
                if not keeps:
                    offenders.append(f'{source} -> {target}')
        self.assertGreater(len(ranks), 5)
        self.assertEqual(offenders, [])

    def test_no_vkm_core_file_includes_the_render_system(self):
        # system/render/ is vkm_render, which a gameplay module does not link. A vkm_core file that calls into it links on Linux, and fails where vkm_core is loaded without vkm_render.
        engine = ROOT / 'src' / 'engine'
        found = []
        for p in source_files('src/engine'):
            source = p.relative_to(engine).as_posix()
            if not source.startswith('system/render/'):
                found.extend(f'{source} -> {target}' for target in includes(p) if target.startswith('system/render/'))
        self.assertEqual(found, [])

    def test_every_backend_include_keeps_the_layer_order(self):
        # Folders of one step are peers, and anyone may include the top level's shared files. A backend's editor/ is its own target, above the rest.
        page = text(DOCS / 'core' / 'architecture.md')
        found = re.search(r"The backend: `([^`]+)`; the top\s+level's three shared files \(([^)]*)\)", page)
        ranks = {}
        for rank, step in enumerate(found.group(1).split('<')):
            for name in step.strip().strip('{}').split(','):
                ranks['' if 'top level' in name else name.strip()] = rank
        shared = {f'{name}.h' for name in re.findall(r'`(\w+)`', found.group(2))}
        self.assertEqual(len(shared), 3)

        offenders = []
        for api in APIS:
            backend = ROOT / 'src' / 'backend' / api
            for p in source_files(f'src/backend/{api}'):
                source = p.relative_to(backend).as_posix()
                if source.startswith('editor/'):
                    continue
                for target in includes(p):
                    if not (backend / target).exists() or target in shared:
                        continue
                    a, b = (path.split('/')[0] if '/' in path else '' for path in (source, target))
                    if a not in ranks or b not in ranks or ranks[b] > ranks[a]:
                        offenders.append(f'{source} -> {target}')
        self.assertEqual(offenders, [])

    def test_the_editors_core_includes_none_of_its_ui(self):
        # CMake builds the UI (vkm_editor) from the folders the page names. Every folder of the editor is the core's or the UI's.
        core, ui = editor_segments()
        editor = ROOT / 'src' / 'editor'
        folders = {p.relative_to(editor).parts[0] for p in source_files('src/editor') if len(p.relative_to(editor).parts) > 1}
        self.assertEqual(sorted(folders), sorted(core | set(ui)))
        built = re.search(r'set\(_ui_folders ([^)]*)\)', text(editor / 'CMakeLists.txt')).group(1).split()
        self.assertEqual(sorted(built), sorted(ui))
        found = []
        for p in source_files('src/editor'):
            source = p.relative_to(editor).as_posix()
            if source.split('/')[0] not in ui:
                found.extend(f'{source} -> {target}' for target in includes(p)
                             if target.split('/')[0] in ui and (editor / target).exists())
        self.maxDiff = None
        self.assertEqual(found, [])

    def test_the_editors_ui_keeps_its_order(self):
        # A folder includes its own step and the ones below it.
        _, ui = editor_segments()
        editor = ROOT / 'src' / 'editor'
        found = []
        for p in source_files('src/editor'):
            source = p.relative_to(editor).as_posix()
            a = source.split('/')[0]
            if a not in ui:
                continue
            for target in includes(p):
                b = target.split('/')[0]
                if b in ui and b != a and (editor / target).exists() and ui[b] > ui[a]:
                    found.append(f'{source} -> {target}')
        self.assertGreater(len(ui), 5)
        self.maxDiff = None
        self.assertEqual(found, [])

    def test_the_editors_ui_writes_the_world_only_through_the_history(self):
        # docs/editor/worlds-and-undo.md, "Undo and redo": the UI reads the world as a const Scene. One UI file, which the page names, reads the frame's mutable one.
        _, ui = editor_segments()
        page = text(DOCS / 'editor' / 'worlds-and-undo.md')
        door = re.search(r"so one UI file reads it, `src/editor/([^`]+)`", page).group(1)
        editor = ROOT / 'src' / 'editor'
        self.assertTrue((editor / door).exists())
        written = re.compile(r'(\.|->)scene\b(?!\s*\()|(?<!const )\bScene\s*[&*]')
        found = []
        for p in source_files('src/editor'):
            source = p.relative_to(editor).as_posix()
            if source.split('/')[0] not in ui or source == door:
                continue
            for number, line in enumerate(text(p).split('\n'), 1):
                code = line.split('//')[0]
                if not code.lstrip().startswith(('*', '/*')) and written.search(code):
                    found.append(f'{source}:{number}')
        self.maxDiff = None
        self.assertEqual(found, [])

    def test_the_editors_folders_include_one_another_in_no_cycle(self):
        # The editor's root, which every folder reads, is left out.
        editor = ROOT / 'src' / 'editor'
        reads = {}
        for p in source_files('src/editor'):
            source = p.relative_to(editor).as_posix()
            for target in includes(p):
                a, b = source.split('/')[0], target.split('/')[0]
                if '/' in source and '/' in target and a != b and (editor / target).exists():
                    reads.setdefault(a, {}).setdefault(b, f'{source} -> {target}')

        def reaches(start, goal):
            seen, folders = set(), [start]
            while folders:
                folder = folders.pop()
                if folder == goal:
                    return True
                if folder not in seen:
                    seen.add(folder)
                    folders.extend(reads.get(folder, {}))
            return False

        # An include from a into b closes a cycle when b reaches a again. One is named for each pair of folders.
        found = [include for a, read in sorted(reads.items()) for b, include in sorted(read.items()) if reaches(b, a)]
        self.assertGreater(len(reads), 5)
        self.maxDiff = None
        self.assertEqual(found, [])

    def test_the_pass_table_is_the_order_the_backend_runs_its_passes(self):
        # The list GLBackend's constructor builds (m_passes) is the order they run.
        built = re.search(r'm_passes\{\{(.*?)\}\}', text(ROOT / 'src/backend/opengl/gl_backend.cpp'), re.S)
        self.assertIsNotNone(built)
        run = re.findall(r'\{"(\w+)",', built.group(1))
        page = text(DOCS / 'render' / 'inside.md')
        table = page.split('\n## The passes\n')[1].split('\n#')[0]
        rows = re.findall(r'^\| (\d+) \| (\w+) \|', table, re.M)
        self.assertGreater(len(run), 10)
        self.assertEqual([int(number) for number, _ in rows], list(range(1, len(rows) + 1)))
        self.assertEqual([name for _, name in rows], run)

    def test_no_engine_file_names_glfw_or_the_systems_headers(self):
        # The Windows headers and GLFW are vkmPlatform's, and Winsock is vkmNetwork's. The editor and a backend reach GLFW themselves.
        named = re.compile(r'glfw|windows(?:_api)?\.h|winsock', re.I)
        found = []
        for p in source_files('src/engine'):
            for number, line in enumerate(text(p).split('\n'), 1):
                if named.search(line):
                    found.append(f'{p.relative_to(ROOT)}:{number}')
        self.assertEqual(found, [])

    def test_no_header_opens_a_namespace_to_its_includers(self):
        # A directive in a header reaches every file that includes it. A game's header may have an alias inside braces, where it is its own namespace's (`namespace Engine = Vkm::Engine;`).
        directive = re.compile(r'^[ \t]*using\s+namespace\b', re.M)
        alias = re.compile(r'^[ \t]*namespace\s+\w+\s*=', re.M)

        def opened(source, of_a_game):
            """The lines of @p source that open a namespace to its includers."""
            code = code_only(source)
            at = [m.start() for m in directive.finditer(code)]
            at += [m.start() for m in alias.finditer(code)
                   if not of_a_game or code.count('{', 0, m.start()) == code.count('}', 0, m.start())]
            return [code.count('\n', 0, offset) + 1 for offset in sorted(at)]

        headers = [p for p in source_files('src', 'app', 'tests', 'examples', 'templates') if p.suffix == '.h']
        games = [p for p in headers if PROJECTS.match(p.relative_to(ROOT).as_posix())]
        engine = [p for p in headers if p not in games]
        shown = [(page, fence, block) for page in PAGES for fence, block in code_blocks(page)
                 if '#pragma once' in block]
        found = []
        for headers, of_a_game in ((engine, False), (games, True)):
            for p in headers:
                found.extend(f'{p.relative_to(ROOT)}:{line}' for line in opened(text(p), of_a_game))
        for page, fence, block in shown:
            found.extend(f'{page.relative_to(ROOT)}:{fence + line}' for line in opened(block, True))
        self.assertGreater(len(engine), 400)
        self.assertTrue(games)
        self.assertGreater(len(shown), 1)
        self.assertEqual(found, [])

    def test_every_source_that_logs_names_its_category(self):
        # A line without one does not say which subsystem wrote it. A game's module gets its category from its build.
        logs = re.compile(r'\bLOG_(?:DEBUG|INFO|WARNING|ERROR|FATAL)\s*\(')
        logging = [p for p in source_files('src', 'app') if p.suffix == '.cpp' and logs.search(code_only(text(p)))]
        found = [p.relative_to(ROOT).as_posix() for p in logging if '#define VKM_LOG_CATEGORY "' not in text(p)]
        self.assertTrue(logging)
        self.assertEqual(found, [])

    def test_an_example_includes_the_standard_library_glm_its_own_files_and_the_engines_headers_alone(self):
        # An example teaches a game to reach the engine by the paths its SDK installs: behavior_api.h, and the header of each component and other part of the engine it names.
        include = re.compile(r'^\s*#\s*include\s*([<"])([^">]+)[">]', re.M)
        games = [p for p in source_files('examples', 'templates') if p.relative_to(ROOT).parts[2:3] == ('src',)]
        found = []
        for p in games:
            src = ROOT.joinpath(*p.relative_to(ROOT).parts[:3])
            for bracket, name in include.findall(text(p)):
                standard = bracket == '<' and re.fullmatch(r'[a-z_]+', name)
                glm = bracket == '<' and name.startswith('glm/')
                own = bracket == '"' and ((p.parent / name).is_file() or (src / name).is_file())
                engine = bracket == '"' and (ROOT / 'src' / 'engine' / name).is_file()
                if not (standard or glm or own or engine):
                    found.append(f'{p.relative_to(ROOT).as_posix()}: {name}')
        self.assertTrue(games)
        self.assertEqual(found, [])

    def test_no_test_names_an_example(self):
        # An example is free to change, so a test only walks their folder. A project a test reads by name is one of tests/projects/. Only tests/play/, which holds the examples to their own rules, names them.
        named = re.compile(r'\bexamples(?:\(\)\s*/\s*"|"?\s*/\s*["\w$])|\bExample\s+\w+\("')
        tests = [ROOT / f for f in OURS if f.startswith('tests/') and not f.startswith(('tests/docs/', 'tests/projects/', 'tests/play/'))
                 and Path(f).suffix in ('.cpp', '.h', '.py', '.txt', '.cmake')]
        found = [f'{p.relative_to(ROOT).as_posix()}:{number}' for p in tests
                 for number, line in enumerate(text(p).split('\n'), 1) if named.search(line)]
        self.assertGreater(len(tests), 100)
        self.assertEqual(found, [])

    def test_no_workflow_names_an_example(self):
        # A job that names an example fails once that example changes, and only on GitHub. So a job walks the examples' folder.
        examples = {f.split('/')[1] for f in OURS if re.match(r'examples/[^/]+/', f)}
        named = re.compile(rf'\b(?:{"|".join(examples)})\b', re.I)
        workflows = [f for f in OURS if f.startswith('.github/workflows/')]
        found = [f'{f}:{number}' for f in workflows
                 for number, line in enumerate(text(ROOT / f).split('\n'), 1) if named.search(line)]
        self.assertTrue(examples)
        self.assertTrue(workflows)
        self.assertEqual(found, [])

    def test_no_header_includes_every_scene_component_or_its_code(self):
        # The component list's own header only declares its types, and the code of each component's row and card is compiled once, in a file of its folder. A header that held them would rebuild every file that includes it when any component changes (docs/io/inside.md, "ComponentSerializer").
        every = {'io/scene/scene_component_types.h', 'io/scene/rows/component_rows.h', 'panels/inspector/component_cards.h'}
        headers = [p for p in source_files('src', 'app', 'tests', 'examples', 'templates') if p.suffix == '.h']
        found = [f'{p.relative_to(ROOT)} -> {target}' for p in headers for target in includes(p) if target in every]
        self.assertGreater(len(headers), 400)
        self.assertEqual(found, [])

    def test_no_header_reaches_json_hpp_but_the_json_code(self):
        # Including json.hpp costs a file its parse and the parser that json's own literal instantiates, whether the file uses JSON or not. So a header that only names a JSON value includes json_fwd.hpp (docs/core/architecture.md, "Conventions"). These headers need the whole type: io/json/'s helpers, the scene format's component code and the tests' glTF writer.
        whole = {'io/json/json_number.h', 'io/json/json_vec.h', 'io/json/own_file.h', 'io/json/reflect_json.h', 'io/scene/rows/component_rows.h', 'harness/gltf.h'}
        library = re.compile(r'^\s*#\s*include\s*<nlohmann/json\.hpp>', re.M)
        headers = [p for p in source_files('src', 'app', 'tests', 'examples', 'templates') if p.suffix == '.h']
        found = []
        for p in headers:
            if any(p.as_posix().endswith('/' + name) for name in whole):
                continue
            reached = (['nlohmann/json.hpp'] if library.search(text(p)) else []) + [i for i in includes(p) if i in whole]
            found.extend(f'{p.relative_to(ROOT)} -> {target}' for target in reached)
        self.assertGreater(len(headers), 400)
        self.assertEqual(found, [])

    def test_only_the_named_walkers_include_every_scene_component(self):
        # Each of them compiles again when any component changes (docs/tools/building.md, "What a change rebuilds").
        walkers = {'src/editor/undo/component_commands.cpp', 'src/editor/undo/entity_snapshot.cpp',
                   'src/editor/undo/prefab_overrides.cpp', 'tests/io/scenes.cpp'}
        files = source_files('src', 'app', 'tests', 'examples', 'templates')
        found = {p.relative_to(ROOT).as_posix() for p in files if 'io/scene/scene_component_types.h' in includes(p)}
        self.assertEqual(found, walkers)

    def test_a_file_includes_a_components_header_only_to_name_it(self):
        # A change to a component rebuilds each file that includes its header. The header that gathers every component for the walkers above is the exception (docs/tools/building.md, "What a change rebuilds").
        gather = {'src/engine/io/scene/scene_component_types.h'}
        declared = {}
        for p in source_files('src/engine/ecs/component'):
            source = code_only(text(p))
            names = re.findall(r'^\s*(?:struct|class|enum class|enum)\s+(\w+)', source, re.M)
            names += re.findall(r'^\s*using\s+(\w+)\s*=', source, re.M)
            names += re.findall(r'^[\w:<>,*& ]+\s\**&?(\w+)\s*\(', source, re.M)
            declared[p.relative_to(ROOT / 'src/engine').as_posix()] = set(names)
        found = []
        for p in source_files('src', 'app', 'tests', 'examples', 'templates'):
            if p.relative_to(ROOT).as_posix() in gather:
                continue
            used = set(re.findall(r'\w+', code_only(text(p))))
            found += [f'{p.relative_to(ROOT)} -> {i}' for i in includes(p) if declared.get(i) and not declared[i] & used]
        self.assertGreater(len(declared), 40)
        self.assertEqual(found, [])

    def test_no_engine_file_includes_a_librarys_detail(self):
        # The SDK's install leaves a library's detail/ out (cmake/install.cmake), so an include of one builds only in this tree.
        detail = re.compile(r'^\s*#\s*include\s*[<"](vkm_\w+/detail/[^">]+)[">]', re.M)
        found = []
        for p in source_files('src', 'app', 'tests', 'examples', 'templates'):
            found.extend(f'{p.relative_to(ROOT)} -> {target}' for target in detail.findall(text(p)))
        self.assertEqual(found, [])

    def test_a_header_is_one_source_files(self):
        # A .cpp's own header is its first include. Shared on purpose: the inspector's cards and the scene format's rows, a file for each folder of components, and the scene format's Script row, which the script system defines because io may not include behaviors.
        shared = {'panels/inspector/cards.h', 'io/scene/rows/component_rows.h', 'io/scene/component_serializer.h'}
        first = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.M)
        headers = [f for f in OURS if f.startswith(('src/', 'app/')) and f.endswith('.h')]
        found = []
        for p in source_files('src', 'app'):
            included = first.search(text(p)) if p.suffix == '.cpp' else None
            if not included or included.group(1) in shared or Path(included.group(1)).stem == p.stem:
                continue
            # A main's first include is a library's header.
            if any(h.endswith('/' + included.group(1)) for h in headers):
                found.append(f'{p.relative_to(ROOT)} starts with {included.group(1)}')
        self.assertEqual(found, [])

    def test_no_editor_file_patches_imguis_draw_lists(self):
        # ImGui's vertices hold whatever ImGui added last, so the editor draws a shape it wants otherwise itself.
        patched = re.compile(r'\b(?:VtxBuffer|IdxBuffer|_VtxWritePtr|_IdxWritePtr)\b')
        found = [f'{p.relative_to(ROOT)}:{number}' for p in source_files('src/editor')
                 for number, line in enumerate(code_only(text(p)).split('\n'), 1) if patched.search(line)]
        self.assertEqual(found, [])

    def test_no_function_of_a_ruled_folder_runs_past_sixty_lines(self):
        # Past it a function does several jobs, each with a heading comment that wants to be a function named so.
        found = [f'{p.relative_to(ROOT)}:{line}: {name} is {lines} lines'
                 for p in source_files(*IMPLEMENTATION_RULED)
                 for name, line, lines in function_definitions(p) if lines > FUNCTION_LINES]
        self.assertEqual(found, [])

    def test_no_function_of_a_ruled_folder_is_named_for_a_metaphor(self):
        # A function is named with the verb a reader would search for: heldAs is a find, land a table write.
        found = [f'{p.relative_to(ROOT)}:{line}: {name}'
                 for p in source_files(*IMPLEMENTATION_RULED)
                 for name, line, _ in function_definitions(p)
                 if METAPHOR_FORMS & {word.lower() for word in re.findall(r'[A-Z]?[a-z]+', name)}
                 and (p.relative_to(ROOT).as_posix(), name) not in METAPHOR_WORDS_MEANT]
        self.assertEqual(found, [])

    def test_each_fact_the_io_area_states_once_has_one_writer(self):
        # The one file that may walk a folder, spell a table row's use, or read a held asset's use. No thread-local flag may carry a mode, because a Loader says how a load reads.
        writers = {
            re.compile(r'directory_iterator\b'): ['src/engine/io/list_files.cpp'],
            re.compile(r'AssetType::Texture\s*\?[^;]*\.spelled\(\)'): ['src/engine/io/asset/asset_folder.cpp'],
            re.compile(r'TextureAsset>\s*\)\s*[\w.]+\s*=[^;]*\.use\(\)|\bTextureUse\s+useOf\s*\('): ['src/engine/io/asset/asset_folder.h'],
            re.compile(r'\bthread_local\s+(?:bool\b|[\w:<>]+\s*\*)'): [],
        }
        code = {p.relative_to(ROOT).as_posix(): code_only(text(p)) for p in source_files('src', 'app')}
        for pattern, named in writers.items():
            with self.subTest(pattern.pattern):
                self.assertEqual([f for f, written in code.items() if pattern.search(written)], named)

    def test_a_load_says_its_failures_through_its_loader(self):
        # A caller that notes a load's failures (Loader::notingFailures) never sees one said straight to the error list. The loader's own file says them (Loader::reportFailure).
        said = re.compile(r'\breportError\s*\(')
        readers = [*source_files('src/engine/io'), ROOT / 'src/engine/system/script/scene_script.cpp']
        found = [p.relative_to(ROOT).as_posix() for p in readers
                 if said.search(code_only(text(p))) and p.relative_to(ROOT).as_posix() != 'src/engine/io/asset/asset_loader.cpp']
        self.assertEqual(found, [])

    def test_every_project_in_the_tree_ignores_what_the_tools_make_in_it(self):
        # tools/generated.txt is a new project's .gitignore. The engine's own projects are run in place, so the engine's .gitignore must ignore the same in each.
        lines = [line.strip() for line in text(ROOT / 'tools' / 'generated.txt').splitlines()]
        made = [line.strip('/') + ('/made' if line.endswith('/') else '') for line in lines if line and not line.startswith('#')]
        projects = sorted(f.rsplit('/', 1)[0] for f in OURS if re.fullmatch(PROJECTS.pattern + r'project\.json', f))
        paths = [f'{project}/{name}' for project in projects for name in made]
        ignored = subprocess.run(['git', '-C', str(ROOT), 'check-ignore', '--no-index', *paths],
                                 capture_output=True, text=True).stdout.split()
        self.assertTrue(projects)
        self.assertEqual([p for p in paths if p not in ignored], [])

    def test_every_place_that_states_the_least_cmake_states_the_roots(self):
        declared = re.compile(r'cmake_minimum_required\(VERSION (\d+\.\d+)')
        floor = declared.search(text(ROOT / 'CMakeLists.txt')).group(1)
        stated = []
        for f in OURS:
            if f.endswith('/CMakeLists.txt'):
                stated += [(f, v) for v in declared.findall(text(ROOT / f))]
            elif f.endswith('.md') or (f.startswith('tools/') and f.endswith('.py')):
                stated += [(f, v) for v in re.findall(r'\bCMake (\d+\.\d+)', text(ROOT / f))]
        self.assertTrue(stated)
        self.assertEqual([f'{f}: {v}' for f, v in stated if v != floor], [])

    def test_every_library_of_ours_pins_the_engines_toolchain(self):
        # A CI on another toolchain, or on a copy that drifts, tests one that no release is built with.
        engine = json.loads(text(ROOT / 'tools/toolchain.json'))
        libraries = sorted(m for m in (ROOT / 'modules').glob('vkm*') if (m / '.github/workflows').is_dir())
        self.assertTrue(libraries)
        self.assertEqual([str(m.relative_to(ROOT)) for m in libraries if not (m / 'ci/toolchain.json').is_file()], [])
        copies = {c: json.loads(text(c)) for c in (m / 'ci/toolchain.json' for m in libraries)}
        # A copy pins both compilers a release builds with (VKM_COMPILER's two), CMake and Ninja, on every system the engine pins.
        drifted = [f'{c.relative_to(ROOT)}: {system} {tool}' for c, copy in copies.items() for system, pins in copy.items()
                   for tool, pin in pins.items() if engine.get(system, {}).get(tool) != pin]
        missing = [f'{c.relative_to(ROOT)}: {system} {tool}' for c, copy in copies.items() for system in engine
                   for tool in ('gcc', 'clang', 'cmake', 'ninja') if tool not in copy.get(system, {})]
        self.assertEqual(drifted, [])
        self.assertEqual(missing, [])


class TheDocsComeInLevels(unittest.TestCase):
    """docs/ under each rule of levels.py and reference.py."""

    def setUp(self):
        self.maxDiff = None
        self.docs = levels.Docs(ROOT, OURS)

    def test_every_page_of_a_level_fits_its_size(self):
        self.assertEqual(levels.pages_past_their_size(self.docs), [])

    def test_every_page_is_linked_from_the_level_above(self):
        self.assertEqual(levels.pages_not_linked_from_above(self.docs), [])

    def test_every_part_says_its_ideas_what_it_talks_to_and_where_its_code_is(self):
        self.assertGreater(len(self.docs.of('level 1')), 10)
        self.assertEqual(levels.parts_missing_a_section(self.docs), [])

    def test_every_source_folder_is_one_parts(self):
        self.assertGreater(len(levels.source_folders(OURS)), 30)
        self.assertEqual(levels.folders_without_their_part(self.docs), [])

    def test_every_page_opens_with_a_plain_paragraph(self):
        self.assertEqual(levels.openings_not_plain(self.docs), [])

    def test_no_two_pages_share_a_title(self):
        self.assertEqual(levels.titles_shared(self.docs), [])

    def test_the_reference_is_what_the_code_says(self):
        for name, page in reference.made(ROOT).items():
            with self.subTest(name):
                self.assertTrue((ROOT / name).is_file(), f'{name} is not made: run python3 tests/docs/reference.py')
                self.assertEqual(text(ROOT / name), page, 'run python3 tests/docs/reference.py')


class EachLevelRuleFindsItsDefect(unittest.TestCase):
    """Each rule of levels.py and reference.py, on a small tree that keeps them all and then on that tree with one defect."""

    PART = ('# Sound\n\nSound plays what a game asks for.\n\n## The ideas\n\n' + '- An idea.\n' * 5 + '\n[Inside](audio/inside.md)\n\n'
            '## What it talks to\n\nThe scene.\n\n## Where the code is\n\n- `src/engine/system/audio/`\n')
    KEPT = {
        'docs/README.md':         '# The engine\n\nAn engine.\n\n[Sound](audio.md), [recipes](recipes.md), [lists](reference/systems.md)\n',
        'docs/audio.md':          PART,
        'docs/audio/inside.md':   '# Inside sound\n\nHow sound works.\n',
        'docs/recipes.md':        '# Recipes\n\nOne task each.\n\n- [Play a sound](recipes/play.md)\n',
        'docs/recipes/play.md':   '# Play a sound\n\nPlay one.\n',
        'docs/reference/systems.md': '# Systems\n\nEvery system.\n',
        'src/engine/system/audio/sound.h': '',
    }

    def found(self, rule, files=None):
        """What @p rule finds in the kept tree with @p files, each a path's text, in place of its own."""
        files = {**self.KEPT, **(files or {})}
        with tempfile.TemporaryDirectory() as folder:
            for name, written in files.items():
                (Path(folder) / name).parent.mkdir(parents=True, exist_ok=True)
                (Path(folder) / name).write_text(written, encoding='utf-8')
            return rule(levels.Docs(folder, files))

    def test_the_kept_tree_breaks_no_rule(self):
        for rule in (levels.pages_past_their_size, levels.pages_not_linked_from_above, levels.parts_missing_a_section,
                     levels.folders_without_their_part, levels.openings_not_plain, levels.titles_shared):
            with self.subTest(rule.__name__):
                self.assertEqual(self.found(rule), [])

    def test_a_page_past_its_size_is_found(self):
        long = ' '.join(['word'] * (levels.ROWS * levels.COLUMNS // 5))  # a screen and a title: one paragraph, as many rows as it wraps to
        self.assertEqual(self.found(levels.pages_past_their_size, files={'docs/audio/inside.md': f'# Inside sound\n\n{long}\n'}), [])
        for page in ('docs/README.md', 'docs/recipes/play.md'):
            with self.subTest(page):
                self.assertEqual(len(self.found(levels.pages_past_their_size, files={page: f'# A page\n\n{long}\n'})), 1)
        self.assertEqual(self.found(levels.pages_past_their_size, files={'docs/audio.md': f'# Sound\n\n{long}\n'}), [])
        self.assertEqual(len(self.found(levels.pages_past_their_size, files={'docs/audio.md': f'# Sound\n\n{long}\n\n{long}\n'})), 1)

    def test_a_page_the_level_above_does_not_link_is_found(self):
        index = self.KEPT['docs/README.md']
        for page, files in (
            ('docs/audio.md', {'docs/README.md': index.replace('(audio.md)', '(audio/inside.md)')}),
            ('docs/audio/inside.md', {'docs/audio.md': self.PART.replace('(audio/inside.md)', '(recipes.md)'),
                                      'docs/README.md': index + '[Inside](audio/inside.md)\n'}),
            ('docs/recipes/play.md', {'docs/recipes.md': '# Recipes\n\nNone yet.\n'}),
            ('docs/reference/systems.md', {'docs/README.md': index.replace('(reference/systems.md)', '(recipes.md)')}),
            ('docs/light/inside.md', {'docs/light/inside.md': '# Inside light\n\nA part with no page of its own.\n'}),
        ):
            with self.subTest(page):
                self.assertEqual([line.split(':')[0] for line in self.found(levels.pages_not_linked_from_above, files=files)], [page])

    def test_a_part_without_a_section_is_found(self):
        for title in (levels.IDEAS, levels.TALKS, levels.CODE):
            with self.subTest(title):
                files = {'docs/audio.md': self.PART.replace(f'## {title}\n', '## Another\n')}
                self.assertEqual(self.found(levels.parts_missing_a_section, files=files), [f'docs/audio.md: no section "{title}"'])
        for ideas in (levels.LEAST_IDEAS - 1, levels.MOST_IDEAS + 1):
            with self.subTest(ideas):
                files = {'docs/audio.md': self.PART.replace('- An idea.\n' * 5, '- An idea.\n' * ideas)}
                self.assertEqual(len(self.found(levels.parts_missing_a_section, files=files)), 1)

    def test_a_folder_on_no_parts_page_or_on_two_is_found(self):
        new = {'src/engine/system/light/light.h': ''}
        self.assertEqual(len(self.found(levels.folders_without_their_part, files=new)), 1)
        again = {'docs/noise.md': self.PART.replace('`src/engine/system/audio/`', '`src/engine/system/audio/`, `tools/noise/`')}
        self.assertEqual(len(self.found(levels.folders_without_their_part, files=again)), 1)
        renamed = {'docs/noise.md': self.PART.replace('`src/engine/system/audio/`', '`tools/cook/`')}
        self.assertEqual(len(self.found(levels.folders_without_their_part, files=renamed)), 1)

    def test_an_opening_that_is_not_a_plain_paragraph_is_found(self):
        for said in ('- A list.', '| A | table |', '## A heading', '`Scene` holds entities.', 'Plays `Sound`.',
                     ' '.join(['Words'] + ['more'] * levels.SENTENCE) + '.'):
            with self.subTest(said):
                self.assertEqual(len(self.found(levels.openings_not_plain, files={'docs/audio/inside.md': f'# Inside sound\n\n{said}\n'})), 1)

    def test_a_summary_of_two_sentences_is_found(self):
        for source, found in (
            ('/// Drop every step. The scene stays.', [1]),
            ('/// Drop every step.\n/// The scene stays.', [1]),
            ('/**\n * @brief Drop every step. The scene stays.\n */', [2]),
            ('/**\n * @brief Drop every step.\n * The scene stays.\n */', [2]),
            ('/// Drop every step (a parked one too. All of them).', []),
            ('/// The squares i0 .. i1 of `a. B`.', []),
            ('/**\n * @brief Drop every step.\n *\n * The scene stays. So does its file.\n */', []),
            ('/**\n * @brief Drop every step.\n * @param all The parked ones. Too.\n */', []),
        ):
            with self.subTest(source):
                self.assertEqual(long_summaries(source), found)

    def test_a_page_or_a_heading_that_is_gone_is_found(self):
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / 'docs').mkdir()
            (Path(folder) / 'docs' / 'audio.md').write_text('# Sound\n\n## The `Ear`\n\n```\n# Not a heading\n```\n', encoding='utf-8')
            for said, gone in (
                ('It is heard (docs/audio.md, "The Ear").', []),
                ('docs/audio.md, "The ear", says why.', ['docs/audio.md, "The ear"']),
                ('docs/audio.md\'s "Not a heading"', ['docs/audio.md, "Not a heading"']),
                ('docs/audio.md#the-ear says why.', []),
                ('docs/audio.md#an-ear says why.', ['docs/audio.md#an-ear']),
                ('See docs/audio.md and docs/light.md, "Lamps".', ['docs/light.md']),
                ('blob/master/docs/light.md#lamps', ['docs/light.md']),
            ):
                with self.subTest(said):
                    self.assertEqual(pages_gone(said, Path(folder)), gone)

    def test_two_pages_of_one_title_are_found(self):
        files = {'docs/audio/inside.md': '# Sound\n\nHow sound works.\n'}
        self.assertEqual(len(self.found(levels.titles_shared, files=files)), 2)

    def reflected(self, header):
        """The types of a tree whose one header is @p header, and whose one enum is Wave."""
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'src/engine/system/audio/sound.h'
            path.parent.mkdir(parents=True)
            path.write_text(header, encoding='utf-8')
            return reference.reflected_types(path, Path(folder), {'Wave': ['Saw']}, reference.declared_in(Path(folder)))

    def test_the_reference_reads_what_the_code_declares(self):
        header = """
            namespace Vkm::Engine {
            namespace Config { constexpr int MOST = 2; }
            struct Voice { float nearest = 1e-2f; };
            /// Plays one sound: a step, a door. Heard by the listener.
            struct Sound {
                static constexpr int MOST = 2 * Config::MOST;  ///< Not a field.
                static constexpr int SIZES[] = {1, 2, 4};
                float volume = 0.50f;  // How loud; none of this is read.
                float nearest = Voice{}.nearest;
                Wave wave = Wave::SAW;
                std::vector<glm::vec2> fade{{0.0f, 1.0f}, {2.0f, 0.5f}};
                int size = 1;
                void play() { int made = 0; }
                static bool plays(const Sound& sound) { return listed(SIZES, sound.size); }
            };
            } // namespace Vkm::Engine
            VKM_REFLECT_BEGIN(::Vkm::Engine::Sound)
                VKM_F(volume, -Sound::MOST, MOST, "How loud, \\"full\\" at 1")
                VKM_F(nearest)
                VKM_F(wave)
                VKM_F(fade)
                VKM_F(size)
            VKM_REFLECT_END()
        """
        [sound] = self.reflected(header)
        self.assertEqual((sound.name, sound.header, sound.brief), ('Sound', 'system/audio/sound.h', 'Plays one sound: a step, a door.'))
        self.assertEqual(sound.fields, [
            reference.Field('volume', 'float', '0.5', '-4', '4', 'How loud, "full" at 1'),
            reference.Field('nearest', 'float', '0.01', None, None, ''),
            reference.Field('wave', 'Wave', 'Wave::SAW', None, None, ''),
            reference.Field('fade', 'std::vector<glm::vec2>', '{{0, 1}, {2, 0.5}}', None, None, ''),
            reference.Field('size', 'int', '1', None, None, '', '1, 2, 4')
        ])
        with self.assertRaisesRegex(ValueError, 'no header declares LOUDEST'):
            self.reflected(header.replace('-Sound::MOST', 'LOUDEST'))

    def jobs_of_a_studio(self, added):
        """The page of jobs of a tree whose one job is a studio that adds itself with @p added."""
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / 'src/editor/studio.cpp'
            source.parent.mkdir(parents=True)
            source.write_text(f'Studio::Studio() {{\n    {added}\n}}\n', encoding='utf-8')
            header = 'class Studio {\n    /// The room that lights a preview. Painted once.\n    std::optional<FrameJob::Piece> next();\n};\n'
            source.with_suffix('.h').write_text(header, encoding='utf-8')
            return reference.jobs_page(Path(folder))

    def test_every_job_added_to_a_lane_is_listed_or_found(self):
        listed = self.jobs_of_a_studio('m_lane.add({*this, &Studio::next, &Studio::run}, 0, "Editor/Studio");')
        self.assertIn('| 0 | `Editor/Studio` | The room that lights a preview. |', listed)
        with self.assertRaisesRegex(ValueError, 'src/editor/studio.cpp'):
            self.jobs_of_a_studio('m_lane.add({*this, &Studio::next, &Studio::run}, FIRST, "Editor/Studio");')


class TheDrawCheckFindsItsDefect(unittest.TestCase):
    """calls_drawing_twice, on code that breaks its rule and on code that keeps it."""

    def draws(self, code):
        """The most draws one call of @p code takes in its arguments, 0 when none takes two."""
        wraps, given = drawing_functions({Path('seeded.cpp'): code})
        return max((count for _, count in calls_drawing_twice(code, wraps, given)), default=0)

    def test_two_draws_in_one_calls_arguments_are_found(self):
        for code in (
            'void f(Rng& rng) { g(rng.nextFloat(), rng.nextFloat()); }',
            'void f() { g(Math::Random::value(), Math::Random::range(0, 1)); }',
            'void f(Rng& rng) { g(h(rng.nextFloat()), vec2{rng.nextFloat(), 0}); }',
            'float one() { return m_rng.nextFloat(); } void f() { g(one(), one()); }',
            'vec3 point(Rng& rng, int a) { int b; } void f() { g(point(rng, 1), point(m_rng, 2)); }',
            'float one(Rng& source) { return source.nextFloat(); } void f(Rng& source) { g(one(source), one(source)); }',
            'void f(Rng& rng) { each([&] { g(rng.nextFloat(), rng.nextFloat()); }); }',
            'void f(Rng& rng) { g(rng.nextFloat(), [&] { return rng.nextFloat(); }()); }',
            'void f(Rng& rng) { g([&] { return rng.nextFloat(); }(), [&] { return rng.nextFloat(); }()); }',
            'void f(Rng& rng) { g(rng.nextFloat(), [&] { return [&] { return rng.nextFloat(); }(); }()); }',
        ):
            with self.subTest(code):
                self.assertEqual(self.draws(code), 2)

    def test_draws_that_have_an_order_are_no_defect(self):
        for code in (
            'void f(Rng& rng) { const float a = rng.nextFloat(); g(a, rng.nextFloat()); }',
            'void f(Rng& rng) { each([&] { const float a = rng.nextFloat(); const float b = rng.nextFloat(); }); }',
            'void f(Rng& rng) { g([&] { const float a = rng.nextFloat(); return a + rng.nextFloat(); }(), 1); }',
            'void f(Rng& rng) { g(rng.nextFloat(), [&] { return rng.nextFloat(); }); }',
            'vec3 point(Rng& rng, int a) { int b; } void f() { g(point(here, 1), point(there, 2)); }',
        ):
            with self.subTest(code):
                self.assertEqual(self.draws(code), 0)


class TheInverseCheckFindsItsDefect(unittest.TestCase):
    """inverted_world_matrices, on code that breaks its rule and on code that keeps it."""

    def test_an_inverted_world_matrix_is_found(self):
        for code in (
            'const glm::mat4 back = glm::inverse(HierarchyOperations::computeWorldMatrix(scene, id));',
            'const glm::mat4 model = resolvedWorldMatrix(scene, id, at); g(glm::inverse(model));',
            'const glm::mat4 up = id ? computeWorldMatrix(scene, id) : one; g(glm::inverse(glm::mat3(up)));',
            'void f(const glm::mat4& up) {} void g() { const glm::mat4 up(computeWorldMatrix(scene, id)); h(glm::inverse(up)); }',
        ):
            with self.subTest(code):
                self.assertEqual(inverted_world_matrices(code), [1])

    def test_another_inverse_is_no_defect(self):
        for code in (
            'const glm::mat4 back = HierarchyOperations::spaceOf(scene, id).fromWorld;',
            'const glm::mat4 seen = glm::inverse(view) * HierarchyOperations::computeWorldMatrix(scene, id);',
            'const glm::quat back = glm::inverse(Math::worldRotationOf(computeWorldMatrix(scene, id)));',
            'void f() { const glm::mat4 up = computeWorldMatrix(scene, id); } void g(const glm::mat4& up) { h(glm::inverse(up)); }',
        ):
            with self.subTest(code):
                self.assertEqual(inverted_world_matrices(code), [])


def report_the_code_size():
    """Print each area's code lines and every file of src/ or app/ past 1,500 lines. Nothing here fails."""
    long_file = 1500  # in lines
    areas, long = {}, []
    for path in source_files('src', 'app'):
        rel = path.relative_to(ROOT).parts
        area = '/'.join(rel[:2]) if rel[0] == 'src' else rel[0]
        areas[area] = areas.get(area, 0) + code_lines(path)
        lines = text(path).count('\n')
        if lines > long_file:
            long.append(f'{path.relative_to(ROOT)} is {lines} lines')
    print('How much code each area holds:')
    for area, lines in sorted(areas.items()):
        print(f'    {area}: {lines} code lines')
    for line in long:
        print(f'    {line}')


if __name__ == '__main__':
    report_the_code_size()
    unittest.main(verbosity=2)

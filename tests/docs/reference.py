"""Writes docs/reference/ from the code. Run `python3 tests/docs/reference.py`; check_docs.py fails when a page there differs."""
import argparse
import re
from collections import namedtuple
from decimal import Decimal
from pathlib import Path

FOLDER = 'docs/reference'
# For whoever opens the file, so no reader of the page sees it.
NOTE = '<!-- Made from the code by tests/docs/reference.py. Do not edit this page: change the code it reads, then run the script again. -->'

# A field, as its struct and its reflect block give it. `lowest` and `highest` are None when the block gives no range. `listed` has the only values it may hold, when its struct checks it against a list.
Field = namedtuple('Field', 'name type default lowest highest tip listed', defaults=('',))
# A reflected type. `header` is its header as a file includes it, and `brief` the first sentence of its @brief.
Reflected = namedtuple('Reflected', 'name header brief fields')
# What the headers declare, by its name with every scope before it: the value of each constant, and the source of the header with each type.
Declared = namedtuple('Declared', 'constants types')

COMMENT = re.compile(r'//[^\n]*|/\*.*?\*/', re.S)
STRING = re.compile(r'"((?:\\.|[^"\\])*)"')
BLOCK = re.compile(r'VKM_REFLECT_(?:BEGIN|TEMPLATE)\(\s*((?:::)?[\w:]+)(.*?)VKM_REFLECT_END', re.S)
SCOPE = re.compile(r'\b(namespace|struct|class)\s+([\w:]+)[^;{}()]*\{|\bconstexpr\s+[\w:]+\s+([A-Z][A-Z0-9_]+)\s*=\s*([^;{}]+);|[{}]')
# In a default or a range: a string, a member of another type's default value, or a constant.
NAMED = re.compile(r'"(?:\\.|[^"\\])*"|([\w:]+)\{\}\.(\w+)|\b((?:\w+::)*[A-Z][A-Z0-9_]+)\b')


def split_arguments(written):
    """Split @p written, a list of arguments, at the commas that are in no bracket and no string."""
    parts, depth, quoted, start = [], 0, False, 0
    for i, c in enumerate(written):
        if c == '"' and written[i - 1:i] != '\\':
            quoted = not quoted
        elif quoted:
            continue
        elif c in '([{<':
            depth += 1
        elif c in ')]}>':
            depth -= 1
        elif c == ',' and depth == 0:
            parts.append(written[start:i].strip())
            start = i + 1
    return parts + [written[start:].strip()]


def arguments_after(source, opened):
    """The arguments of the call in @p source whose parenthesis opens at @p opened."""
    depth, quoted = 0, False
    for i in range(opened, len(source)):
        c = source[i]
        if c == '"' and source[i - 1] != '\\':
            quoted = not quoted
        elif not quoted and c in '()':
            depth += 1 if c == '(' else -1
            if depth == 0:
                return split_arguments(source[opened + 1:i])
    raise ValueError('a call that does not close')


def spelled(value):
    """@p value as a person would write it, without type suffixes, needless zeros and the engine's namespaces."""
    value = re.sub(r'\b(\d+)\.0+f?\b', r'\1', value)
    value = re.sub(r'\b(\d+\.\d*?[1-9])0*f\b', r'\1', value)
    value = re.sub(r'\b(\d+(?:\.\d+)?(?:e-?\d+)?)[fu]\b', r'\1', value)
    value = re.sub(r'\b\d+(?:\.\d+)?e-?\d+\b', lambda m: format(Decimal(m.group(0)), 'f'), value)
    value = re.sub(r'\b(\d+) \* (\d+)\b', lambda m: str(int(m.group(1)) * int(m.group(2))), value)
    value = re.sub(r'\b(?:Vkm::)?(?:Engine|Config|Math)::', '', value)
    return re.sub(r'\s+', ' ', value).strip()


def first_sentence(text):
    """The first sentence of @p text, the text of a doc comment, on one line."""
    text = re.sub(r'\s*\n\s*\*?\s*', ' ', text).strip()
    text = re.sub(r'@p (\w+)', r'\1', text)
    return re.match(r'.*?\.(?=\s|$)|.*', text).group(0).rstrip('.') + '.'


def brief_before(source, declared):
    """The first sentence of the doc comment right before the place @p declared in @p source. Empty if there is none."""
    before = re.sub(r'template\s*<[^>]*>\s*$', '', source[:declared].rstrip()).rstrip()
    line = re.search(r'///\s*(.*)$', before.rsplit('\n', 1)[-1])
    if line:
        return first_sentence(line.group(1))
    if not before.endswith('*/'):
        return ''
    found = re.search(r'@brief\s+(.*?)(?=\n\s*\*\s*\n|\*/)', before[before.rindex('/**'):], re.S)
    return first_sentence(found.group(1)) if found else ''


def body_of(source, name):
    """The place in @p source that declares the struct @p name, and the text between its braces with the comments blanked out."""
    declared = re.search(r'\b(?:struct|class)\s+' + name + r'\b[^;{()]*\{', source)
    blanked = COMMENT.sub(lambda m: re.sub(r'[^\n]', ' ', m.group(0)), source)
    depth = 0
    for i in range(declared.end() - 1, len(blanked)):
        depth += {'{': 1, '}': -1}.get(blanked[i], 0)
        if depth == 0:
            return declared.start(), blanked[declared.end():i]
    raise ValueError(f'{name} does not close')


def declared_fields(body):
    """The type and the default of each data member in @p body, the body of a struct, by its name."""
    depth, flat = 0, []
    for c in body:  # A semicolon in a nested body ends no member.
        depth += c == '{'
        flat.append(' ' if c == ';' and depth else c)
        depth -= c == '}'
    found = {}
    for statement in ''.join(flat).split(';'):
        statement = re.sub(r'^.*\n\s*#[^\n]*\n|^\s*(?:public|private|protected):', '', statement.strip(), flags=re.S).strip()
        match = re.match(r'([\w:]+(?:<.*>)?)\s+(\w+)(\[\w+\])?\s*(?:=\s*(.*)|(\{.*\}))?$', statement, re.S)
        if match and match.group(1) not in ('using', 'return', 'struct', 'enum'):
            found[match.group(2)] = (match.group(1) + (match.group(3) or ''), match.group(4) or match.group(5) or '')
    return found


def declared_in(root):
    """What the headers of the engine and of its libraries declare."""
    found = Declared({}, {})
    for path in (*sorted((root / 'src/engine').rglob('*.h')), *sorted((root / 'modules').glob('vkm*/vkm_*/**/*.h'))):
        source, scopes = path.read_text(encoding='utf-8'), []
        for m in SCOPE.finditer(COMMENT.sub('', source)):
            if m.group(3):
                found.constants['::'.join((*filter(None, scopes), m.group(3)))] = m.group(4)
            elif m.group(0) == '}':
                scopes.pop()
            else:
                scopes.append(m.group(2) or '')
                if m.group(1) in ('struct', 'class'):
                    found.types['::'.join(filter(None, scopes))] = source
    return found


def looked_up(name, scope, known):
    """The full name and the entry that @p name has in @p known, as C++ finds it from @p scope: in the innermost scope that has it."""
    while True:
        full = f'{scope}::{name}' if scope else name
        if full in known:
            return full, known[full]
        if not scope:
            raise ValueError(f'no header declares {name}')
        scope = scope.rpartition('::')[0]


def valued(written, scope, declared):
    """@p written, a default or a limit in @p scope, with the value of each constant in place of its name."""
    def value(m):
        kind, member, constant = m.groups()
        if kind:
            full, source = looked_up(kind, scope, declared.types)
            return valued(declared_fields(body_of(source, full.split('::')[-1])[1])[member][1], full, declared)
        if constant:
            full, given = looked_up(constant, scope, declared.constants)
            return valued(given, full.rpartition('::')[0], declared)
        return m.group(0)
    return NAMED.sub(value, written)


def listed_values(source):
    """The only values of each field that a struct in @p source checks against a list, by the field's name, as RenderSettings::revertUnrenderable does."""
    lists = dict(re.findall(r'\bconstexpr\s+[\w:]+\s+(\w+)\[\]\s*=\s*\{([^}]*)\}', source))
    return {field: lists[name] for name, field in re.findall(r'\blisted\((\w+), \w+\.(\w+)\)', source)}


def reflected_types(path, root, enums, declared):
    """Every type that the header @p path reflects, in the order of the reflect blocks."""
    source, found = path.read_text(encoding='utf-8'), []
    listed = listed_values(source)
    for block in BLOCK.finditer(source):
        scope = block.group(1).strip(':')
        name = scope.split('::')[-1]
        start, body = body_of(source, name)
        members, fields = declared_fields(body), []
        nested = re.findall(r'\benum class (\w+)', body)
        for row in re.finditer(r'VKM_F(?:_COLOR)?\(', block.group(2)):
            given = arguments_after(block.group(2), row.end() - 1)
            kind, default = members.get(given[0], ('', ''))
            if kind.split('::')[-1] not in enums:  # The default of an enum is the name of one of its values.
                default = valued(default, scope, declared)
            tip = STRING.fullmatch(given[-1]) if len(given) > 1 else None
            lowest, highest = [spelled(valued(limit, scope, declared)) for limit in given[1:3]] if len(given) >= 3 else (None, None)
            fields.append(Field(given[0], f'{name}::{kind}' if kind in nested else spelled(kind), spelled(default), lowest, highest,
                                tip.group(1).replace('\\"', '"') if tip else '', listed.get(given[0], '')))
        found.append(Reflected(name, path.relative_to(root / 'src/engine').as_posix(), brief_before(source, start), fields))
    return found


def enum_names(root):
    """The names that a file and the inspector give to the values of each enum, by the name of the enum without its scope."""
    found = {}
    for path in sorted((root / 'src' / 'engine').rglob('*.h')):
        source = path.read_text(encoding='utf-8')
        for use in re.finditer(r'^VKM_ENUM_NAMES\(', source, re.M):
            enum, *names = arguments_after(source, use.end() - 1)
            listed = [STRING.fullmatch(name) for name in names]
            if all(listed):
                found[enum.split('::')[-1]] = [name.group(1) for name in listed]
                continue
            # The names are the rows of a macro. The name of a value is the first string in its row.
            rows = re.search(r'#define ' + names[0].split('(')[0] + r'\(X\)((?:[^\n]*\\\n)*[^\n]*)', source).group(1)
            found[enum.split('::')[-1]] = [STRING.search(row).group(1) if STRING.search(row) else row.split(',')[0].strip()
                                           for row in re.findall(r'X\((.*?)\)', rows)]
    return found


def table(titles, rows):
    """A Markdown table of @p rows under @p titles."""
    cell = lambda text: str(text).replace('|', '\\|')
    return ['| ' + ' | '.join(titles) + ' |', '|' + '---|' * len(titles),
            *('| ' + ' | '.join(cell(value) for value in row) + ' |' for row in rows), '']


def code(text):
    return f'`{text}`' if text else ''


def field_rows(kind, enums):
    """One row for each field of @p kind: its name, type and default, which values it may have, and what it is for."""
    for field in kind.fields:
        listed = re.fullmatch(r'std::vector<(.+)>', field.type)  # A list of an enum's values holds any of its names.
        names = enums.get((listed.group(1) if listed else field.type).split('::')[-1])
        allowed = ', '.join(names) if names else field.listed or (f'{field.lowest} to {field.highest}' if field.lowest is not None else '')
        yield code(field.name), code(field.type), code(field.default), allowed, field.tip


def described(kind, enums, heading, said=''):
    """The section of one reflected type: a heading, what the type is, and its fields."""
    lines = [f'{heading} {kind.name}', '', f'{kind.brief} {said}`#include "{kind.header}"`.'.strip(), '']
    return lines + (table(('Field', 'Type', 'Default', 'Range or names', 'What it is for'), field_rows(kind, enums))
                    if kind.fields else ['It has no fields to author.', ''])


def held_by_others(types):
    """The names of those of @p types that another one holds in a field."""
    return {part.name for kind in types for field in kind.fields for part in types
            if part is not kind and re.search(rf'\b{part.name}\b', field.type)}


def holders_first(types, saved):
    """@p types in a new order: a type that another one holds in a field comes right after it. The types in @p saved keep their own place."""
    ordered = []
    def place(kind):
        if kind in ordered:
            return
        ordered.append(kind)
        for field in kind.fields:
            for part in types:
                if part.name not in saved and re.search(rf'\b{part.name}\b', field.type):
                    place(part)
    held = held_by_others(types)
    for kind in types:
        if kind.name in saved or kind.name not in held:
            place(kind)
    return ordered


def components_page(root):
    enums, declared, folder = enum_names(root), declared_in(root), root / 'src/engine/ecs/component'
    rows = (root / 'src/engine/io/scene/scene_components.h').read_text(encoding='utf-8')
    saved = re.findall(r'^\s*X\((\w+),\s*"', rows, re.M)
    subjects = {}
    for path in sorted(folder.rglob('*.h')):
        subjects.setdefault(path.relative_to(folder).parts[0], []).extend(reflected_types(path, root, enums, declared))
    lines = ['# Components', '', 'Every component that a scene file keeps, with the fields you can author and what each is for. Look here for a field\'s name, its range or its default. The part\'s own page says how to use it.', '', NOTE, '',
             # Neither is reflected, so no table has it.
             'Two have no table. `ScriptComponent` holds an entity\'s behaviors, and the class of each lists its own fields ([Behaviors in a game](../script/using.md)). `Hierarchy` holds the entity\'s parent, as [its page](../ecs/hierarchy.md) says.', '']
    for subject, types in subjects.items():
        # A component that the engine alone adds, such as NetSpawn, is neither saved nor held.
        shown = {*saved, *held_by_others(types)}
        types = [kind for kind in holders_first(types, saved) if kind.name in shown]
        if not any(kind.name in saved for kind in types):
            continue
        lines += [f'## {subject.capitalize() if subject != "ui" else "UI"}', '']
        for kind in types:
            lines += described(kind, enums, '###', '' if kind.name in saved else 'It is a value that a component above holds. ')
    return lines


def settings_page(root):
    enums, declared = enum_names(root), declared_in(root)
    lines = ['# Settings', '', 'Every setting that a scene or a project keeps, with its default and what it is for. A scene\'s settings are saved in the scene file, and a project\'s in its project file.', '', NOTE, '']
    scene = sorted((root / 'src/engine/ecs/settings').glob('*.h'))
    project = [root / 'src/engine/io/project' / name for name in ('project.h', 'render_settings.h')]
    # `actions` is not reflected, so no table has it.
    apart = ['The tables leave out a project\'s `actions`: [Listing actions](../input.md#listing-actions) says how to write them.', '']
    for title, paths, opening in (('The scene\'s', scene, []), ('The project\'s', project, apart)):
        types = [kind for path in paths for kind in reflected_types(path, root, enums, declared)]
        lines += [f'## {title}', '', *opening]
        for kind in holders_first(types, ()):
            lines += described(kind, enums, '###')
    return lines


MATERIAL_MAP = re.compile(r'X\((\w+),\s*\w+,\s*\w+,\s*(\w+)\)')


def materials_page(root):
    header = root / 'src/engine/resource/asset/material_asset.h'
    material, = reflected_types(header, root, enum_names(root), declared_in(root))
    held = {'Color': 'colors', 'Normal': 'the direction of the surface', 'Data': 'numbers'}
    maps = [(code(key), held[usage]) for key, usage in MATERIAL_MAP.findall(header.read_text(encoding='utf-8'))]
    return ['# Materials', '', 'Every value and every map that the file of a material may hold. Look here when you write one by hand. The editor makes one with **New** in the Assets window, and shows the same values.', '', NOTE, '',
            'A material is a `.material` file under `assets/`: a JSON object with the values below by name. A value that it leaves out has its default. So this is a whole material:', '',
            '```json', '{"albedo": [0.8, 0.1, 0.1, 1.0], "roughness": 0.3, "textures": {"normal": "assets/dents.png"}}', '```', '',
            'The colors are linear, as in glTF: the middle gray of a picture, 128 of 255, is about 0.22 here. The code has the same values in `MaterialAsset` (`resource/asset/material_asset.h`).', '',
            '## Values', '', *table(('Name', 'Type', 'Default', 'Range or names', 'What it is for'), field_rows(material, enum_names(root))),
            '## Maps', '', '`textures` names the images, each by its path in the project. A value above multiplies its map.', '',
            *table(('Name', 'The image holds'), maps),
            'A `metallicRoughness` map has the roughness in green and the metalness in blue, as in glTF, and an `aoMetallicRoughness` map has the occlusion in red as well. Each other map of numbers is read from its red channel.', '']


ADD_SYSTEM = re.compile(r'addSystem<(?:[\w:]+::)?(\w+)>\(\s*((?:[\w:]+::)?\w+)')


def systems_page(root):
    stages = re.search(r'enum class SystemStage[^{]*\{(.*?)\}', (root / 'src/engine/core/system.h').read_text(encoding='utf-8'), re.S).group(1)
    stages = [name for name in re.findall(r'^\s*(\w+)\s*=', stages, re.M)]
    headers = {path.stem: path for top in ('src/engine/system', 'src/editor', 'app') for path in sorted((root / top).rglob('*_system.h'))}
    by_stage = {stage: [] for stage in stages}
    # First the systems that every program runs, in the order of the file, then those that one program adds.
    for path in sorted((root / 'app').rglob('*.cpp'), key=lambda p: (p.name != 'engine_app.cpp', p.as_posix())):
        source = COMMENT.sub(lambda m: re.sub(r'[^\n]', ' ', m.group(0)), path.read_text(encoding='utf-8'))
        for added in ADD_SYSTEM.finditer(source):
            name, stage = added.group(1), added.group(2).split('::')[-1]
            if stage not in by_stage:  # The stage is a constant in the file.
                stage = re.search(rf'\b{stage}\s*=\s*[\w:]*::(\w+)', source).group(1)
            stem = re.sub(r'(?<!^)(?=[A-Z][a-z])', '_', name).lower()
            header = headers[stem].read_text(encoding='utf-8')
            if path.name == 'engine_app.cpp':
                before = source[:added.start()]
                # Under an `if`, whether its braces are there or not.
                guarded = before.count('{') - before.count('}') > 2 or 'if (' in re.split('[;{}]', before)[-1]
                host = 'those that draw' if guarded else 'all'
            else:
                host = {'editor': 'the editor', 'runtime': 'the runtime, on a bench'}[path.parent.name]
            runs = [word for word, hook in (('tick', 'fixedUpdate'), ('frame', 'update')) if re.search(rf'\bvoid {hook}\((?:\w+::)*FrameContext', header)]
            replayed = bool(re.search(r'isReplayed\(\) const override \{ return true', header))
            brief = brief_before(header, re.search(rf'\bclass {name}\b[^;{{]*\{{', header).start())
            by_stage[stage].append((code(name), ' and '.join(runs), 'yes' if replayed else '', host, brief,
                                    code(headers[stem].relative_to(root).as_posix())))
    lines = ['# Systems', '', 'Every system, in the order a frame runs them. A frame runs the stages below from first to last, and a stage runs its systems one after another. Look here to see what runs before your code and after it.', '', NOTE, '',
             'A system runs on each tick of the simulation, on each frame that is drawn, or both. One with neither only answers events. One that is replayed runs again when a client corrects a tick. The last column but one is the first sentence of the system\'s own comment.', '']
    for stage in stages:
        lines += [f'## {stage}', '', *table(('System', 'Runs each', 'Replayed', 'Programs', 'What it does', 'Header'), by_stage[stage])]
    return lines


LANE_ADD = re.compile(r'(\w*[Ll]ane)\.add\((?:\{[*\w.()]+, &(\w+)::(\w+), &\w+::\w+\}|\w+\.(\w+)\(\)), (\d+), "([^"]+)"\)')


def next_piece(owner, method, lent, sources):
    """The first sentence of the comment at @p owner's @p method, which names a job's next piece. The method @p lent of another object answers a job with both in it. @p sources has the text of every file."""
    if lent:
        owner, method = next(m.groups() for source in sources for m in re.finditer(rf'FrameJob {lent}\(\)\s*\{{ return \{{\*this, &(\w+)::(\w+)', source))
    declared = re.compile(rf'\bclass {owner}\b[^;{{]*\{{.*?(?=^[ \t]*std::optional<FrameJob::Piece> {method}\()', re.M | re.S)
    source, end = next((source, m.end()) for source in sources for m in declared.finditer(source))
    return brief_before(source, end)


def jobs_page(root):
    lanes, sources = {}, {path: path.read_text(encoding='utf-8') for part in ('src', 'app') for path in sorted((root / part).rglob('*'))
                          if path.suffix in ('.h', '.cpp')}
    for path, source in sources.items():
        added = LANE_ADD.findall(source)
        if len(added) != len(re.findall(r'[Ll]ane\.add\(', source)):
            raise ValueError(f'{path.relative_to(root).as_posix()} adds a job to a lane in words that LANE_ADD does not read')
        for lane, owner, method, lent, priority, name in added:
            lanes.setdefault((path.relative_to(root).as_posix(), lane), []).append((int(priority), name, next_piece(owner, method, lent, sources.values())))
    lines = ['# Jobs', '', 'Every kind of work that the engine does a little at a time, before anything needs it: assets sent to the graphics card, light baked, ground built. Each place in the frame that has such work keeps its jobs in one list, called a lane, and the lanes share one budget a frame. Look here for a job\'s name as the profiler shows it, and for what goes before what.', '', NOTE, '',
             'A lane runs its jobs from the lowest priority number to the highest. Jobs with the same number take turns at going first. The last column is the first sentence of the code\'s own comment.', '']
    for (path, lane), jobs in lanes.items():
        lines += [f'## {jobs[0][1].split("/")[0]}: {lane}', '', f'Added in `{path}`.', '',
                  *table(('Priority', 'Job', 'Its next piece'), [(priority, code(name), piece) for priority, name, piece in sorted(jobs)])]
    return lines


PAGES = {'systems.md': systems_page, 'components.md': components_page, 'settings.md': settings_page, 'materials.md': materials_page, 'jobs.md': jobs_page}


def made(root):
    """Every page of the reference as the code makes it now, by its path from @p root."""
    return {f'{FOLDER}/{name}': '\n'.join(page(root)).rstrip('\n') + '\n' for name, page in PAGES.items()}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description='Write docs/reference/ from the code.')
    parser.add_argument('root', nargs='?', type=Path, default=Path(__file__).resolve().parents[2], help='the root of an engine tree (default: this one)')
    top = parser.parse_args().root.resolve()
    (top / FOLDER).mkdir(exist_ok=True)
    for name, page in made(top).items():
        # As bytes, because text gets CRLF line ends on Windows.
        (top / name).write_bytes(page.encode('utf-8'))
        print(f'wrote {name}')

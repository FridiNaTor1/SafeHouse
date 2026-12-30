"""Index declarations in the shipped SlyForge guest files without a compiler.

The grammar here is deliberately limited to the kit's declaration styles.
Source (including both sides of #ifdef) is the authoritative reference.
"""

from bisect import bisect_right
import re


def _mask(text):
    return ''.join('\n' if c == '\n' else ' ' for c in text)


class Index:
    def __init__(self, path, source):
        self.path = path
        self.source = source
        self.lines = source.splitlines()
        self.starts = [0] + [m.end() for m in re.finditer('\n', source)]
        self.symbols = []
        self.guards = ['']
        self.internal = '/detail/' in path
        self._guards()

    def _guards(self):
        stack = []
        for n, line in enumerate(self.lines, 1):
            self.guards.append(' && '.join(stack))
            m = re.match(r'\s*#(if|ifdef|ifndef|else|endif|elif)\b(.*)', line)
            if not m:
                continue
            key, expr = m[1], m[2].strip()
            if key == 'endif':
                stack.pop()
            elif key == 'else':
                stack[-1] = '!' + stack[-1] if not stack[-1].startswith('!') else stack[-1][1:]
            elif key == 'elif':
                stack[-1] = expr
            else:
                stack.append(('!' if key == 'ifndef' else '') + expr)
        if stack:
            raise ValueError(f'Unterminated preprocessor block in {self.path}')

    def add(self, scope, name, kind, sig, first, last, access='public'):
        if not re.fullmatch(r'[A-Za-z_]\w*', name):
            raise ValueError(f'{self.path}:{first} invalid declaration name {name!r}')
        notes = []
        i = first - 2
        while i >= 0:
            s = self.lines[i].strip()
            if s.startswith('//'):
                notes.insert(0, s.lstrip('/').strip())
            elif not s.startswith(('__attribute__', '#[')):
                break
            i -= 1
        if kind in ('field', 'constant', 'enumerator') and first == last:
            trailing = self.lines[first - 1].partition('//')[2].strip()
            if trailing and trailing not in notes:
                notes.append(trailing)
        if self.internal or any(v in scope.split('::') for v in ('detail', 'document_detail', 'wire')):
            access = 'internal'
        self.symbols.append(dict(
            name=name, qualified=scope + '::' + name if scope else name, kind=kind,
            signature=' '.join(sig.split()), line=first, endLine=last,
            comment=' '.join(notes), api=[], access=access, condition=self.guards[first]
        ))

    def cpp(self):
        # Exclude directives from the grammar, retaining their physical line numbers.
        masked = self.source.splitlines(keepends=True)
        for i, line in enumerate(self.lines):
            if line.lstrip().startswith('#'):
                last = i
                while self.lines[last].rstrip().endswith('\\'):
                    last += 1
                for k in range(i, last + 1):
                    masked[k] = _mask(masked[k])
                macro = re.match(r'\s*#define\s+(\w+)(\([^)]*\))?', line)
                if macro:
                    sig = line if i == last else macro[0]
                    self.add('', macro[1], 'macro', sig, i + 1, last + 1)
        if self.path.endswith('/garage_icons.h'):
            for i, line in enumerate(self.lines):
                m = re.fullmatch(r'SLY_GARAGE_SHAPE\((\w+)\)', line)
                if m:
                    end = self.lines.index('SLY_GARAGE_END', i)
                    self.add('slyforge::behavior::garage::Shape', m[1], 'shape', line, i+1, end+1)
            return
        text = ''.join(masked)
        text = re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
                      lambda m: _mask(m[0]), text, flags=re.S)
        tokens = list(re.finditer(r'\w+|::|\S', text))
        words = [m[0] for m in tokens]
        mates, stack = {}, []
        for i, word in enumerate(words):
            if word in ('{', '(', '['):
                stack.append(i)
            elif word in ('}', ')', ']'):
                j = stack.pop()
                if words[j] + word not in ('{}', '()', '[]'):
                    raise ValueError(f'Unbalanced delimiters in {self.path}')
                mates[j] = i
        if stack:
            raise ValueError(f'Unclosed delimiter in {self.path}')

        def line(i):
            return bisect_right(self.starts, tokens[i].start())

        def span(start, end):
            return self.source[tokens[start].start():tokens[end - 1].end()]

        def separated(start, end):
            # Top-level declarators or enum values. Ignore initializer commas.
            pos = start
            while pos < end:
                if words[pos] == ',':
                    yield start, pos
                    start = pos + 1
                pos = mates.get(pos, pos) + 1
            if start < end:
                yield start, end

        def scope_body(start, end, scope='', parent=''):
            access = 'private' if parent == 'class' else 'public'
            attached_types = {}
            while start < end:
                key = words[start]
                if key == ';':
                    start += 1
                    continue
                if key == '__attribute__':
                    start = mates[start + 1] + 1
                    continue
                if key in ('private', 'public', 'protected') and words[start + 1] == ':':
                    access = key
                    start += 2
                    continue
                i = start
                fn = initializer = None
                while i < end:
                    word = words[i]
                    if word == ';':
                        break
                    if word == '=':
                        initializer = i
                    if word == '(' and fn is None and initializer is None:
                        fn = i
                    if word == '{':
                        # Fields with explicit aggregate initializers also occur
                        # immediately after a nested type's closing brace.
                        if (fn is not None or key in
                                ('namespace', 'extern', 'class', 'enum', 'union', 'struct', 'typedef')):
                            break
                    i = mates.get(i, i) + 1
                if i == end:
                    raise ValueError(f'{self.path}:{line(start)} incomplete declaration')
                body = words[i] == '{'
                last = mates.get(i, i)
                next_ = last + 1
                if key in ('friend', 'static_assert') or (key == 'struct' and not body):
                    start = next_
                    continue
                if key in ('namespace', 'extern'):
                    if not body:
                        raise ValueError(f'{self.path}:{line(start)} unrecognized namespace')
                    child = scope if key == 'extern' else '::'.join(filter(None, (scope, ''.join(words[start+1:i]))))
                    scope_body(i + 1, last, child)
                elif body and key in ('typedef', 'struct', 'enum', 'class', 'union'):
                    kind = 'struct' if key == 'typedef' else key
                    if key == 'typedef':
                        name = words[next_]
                        sig = span(start, next_ + 1)
                        next_ += 1
                    else:
                        offset = start + (2 if words[start+1] == 'class' else 1)
                        name = words[offset] if offset < i else ''
                        sig = span(start, i)
                    child = '::'.join(filter(None, (scope, name)))
                    if name:
                        self.add(scope, name, kind, sig, line(start), line(next_-1), access)
                    if key == 'enum':
                        for left, right in separated(i + 1, last):
                            self.add(child, words[left], 'enumerator', span(left, right),
                                     line(left), line(right-1), access)
                    else:
                        scope_body(i + 1, last, child, kind)
                        # A member can follow the type definition directly, as in
                        # struct Point { int x,y; } points[MaxWaypoints].
                        if parent and key != 'typedef' and next_ < end and words[next_] != ';':
                            attached_types[next_] = start
                elif fn is not None:
                    # Constructor initializer lists are implementation details.
                    j = mates[fn] + 1
                    stop = j if j < i and words[j] == ':' else i
                    owner = scope
                    if words[fn-2] == '::':
                        owner += '::' + words[fn-3]
                    kind = 'method' if parent or owner != scope else 'function'
                    if words[fn-1] == scope.rsplit('::', 1)[-1]:
                        kind = 'constructor'
                    if owner != scope and any(
                            symbol['qualified'] == owner + '::' + words[fn-1] for symbol in self.symbols):
                        # Skip the out-of-class body if its declaration was
                        # already indexed with the member's real access.
                        start = next_
                        continue
                    self.add(owner, words[fn-1], kind, span(start, stop), line(start), line(last), access)
                elif key in ('using', 'typedef'):
                    name = words[start+1] if initializer is not None else words[i-1]
                    self.add(scope, name, 'alias', span(start, i), line(start), line(last), access)
                else:
                    kind = 'field' if parent else 'constant' if 'constexpr' in words[start:i] else 'variable'
                    declaration = attached_types.get(start, start)
                    for left, right in separated(start, i):
                        # Type specifiers belong to the first declarator.
                        until = next((k for k in range(left, right) if words[k] in ('=', '[', '{')), right)
                        self.add(scope, words[until-1], kind, span(declaration, i),
                                 line(declaration), line(last), access)
                start = next_
        scope_body(0, len(tokens))

    def rust(self):
        # sdk.rs uses one-line signatures and one public nested module.
        stack = []
        for i, original in enumerate(self.lines):
            line = original.partition('//')[0]
            m = re.match(r'\s*(pub )?(fn|const|struct|mod) (\w+)', line)
            if m and m[3] != '_':
                kind = {'fn':'function', 'const':'constant', 'struct':'struct', 'mod':'module'}[m[2]]
                sig = line.partition('{')[0].strip().rstrip(';')
                depth, last = line.count('{') - line.count('}'), i
                while depth:
                    last += 1
                    part = self.lines[last].partition('//')[0]
                    depth += part.count('{') - part.count('}')
                owner = '::'.join(name for name, end in stack if i <= end)
                self.add(owner, m[3], kind, sig, i+1, last+1, 'public' if m[1] else 'private')
                if kind == 'module':
                    stack.append((m[3], last))
                if kind == 'struct':
                    for n in range(i, last+1):
                        for field in re.finditer(r'pub (\w+): \w+', self.lines[n].partition('//')[0]):
                            self.add(m[3], field[1], 'field', field[0], n+1, n+1)


def symbols(path, source):
    index = Index(path, source)
    index.rust() if path.endswith('.rs') else index.cpp()
    if not index.symbols:
        raise ValueError(f'{path} produced no declarations')
    return sorted(index.symbols, key=lambda x: x['line'])

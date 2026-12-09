import os, re, sys
root = os.path.abspath(sys.argv[1])
pat = re.compile(r'^(\s*#\s*include\s*)([<"])([^">]+)([">])', re.M)
for d, _, fs in os.walk(root):
    for f in fs:
        if not f.endswith(('.c', '.h')): continue
        p = os.path.join(d, f)
        s = open(p, encoding='utf-8', errors='surrogateescape').read()
        def fix(m):
            inc = m.group(3)
            if os.path.exists(os.path.join(d, inc)) and m.group(2) == '"': return m.group(0)
            if os.path.exists(os.path.join(root, inc)):
                return f'{m.group(1)}"{os.path.relpath(os.path.join(root, inc), d)}"'
            return m.group(0)
        n = pat.sub(fix, s)
        if n != s: open(p, 'w', encoding='utf-8', errors='surrogateescape').write(n)
